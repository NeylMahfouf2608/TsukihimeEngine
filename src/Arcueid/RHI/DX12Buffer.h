#pragma once

#include "DX12DescriptorManager.h"
#include <directx/d3d12.h>
#include <wrl/client.h>
#include <cstdint>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    class DX12CommandQueue;
    enum class BufferUsage : uint8_t {
        Default,
        Upload,
        Readback
    };

    struct BufferDesc {
        BufferUsage usage{ BufferUsage::Default };
        uint64_t sizeInBytes{ 0 };
        uint32_t stride{ 0 };
        bool createSRV{ false };
        bool createUAV{ false };
    };

    class DX12Buffer {
    public:
        DX12Buffer() = default;
        ~DX12Buffer();

        DX12Buffer(const DX12Buffer&) = delete;
        DX12Buffer& operator=(const DX12Buffer&) = delete;

        void Initialize(
            ID3D12Device10* device,
            DX12DescriptorManager* descriptorManager,
            const BufferDesc& desc
        );
        void Shutdown() noexcept;

        void UpdateData(const void* data, size_t sizeInBytes, size_t offsetInBytes = 0);

        [[nodiscard]] ID3D12Resource* GetResource() const noexcept { return m_resource.Get(); }
        [[nodiscard]] D3D12_GPU_VIRTUAL_ADDRESS GetGPUVirtualAddress() const noexcept;
        [[nodiscard]] uint32_t GetSRVIndex() const noexcept { return m_srvHandle.index; }
        [[nodiscard]] uint32_t GetUAVIndex() const noexcept { return m_uavHandle.index; }
        [[nodiscard]] uint64_t GetSize() const noexcept { return m_desc.sizeInBytes; }
        [[nodiscard]] uint32_t GetStride() const noexcept { return m_desc.stride; }
        [[nodiscard]] void* GetMappedData() const noexcept { return m_mappedData; }
        void UploadToGPU(ID3D12Device10* device, DX12CommandQueue* queue, const void* data, size_t sizeInBytes);

    private:
        void CreateSRV(ID3D12Device10* device);
        void CreateUAV(ID3D12Device10* device);

        BufferDesc m_desc{};
        DX12DescriptorManager* m_descriptorManager{ nullptr };
        ComPtr<ID3D12Resource> m_resource;
        DescriptorHandle m_srvHandle{};
        DescriptorHandle m_uavHandle{};
        void* m_mappedData{ nullptr };
    };

}