#include "DX12RootSignature.h"
#include <array>
#include <cassert>
#include <stdexcept>
#include <string>

namespace Arcueid::RHI::DX12 {

    DX12RootSignature::~DX12RootSignature() {
        Shutdown();
    }

    void DX12RootSignature::InitializeBindless(ID3D12Device* device) {
        assert(device != nullptr);

        std::array<D3D12_ROOT_PARAMETER1, 2> params{};

        // Slot 0: 16x 32-bit Root Constants (b0, space0)
        params[ROOT_CONSTANTS_SLOT].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[ROOT_CONSTANTS_SLOT].Constants.ShaderRegister = 0;
        params[ROOT_CONSTANTS_SLOT].Constants.RegisterSpace = 0;
        params[ROOT_CONSTANTS_SLOT].Constants.Num32BitValues = NUM_ROOT_CONSTANTS;
        params[ROOT_CONSTANTS_SLOT].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        // Slot 1: Root CBV for per-frame constants (b1, space0)
        params[FRAME_CBV_SLOT].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[FRAME_CBV_SLOT].Descriptor.ShaderRegister = 1;
        params[FRAME_CBV_SLOT].Descriptor.RegisterSpace = 0;
        params[FRAME_CBV_SLOT].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
        params[FRAME_CBV_SLOT].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
        desc.Desc_1_1.NumParameters = static_cast<UINT>(params.size());
        desc.Desc_1_1.pParameters = params.data();
        desc.Desc_1_1.NumStaticSamplers = 0;
        desc.Desc_1_1.pStaticSamplers = nullptr;
        desc.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
                              D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

        ComPtr<ID3DBlob> serializedBlob;
        ComPtr<ID3DBlob> errorBlob;
        if (FAILED(D3D12SerializeVersionedRootSignature(&desc, &serializedBlob, &errorBlob))) {
            std::string errorMsg = errorBlob ? std::string(static_cast<const char*>(errorBlob->GetBufferPointer()),
                                                           errorBlob->GetBufferSize())
                                             : "Failed to serialize bindless RootSignature.";
            throw std::runtime_error(errorMsg);
        }

        if (FAILED(device->CreateRootSignature(0, serializedBlob->GetBufferPointer(), serializedBlob->GetBufferSize(),
                                               IID_PPV_ARGS(&m_rootSignature)))) {
            throw std::runtime_error("Failed to create D3D12 bindless RootSignature.");
        }
    }

    void DX12RootSignature::Shutdown() noexcept {
        m_rootSignature.Reset();
    }

} // namespace Arcueid::RHI::DX12