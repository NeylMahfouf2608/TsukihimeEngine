#include "DX12Texture.h"
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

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
        resourceDesc.MipLevels = 1;
        resourceDesc.Format = desc.format;
        resourceDesc.SampleDesc.Count = 1;
        resourceDesc.SampleDesc.Quality = 0;
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        resourceDesc.Flags = desc.flags;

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
        srvDesc.Texture2D.MipLevels = 1;

        device->CreateShaderResourceView(m_resource.Get(), &srvDesc, m_srvHandle.cpuHandle);
    }

}