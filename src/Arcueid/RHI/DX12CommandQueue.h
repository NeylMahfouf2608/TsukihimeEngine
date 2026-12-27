#pragma once

#include <directx/d3d12.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    class DX12CommandQueue {
    public:
        DX12CommandQueue() = default;
        ~DX12CommandQueue();

        DX12CommandQueue(const DX12CommandQueue&) = delete;
        DX12CommandQueue& operator=(const DX12CommandQueue&) = delete;

        void Initialize(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT);
        void Shutdown() noexcept;

        // Command lists must already be closed before submission
        uint64_t ExecuteCommandList(ID3D12CommandList* commandList);
        uint64_t ExecuteCommandLists(std::span<ID3D12CommandList* const> commandLists);

        uint64_t Signal();
        [[nodiscard]] bool IsFenceComplete(uint64_t fenceValue) noexcept;
        void WaitForFenceValue(uint64_t fenceValue);
        void Wait(const DX12CommandQueue& other, uint64_t fenceValue);
        void Flush();

        [[nodiscard]] ID3D12CommandQueue* GetD3D12Queue() const noexcept { return m_queue.Get(); }
        [[nodiscard]] ID3D12Fence* GetD3D12Fence() const noexcept { return m_fence.Get(); }
        [[nodiscard]] D3D12_COMMAND_LIST_TYPE GetType() const noexcept { return m_type; }
        [[nodiscard]] uint64_t GetLastCompletedFence() noexcept;
        [[nodiscard]] bool IsDeviceRemoved() const noexcept { return m_deviceRemoved.load(std::memory_order_acquire); }

    private:
        uint64_t SignalLocked();
        void AdvanceCompletedFence(uint64_t completedValue) noexcept;
        void CheckDeviceRemovedHR(HRESULT hr) noexcept;

        ComPtr<ID3D12CommandQueue> m_queue;
        ComPtr<ID3D12Fence> m_fence;
        D3D12_COMMAND_LIST_TYPE m_type{ D3D12_COMMAND_LIST_TYPE_DIRECT };

        std::mutex m_submitMutex;
        uint64_t m_nextFenceValue{ 1 };
        std::atomic<uint64_t> m_lastCompletedFenceValue{ 0 };
        std::atomic<bool> m_deviceRemoved{ false };
    };

} // namespace Arcueid::RHI::DX12