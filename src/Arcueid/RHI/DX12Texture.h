#pragma once

#include "DX12DescriptorManager.h"
#include <directx/d3d12.h>
#include <wrl/client.h>
#include <cstdint>

namespace Arcueid::RHI::DX12 {
    class DX12CommandQueue;

    using Microsoft::WRL::ComPtr;

    struct TextureDesc {
        uint32_t width{ 1 };
        uint32_t height{ 1 };
        uint32_t mipLevels{ 1 };
        DXGI_FORMAT format{ DXGI_FORMAT_R8G8B8A8_UNORM };
        D3D12_RESOURCE_FLAGS flags{ D3D12_RESOURCE_FLAG_NONE };
        D3D12_BARRIER_LAYOUT initialLayout{ D3D12_BARRIER_LAYOUT_COMMON };
        bool createDSV{ false };
        bool createSRV{ false };
        float clearDepth{ 1.0f };
    };

    class DX12Texture {
    public:
        DX12Texture() = default;
        ~DX12Texture();

        DX12Texture(const DX12Texture&) = delete;
        DX12Texture& operator=(const DX12Texture&) = delete;

        DX12Texture(DX12Texture&& other) noexcept;
        DX12Texture& operator=(DX12Texture&& other) noexcept;

        void Initialize(
            ID3D12Device10* device,
            DX12DescriptorManager* descriptorManager,
            const TextureDesc& desc
        );

        void UploadToGPU(
            ID3D12Device10* device,
            DX12CommandQueue* queue,
            const void* pixels,
            uint32_t bytesPerPixel = 4);
        void Shutdown() noexcept;

        [[nodiscard]] ID3D12Resource* GetResource() const noexcept { return m_resource.Get(); }
        [[nodiscard]] DescriptorHandle GetDSV() const noexcept { return m_dsvHandle; }
        [[nodiscard]] uint32_t GetSRVIndex() const noexcept { return m_srvHandle.index; }
        [[nodiscard]] uint32_t GetWidth() const noexcept { return m_desc.width; }
        [[nodiscard]] uint32_t GetHeight() const noexcept { return m_desc.height; }
        [[nodiscard]] DXGI_FORMAT GetFormat() const noexcept { return m_desc.format; }
        [[nodiscard]] uint32_t GetMipLevels() const noexcept { return m_desc.mipLevels; }
        [[nodiscard]] static uint32_t CalculateMipLevels(uint32_t width, uint32_t height) noexcept;

    private:
        void CreateDSV(ID3D12Device10* device);
        void CreateSRV(ID3D12Device10* device);

        TextureDesc m_desc{};
        DX12DescriptorManager* m_descriptorManager{ nullptr };
        ComPtr<ID3D12Resource> m_resource;
        DescriptorHandle m_dsvHandle{};
        DescriptorHandle m_srvHandle{};
    };

}