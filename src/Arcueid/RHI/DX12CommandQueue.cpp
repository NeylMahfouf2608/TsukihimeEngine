#include "DX12CommandQueue.h"
#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    namespace {
        struct ThreadFenceEvent {
            HANDLE handle{ nullptr };

            ThreadFenceEvent() {
                handle = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
            }

            ~ThreadFenceEvent() {
                if (handle) {
                    ::CloseHandle(handle);
                }
            }

            ThreadFenceEvent(const ThreadFenceEvent&) = delete;
            ThreadFenceEvent& operator=(const ThreadFenceEvent&) = delete;
        };

        HANDLE GetThreadFenceEvent() {
            thread_local ThreadFenceEvent event;
            if (!event.handle) {
                throw std::runtime_error("Failed to create thread-local fence event handle.");
            }
            return event.handle;
        }
    } // namespace

    DX12CommandQueue::~DX12CommandQueue() {
        Shutdown();
    }

    void DX12CommandQueue::Initialize(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type) {
        assert(device != nullptr);
        Shutdown();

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
            m_queue.Reset();
            throw std::runtime_error("Failed to create D3D12 Fence.");
        }
    }

    void DX12CommandQueue::Shutdown() noexcept {
        if (m_queue && m_fence && !m_deviceRemoved.load(std::memory_order_acquire)) {
            try {
                Flush();
            }
            catch (...) {
                // Device may have been removed; proceed with cleanup safely
            }
        }

        std::lock_guard<std::mutex> lock(m_submitMutex);
        m_fence.Reset();
        m_queue.Reset();
        m_nextFenceValue = 1;
        m_lastCompletedFenceValue.store(0, std::memory_order_relaxed);
        m_deviceRemoved.store(false, std::memory_order_relaxed);
    }

    uint64_t DX12CommandQueue::ExecuteCommandList(ID3D12CommandList* commandList) {
        assert(commandList != nullptr);
        ID3D12CommandList* const lists[] = { commandList };
        return ExecuteCommandLists(lists);
    }

    uint64_t DX12CommandQueue::ExecuteCommandLists(std::span<ID3D12CommandList* const> commandLists) {
        assert(!commandLists.empty());
        assert(m_queue != nullptr && m_fence != nullptr);

        std::lock_guard<std::mutex> lock(m_submitMutex);
        m_queue->ExecuteCommandLists(static_cast<UINT>(commandLists.size()), commandLists.data());
        return SignalLocked();
    }

    uint64_t DX12CommandQueue::Signal() {
        assert(m_queue != nullptr && m_fence != nullptr);

        std::lock_guard<std::mutex> lock(m_submitMutex);
        return SignalLocked();
    }

    uint64_t DX12CommandQueue::SignalLocked() {
        const uint64_t fenceValue = m_nextFenceValue;
        const HRESULT hr = m_queue->Signal(m_fence.Get(), fenceValue);
        if (FAILED(hr)) {
            CheckDeviceRemovedHR(hr);
            throw std::runtime_error("ID3D12CommandQueue::Signal failed.");
        }

        ++m_nextFenceValue;
        return fenceValue;
    }

    bool DX12CommandQueue::IsFenceComplete(uint64_t fenceValue) noexcept {
        if (fenceValue <= m_lastCompletedFenceValue.load(std::memory_order_acquire)) {
            return true;
        }

        return fenceValue <= GetLastCompletedFence();
    }

    void DX12CommandQueue::WaitForFenceValue(uint64_t fenceValue) {
        if (fenceValue == 0 || IsFenceComplete(fenceValue)) {
            return;
        }

        if (m_deviceRemoved.load(std::memory_order_acquire)) {
            throw std::runtime_error("Cannot wait on fence: D3D12 device was removed.");
        }

        HANDLE eventHandle = GetThreadFenceEvent();
        ::ResetEvent(eventHandle);

        const HRESULT hr = m_fence->SetEventOnCompletion(fenceValue, eventHandle);
        if (FAILED(hr)) {
            CheckDeviceRemovedHR(hr);
            throw std::runtime_error("ID3D12Fence::SetEventOnCompletion failed.");
        }

        if (::WaitForSingleObject(eventHandle, INFINITE) != WAIT_OBJECT_0) {
            throw std::runtime_error("WaitForSingleObject failed on D3D12 fence.");
        }

        // Re-check completed value: D3D12 signals pending events on TDR
        const uint64_t gpuCompleted = m_fence->GetCompletedValue();
        if (gpuCompleted == UINT64_MAX) {
            m_deviceRemoved.store(true, std::memory_order_release);
            throw std::runtime_error("D3D12 device was removed while waiting on fence.");
        }

        AdvanceCompletedFence(std::max(fenceValue, gpuCompleted));
    }

    void DX12CommandQueue::Wait(const DX12CommandQueue& other, uint64_t fenceValue) {
        assert(m_queue != nullptr && other.GetD3D12Fence() != nullptr);

        std::lock_guard<std::mutex> lock(m_submitMutex);
        const HRESULT hr = m_queue->Wait(other.GetD3D12Fence(), fenceValue);
        if (FAILED(hr)) {
            CheckDeviceRemovedHR(hr);
            throw std::runtime_error("ID3D12CommandQueue::Wait failed.");
        }
    }

    void DX12CommandQueue::Flush() {
        WaitForFenceValue(Signal());
    }

    uint64_t DX12CommandQueue::GetLastCompletedFence() noexcept {
        if (!m_fence) {
            return m_lastCompletedFenceValue.load(std::memory_order_acquire);
        }

        const uint64_t gpuCompleted = m_fence->GetCompletedValue();
        if (gpuCompleted == UINT64_MAX) {
            m_deviceRemoved.store(true, std::memory_order_release);
            return m_lastCompletedFenceValue.load(std::memory_order_acquire);
        }

        AdvanceCompletedFence(gpuCompleted);
        return m_lastCompletedFenceValue.load(std::memory_order_acquire);
    }

    void DX12CommandQueue::AdvanceCompletedFence(uint64_t completedValue) noexcept {
        uint64_t current = m_lastCompletedFenceValue.load(std::memory_order_acquire);
        while (completedValue > current &&
            !m_lastCompletedFenceValue.compare_exchange_weak(
                current,
                completedValue,
                std::memory_order_release,
                std::memory_order_acquire)) {
        }
    }

    void DX12CommandQueue::CheckDeviceRemovedHR(HRESULT hr) noexcept {
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            m_deviceRemoved.store(true, std::memory_order_release);
        }
    }

} // namespace Arcueid::RHI::DX12