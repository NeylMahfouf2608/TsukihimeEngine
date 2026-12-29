#pragma once

#include "DX12DescriptorManager.h"
#include <directx/d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    class DX12Device;
    class DX12CommandQueue;

    class DX12SwapChain {
    public:
        static constexpr uint32_t BUFFER_COUNT = 3;
        static constexpr DXGI_FORMAT FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM;
        static constexpr DXGI_FORMAT RTV_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;

        DX12SwapChain() = default;
        ~DX12SwapChain();

        DX12SwapChain(const DX12SwapChain&) = delete;
        DX12SwapChain& operator=(const DX12SwapChain&) = delete;

        void Initialize(
            DX12Device* device,
            DX12CommandQueue* directQueue,
            DX12DescriptorManager* descriptorManager,
            void* nativeWindowHandle,
            uint32_t width,
            uint32_t height
        );
        void Shutdown() noexcept;

        void Resize(uint32_t width, uint32_t height);
        void Present(bool vsync = true);

        [[nodiscard]] ID3D12Resource* GetCurrentBackBuffer() const noexcept { return m_backBuffers[m_currentBackBufferIndex].Get(); }
        [[nodiscard]] DescriptorHandle GetCurrentRTV() const noexcept { return m_rtvHandles[m_currentBackBufferIndex]; }
        [[nodiscard]] uint32_t GetCurrentBackBufferIndex() const noexcept { return m_currentBackBufferIndex; }
        [[nodiscard]] uint32_t GetWidth() const noexcept { return m_width; }
        [[nodiscard]] uint32_t GetHeight() const noexcept { return m_height; }

    private:
        void CreateRenderTargetViews();
        void ReleaseBackBuffers() noexcept;

        DX12Device* m_device{ nullptr };
        DX12CommandQueue* m_directQueue{ nullptr };
        DX12DescriptorManager* m_descriptorManager{ nullptr };

        ComPtr<IDXGISwapChain4> m_swapChain;
        std::array<ComPtr<ID3D12Resource>, BUFFER_COUNT> m_backBuffers;
        std::array<DescriptorHandle, BUFFER_COUNT> m_rtvHandles;

        uint32_t m_width{ 0 };
        uint32_t m_height{ 0 };
        uint32_t m_currentBackBufferIndex{ 0 };
        bool m_tearingSupported{ false };
    };

}