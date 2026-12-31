#pragma once

#include <directx/d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    class DX12CommandQueue;

    class DX12CommandContext {
    public:
        static constexpr uint32_t FRAME_BUFFER_COUNT = 3;

        DX12CommandContext() = default;
        ~DX12CommandContext();

        DX12CommandContext(const DX12CommandContext&) = delete;
        DX12CommandContext& operator=(const DX12CommandContext&) = delete;

        void Initialize(ID3D12Device10* device, DX12CommandQueue* targetQueue,
                        D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT);
        void Shutdown() noexcept;

        void Begin(uint32_t frameIndex);
        uint64_t Execute();

        [[nodiscard]] ID3D12GraphicsCommandList7* GetCommandList() const noexcept { return m_commandList.Get(); }
        [[nodiscard]] D3D12_COMMAND_LIST_TYPE GetType() const noexcept { return m_type; }

    private:
        std::array<ComPtr<ID3D12CommandAllocator>, FRAME_BUFFER_COUNT> m_allocators;
        ComPtr<ID3D12GraphicsCommandList7> m_commandList;

        DX12CommandQueue* m_targetQueue{nullptr};
        D3D12_COMMAND_LIST_TYPE m_type{D3D12_COMMAND_LIST_TYPE_DIRECT};
        uint32_t m_currentFrameIndex{0};
        bool m_isRecording{false};
    };

} // namespace Arcueid::RHI::DX12