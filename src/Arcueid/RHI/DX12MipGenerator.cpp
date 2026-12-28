#include "DX12MipGenerator.h"
#include "DX12CommandQueue.h"
#include "DX12DescriptorManager.h"
#include "DX12ShaderCompiler.h"
#include "DX12Texture.h"
#include <algorithm>
#include <stdexcept>
#include <vector>

namespace Arcueid::RHI::DX12 {

    namespace {
        struct MipConstants {
            uint32_t srcTexIndex;
            uint32_t dstTexIndex;
            uint32_t samplerIndex;
            uint32_t srcMipLevel;
            uint32_t dstWidth;
            uint32_t dstHeight;
            uint32_t isSRGB;
            uint32_t pad;
        };

        DXGI_FORMAT ToUAVFormat(DXGI_FORMAT format) noexcept {
            if (format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format == DXGI_FORMAT_R8G8B8A8_TYPELESS) {
                return DXGI_FORMAT_R8G8B8A8_UNORM;
            }
            return format;
        }
    }

    void DX12MipmapGenerator::Initialize(
        ID3D12Device10* device,
        DX12DescriptorManager* descriptorManager,
        const DX12ShaderCompiler& shaderCompiler) {

        Shutdown();
        m_descManager = descriptorManager;
        D3D12_ROOT_PARAMETER1 rootParam{};
        rootParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rootParam.Constants.ShaderRegister = 0;
        rootParam.Constants.RegisterSpace = 0;
        rootParam.Constants.Num32BitValues = sizeof(MipConstants) / sizeof(uint32_t);
        rootParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_VERSIONED_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
        rsDesc.Desc_1_1.NumParameters = 1;
        rsDesc.Desc_1_1.pParameters = &rootParam;
        rsDesc.Desc_1_1.Flags =
            D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
            D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

        Microsoft::WRL::ComPtr<ID3DBlob> serialized, error;
        if (FAILED(D3D12SerializeVersionedRootSignature(&rsDesc, &serialized, &error))) {
            throw std::runtime_error("Failed to serialize MipmapGenerator root signature.");
        }
        if (FAILED(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)))) {
            throw std::runtime_error("Failed to create MipmapGenerator root signature.");
        }

        ShaderBytecode csBytecode = shaderCompiler.CompileFromFile("GenerateMips", "csMain", "cs_6_6");

        D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = m_rootSignature.Get();
        psoDesc.CS = { csBytecode.GetBufferPointer(), csBytecode.GetBufferSize()};

        if (FAILED(device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&m_pso)))) {
            throw std::runtime_error("Failed to create MipmapGenerator compute PSO.");
        }

        D3D12_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampDesc.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampDesc.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampDesc.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampDesc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampDesc.MaxLOD = D3D12_FLOAT32_MAX;
        m_linearClampSampler = descriptorManager->CreateSampler(sampDesc);
    }

    DX12MipmapGenerator::~DX12MipmapGenerator()
    {
        Shutdown();
    }

    void DX12MipmapGenerator::Shutdown() noexcept {
        if (m_descManager && m_linearClampSampler != DescriptorHandle::INVALID_INDEX)
        {
            m_descManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, m_linearClampSampler);
        }
        m_pso.Reset();
        m_rootSignature.Reset();
        m_linearClampSampler = 0xFFFFFFFFu;
        m_descManager = nullptr;
    }

    void DX12MipmapGenerator::Generate(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        DX12DescriptorManager* descriptorManager,
        DX12Texture& texture) const {

        const uint32_t mipCount = texture.GetMipLevels();
        if (mipCount <= 1) {
            return;
        }

        std::vector<DescriptorHandle> uavHandles;
        uavHandles.reserve(mipCount - 1);
        const DXGI_FORMAT uavFormat = ToUAVFormat(texture.GetFormat());

        for (uint32_t mip = 1; mip < mipCount; ++mip) {
            DescriptorHandle h = descriptorManager->Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
            uavDesc.Format = uavFormat;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uavDesc.Texture2D.MipSlice = mip;
            device->CreateUnorderedAccessView(texture.GetResource(), nullptr, &uavDesc, h.cpuHandle);
            uavHandles.push_back(h);
        }

        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> alloc;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList7> cmd;
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
        device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), m_pso.Get(), IID_PPV_ARGS(&cmd));

        ID3D12DescriptorHeap* heaps[] = {
            descriptorManager->GetHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV),
            descriptorManager->GetHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)
        };
        cmd->SetDescriptorHeaps(2, heaps);
        cmd->SetComputeRootSignature(m_rootSignature.Get());

        // Transition mips 1..N-1 : COMMON -> UNORDERED_ACCESS
        D3D12_TEXTURE_BARRIER toUav{};
        toUav.SyncBefore = D3D12_BARRIER_SYNC_NONE;
        toUav.SyncAfter = D3D12_BARRIER_SYNC_COMPUTE_SHADING;
        toUav.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
        toUav.AccessAfter = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
        toUav.LayoutBefore = D3D12_BARRIER_LAYOUT_COMMON;
        toUav.LayoutAfter = D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS;
        toUav.pResource = texture.GetResource();
        toUav.Subresources = { 1, mipCount - 1, 0, 1, 0, 1 };

        D3D12_BARRIER_GROUP group{};
        group.Type = D3D12_BARRIER_TYPE_TEXTURE;
        group.NumBarriers = 1;
        group.pTextureBarriers = &toUav;
        cmd->Barrier(1, &group);

        const uint32_t isSRGB = (texture.GetFormat() == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) ? 1u : 0u;

        for (uint32_t srcMip = 0; srcMip < mipCount - 1; ++srcMip) {
            const uint32_t dstMip = srcMip + 1;
            const uint32_t dstW = std::max(1u, texture.GetWidth() >> dstMip);
            const uint32_t dstH = std::max(1u, texture.GetHeight() >> dstMip);

            MipConstants c{};
            c.srcTexIndex = texture.GetSRVIndex();
            c.dstTexIndex = uavHandles[dstMip - 1].index;
            c.samplerIndex = m_linearClampSampler;
            c.srcMipLevel = srcMip;
            c.dstWidth = dstW;
            c.dstHeight = dstH;
            c.isSRGB = isSRGB;

            cmd->SetComputeRoot32BitConstants(0, sizeof(MipConstants) / sizeof(uint32_t), &c, 0);
            cmd->Dispatch((dstW + 7) / 8, (dstH + 7) / 8, 1);

            D3D12_TEXTURE_BARRIER uavToSrv{};
            uavToSrv.SyncBefore = D3D12_BARRIER_SYNC_COMPUTE_SHADING;
            uavToSrv.SyncAfter = D3D12_BARRIER_SYNC_ALL_SHADING;
            uavToSrv.AccessBefore = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
            uavToSrv.AccessAfter = D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
            uavToSrv.LayoutBefore = D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS;
            uavToSrv.LayoutAfter = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
            uavToSrv.pResource = texture.GetResource();
            uavToSrv.Subresources = { dstMip, 1, 0, 1, 0, 1 };

            group.pTextureBarriers = &uavToSrv;
            cmd->Barrier(1, &group);
        }

        cmd->Close();
        ID3D12CommandList* lists[] = { cmd.Get() };
        queue->GetD3D12Queue()->ExecuteCommandLists(1, lists);
        queue->Flush();

        for (const auto& h : uavHandles) {
            descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, h.index);
        }
    }
}
