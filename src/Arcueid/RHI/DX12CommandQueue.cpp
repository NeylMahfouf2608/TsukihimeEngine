#include "DX12CommandQueue.h"
#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    DX12CommandQueue::~DX12CommandQueue() {
        Shutdown();
    }

    void DX12CommandQueue::Initialize(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type) {
        assert(device != nullptr);
        m_type = type;

        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = type;
        desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        desc.NodeMask = 0;

        if (FAILED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&m_queue)))) {
            throw std::runtime_error("Failed to create D3D12 CommandQueue.");
        }

        if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) {
            throw std::runtime_error("Failed to create D3D12 Fence.");
        }

        m_fenceEvent = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
        if (m_fenceEvent == nullptr) {
            throw std::runtime_error("Failed to create fence event handle.");
        }
    }

    void DX12CommandQueue::Shutdown() noexcept {
        if (m_queue && m_fence) {
            Flush();
        }

        if (m_fenceEvent) {
            ::CloseHandle(m_fenceEvent);
            m_fenceEvent = nullptr;
        }

        m_fence.Reset();
        m_queue.Reset();
    }

    uint64_t DX12CommandQueue::ExecuteCommandList(ID3D12CommandList* commandList) {
        assert(commandList != nullptr);
        ID3D12CommandList* const lists[] = { commandList };
        return ExecuteCommandLists(lists);
    }

    uint64_t DX12CommandQueue::ExecuteCommandLists(std::span<ID3D12CommandList* const> commandLists) {
        assert(!commandLists.empty());
        m_queue->ExecuteCommandLists(static_cast<UINT>(commandLists.size()), commandLists.data());
        return Signal();
    }

    uint64_t DX12CommandQueue::Signal() {
        const uint64_t fenceValue = m_nextFenceValue.fetch_add(1, std::memory_order_relaxed);
        m_queue->Signal(m_fence.Get(), fenceValue);
        return fenceValue;
    }

    bool DX12CommandQueue::IsFenceComplete(uint64_t fenceValue) noexcept {
        if (fenceValue <= m_lastCompletedFenceValue.load(std::memory_order_relaxed)) {
            return true;
        }

        return fenceValue <= GetLastCompletedFence();
    }

    void DX12CommandQueue::WaitForFenceValue(uint64_t fenceValue) {
        if (IsFenceComplete(fenceValue)) {
            return;
        }

        m_fence->SetEventOnCompletion(fenceValue, m_fenceEvent);
        ::WaitForSingleObject(m_fenceEvent, INFINITE);
        m_lastCompletedFenceValue.store(fenceValue, std::memory_order_relaxed);
    }

    void DX12CommandQueue::Wait(const DX12CommandQueue& other, uint64_t fenceValue) {
        assert(other.GetD3D12Fence() != nullptr);
        m_queue->Wait(other.GetD3D12Fence(), fenceValue);
    }

    void DX12CommandQueue::Flush() {
        WaitForFenceValue(Signal());
    }

    uint64_t DX12CommandQueue::GetLastCompletedFence() noexcept {
        const uint64_t completed = std::max(
            m_lastCompletedFenceValue.load(std::memory_order_relaxed),
            m_fence->GetCompletedValue()
        );
        m_lastCompletedFenceValue.store(completed, std::memory_order_relaxed);
        return completed;
    }

} // namespace Arcueid::RHI::DX12