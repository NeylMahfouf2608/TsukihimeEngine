#include "DX12Texture.h"
#include <cassert>
#include <stdexcept>
#include "DX12CommandQueue.h"
#include <cstring>
#include <algorithm>
#include <bit>

namespace Arcueid::RHI::DX12 {

    namespace {
        DXGI_FORMAT ToResourceFormat(DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) noexcept {
            if ((flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0 &&
                format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
                return DXGI_FORMAT_R8G8B8A8_TYPELESS;
            }
            return format;
        }
    }


    DX12Texture::~DX12Texture() {
        Shutdown();
    }

    void DX12Texture::Initialize(
        ID3D12Device10* device,
        DX12DescriptorManager* descriptorManager,
        const TextureDesc& desc) {
        assert(device != nullptr);
        assert(desc.width > 0 && desc.height > 0);

        if (desc.createDSV || desc.createSRV) {
            assert(descriptorManager != nullptr);
        }

        Shutdown();

        m_desc = desc;
        if (m_desc.mipLevels == 0)
        {
            m_desc.mipLevels = CalculateMipLevels(desc.width, desc.height);
        }
        m_descriptorManager = descriptorManager;

        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        heapProps.CreationNodeMask = 1;
        heapProps.VisibleNodeMask = 1;

        D3D12_RESOURCE_DESC1 resourceDesc{};
        resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        resourceDesc.Alignment = 0;
        resourceDesc.Width = desc.width;
        resourceDesc.Height = desc.height;
        resourceDesc.DepthOrArraySize = 1;
        resourceDesc.SampleDesc.Count = 1;
        resourceDesc.SampleDesc.Quality = 0;
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        resourceDesc.Flags = desc.flags;
        resourceDesc.MipLevels = m_desc.mipLevels;
        resourceDesc.Format = ToResourceFormat(m_desc.format, m_desc.flags);


        D3D12_CLEAR_VALUE clearValue{};
        const D3D12_CLEAR_VALUE* pClearValue = nullptr;
        if ((desc.flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0) {
            clearValue.Format = desc.format;
            clearValue.DepthStencil.Depth = desc.clearDepth;
            clearValue.DepthStencil.Stencil = 0;
            pClearValue = &clearValue;
        }

        if (FAILED(device->CreateCommittedResource3(
            &heapProps,
            D3D12_HEAP_FLAG_NONE,
            &resourceDesc,
            desc.initialLayout,
            pClearValue,
            nullptr,
            0,
            nullptr,
            IID_PPV_ARGS(&m_resource)))) {
            throw std::runtime_error("Failed to create D3D12 Texture resource.");
        }

        if (desc.createDSV) {
            CreateDSV(device);
        }

        if (desc.createSRV) {
            CreateSRV(device);
        }
    }

    void DX12Texture::Shutdown() noexcept {
        if (m_descriptorManager) {
            if (m_dsvHandle.IsValid()) {
                m_descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, m_dsvHandle.index);
                m_dsvHandle = {};
            }
            if (m_srvHandle.IsValid()) {
                m_descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, m_srvHandle.index);
                m_srvHandle = {};
            }
        }

        m_resource.Reset();
        m_descriptorManager = nullptr;
        m_desc = {};
    }

    void DX12Texture::CreateDSV(ID3D12Device10* device) {
        m_dsvHandle = m_descriptorManager->Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        if (!m_dsvHandle.IsValid()) {
            throw std::runtime_error("Failed to allocate DSV descriptor for DX12Texture.");
        }

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = m_desc.format;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dsvDesc.Flags = D3D12_DSV_FLAG_NONE;

        device->CreateDepthStencilView(m_resource.Get(), &dsvDesc, m_dsvHandle.cpuHandle);
    }

    void DX12Texture::CreateSRV(ID3D12Device10* device) {
        m_srvHandle = m_descriptorManager->Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (!m_srvHandle.IsValid()) {
            throw std::runtime_error("Failed to allocate SRV descriptor for DX12Texture.");
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = m_desc.format;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels = m_desc.mipLevels;

        device->CreateShaderResourceView(m_resource.Get(), &srvDesc, m_srvHandle.cpuHandle);
    }

    DX12Texture::DX12Texture(DX12Texture&& other) noexcept
        : m_desc(other.m_desc)
        , m_descriptorManager(other.m_descriptorManager)
        , m_resource(std::move(other.m_resource))
        , m_dsvHandle(other.m_dsvHandle)
        , m_srvHandle(other.m_srvHandle) {
        other.m_desc = {};
        other.m_descriptorManager = nullptr;
        other.m_dsvHandle = {};
        other.m_srvHandle = {};
    }

    DX12Texture& DX12Texture::operator=(DX12Texture&& other) noexcept {
        if (this != &other) {
            Shutdown();
            m_desc = other.m_desc;
            m_descriptorManager = other.m_descriptorManager;
            m_resource = std::move(other.m_resource);
            m_dsvHandle = other.m_dsvHandle;
            m_srvHandle = other.m_srvHandle;

            other.m_desc = {};
            other.m_descriptorManager = nullptr;
            other.m_dsvHandle = {};
            other.m_srvHandle = {};
        }
        return *this;
    }

    void DX12Texture::UploadToGPU(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        const void* pixels,
        uint32_t bytesPerPixel) {
        assert(device != nullptr && queue != nullptr && pixels != nullptr);
        assert(m_resource != nullptr);

        const D3D12_RESOURCE_DESC dstDesc = m_resource->GetDesc();

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT numRows = 0;
        UINT64 rowSizeInBytes = 0;
        UINT64 totalBytes = 0;
        device->GetCopyableFootprints(&dstDesc, 0, 1, 0, &footprint, &numRows, &rowSizeInBytes, &totalBytes);

        if (footprint.Footprint.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS)
        {
            footprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;    
        }

        D3D12_HEAP_PROPERTIES uploadHeap{};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

        D3D12_RESOURCE_DESC stagingDesc{};
        stagingDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        stagingDesc.Width = totalBytes;
        stagingDesc.Height = 1;
        stagingDesc.DepthOrArraySize = 1;
        stagingDesc.MipLevels = 1;
        stagingDesc.SampleDesc.Count = 1;
        stagingDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ComPtr<ID3D12Resource> stagingBuffer;
        if (FAILED(device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &stagingDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&stagingBuffer)))) {
            throw std::runtime_error("Failed to create texture staging buffer.");
        }

        uint8_t* mapped = nullptr;
        if (FAILED(stagingBuffer->Map(0, nullptr, reinterpret_cast<void**>(&mapped)))) {
            throw std::runtime_error("Failed to map texture staging buffer.");
        }

        const uint8_t* src = static_cast<const uint8_t*>(pixels);
        const size_t srcRowPitch = static_cast<size_t>(m_desc.width) * bytesPerPixel;
        for (UINT y = 0; y < numRows; ++y) {
            std::memcpy(
                mapped + footprint.Offset + static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                src + static_cast<size_t>(y) * srcRowPitch,
                srcRowPitch
            );
        }
        stagingBuffer->Unmap(0, nullptr);

        ComPtr<ID3D12CommandAllocator> alloc;
        ComPtr<ID3D12GraphicsCommandList7> cmd;
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
            FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd)))) {
            throw std::runtime_error("Failed to create command list for texture upload.");
        }

        D3D12_TEXTURE_BARRIER toCopyDest{};
        toCopyDest.SyncBefore = D3D12_BARRIER_SYNC_NONE;
        toCopyDest.SyncAfter = D3D12_BARRIER_SYNC_COPY;
        toCopyDest.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
        toCopyDest.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST;
        toCopyDest.LayoutBefore = m_desc.initialLayout;
        toCopyDest.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_DEST;
        toCopyDest.pResource = m_resource.Get();
        toCopyDest.Subresources = { 0, 1, 0, 1, 0, 1 };

        D3D12_BARRIER_GROUP barrierGroup{};
        barrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
        barrierGroup.NumBarriers = 1;
        barrierGroup.pTextureBarriers = &toCopyDest;
        cmd->Barrier(1, &barrierGroup);

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = m_resource.Get();
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dstLoc.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = stagingBuffer.Get();
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLoc.PlacedFootprint = footprint;

        cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

        D3D12_TEXTURE_BARRIER toShaderResource{};
        toShaderResource.SyncBefore = D3D12_BARRIER_SYNC_COPY;
        toShaderResource.SyncAfter = D3D12_BARRIER_SYNC_ALL_SHADING;
        toShaderResource.AccessBefore = D3D12_BARRIER_ACCESS_COPY_DEST;
        toShaderResource.AccessAfter = D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        toShaderResource.LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST;
        toShaderResource.LayoutAfter = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
        toShaderResource.pResource = m_resource.Get();
        toShaderResource.Subresources = { 0, 1, 0, 1, 0, 1 };

        barrierGroup.pTextureBarriers = &toShaderResource;
        cmd->Barrier(1, &barrierGroup);

        cmd->Close();
        ID3D12CommandList* lists[] = { cmd.Get() };
        queue->GetD3D12Queue()->ExecuteCommandLists(1, lists);
        queue->Flush();
    }

    uint32_t DX12Texture::CalculateMipLevels(uint32_t width, uint32_t height) noexcept {
        return std::max(1u, static_cast<uint32_t>(std::bit_width(std::max(width, height))));
    }

}