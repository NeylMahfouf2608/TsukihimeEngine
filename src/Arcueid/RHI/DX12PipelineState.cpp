#include "DX12PipelineState.h"
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {


    DX12PipelineState::~DX12PipelineState() {
        Shutdown();
    }

    void DX12PipelineState::InitializeGraphics(ID3D12Device* device, const GraphicsPipelineDesc& desc) {
        assert(device != nullptr);
        assert(desc.rootSignature != nullptr);
        assert(desc.vertexShader != nullptr && desc.vertexShader->IsValid());
        assert(desc.pixelShader != nullptr && desc.pixelShader->IsValid());

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = desc.rootSignature;
        psoDesc.VS = { desc.vertexShader->GetBufferPointer(), desc.vertexShader->GetBufferSize() };
        psoDesc.PS = { desc.pixelShader->GetBufferPointer(), desc.pixelShader->GetBufferSize() };

        // Empty InputLayout for bindless vertex pulling
        psoDesc.InputLayout = { nullptr, 0 };

        psoDesc.RasterizerState.FillMode = desc.fillMode;
        psoDesc.RasterizerState.CullMode = desc.cullMode;
        psoDesc.RasterizerState.FrontCounterClockwise = FALSE;
        psoDesc.RasterizerState.DepthClipEnable = TRUE;

        psoDesc.BlendState.AlphaToCoverageEnable = FALSE;
        psoDesc.BlendState.IndependentBlendEnable = FALSE;
        psoDesc.BlendState.RenderTarget[0].BlendEnable = FALSE;
        psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        psoDesc.DepthStencilState.DepthEnable = FALSE;
        psoDesc.DepthStencilState.StencilEnable = FALSE;

        psoDesc.SampleMask = UINT_MAX;
        psoDesc.PrimitiveTopologyType = desc.topologyType;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = desc.rtvFormat;
        psoDesc.SampleDesc.Count = 1;
        psoDesc.SampleDesc.Quality = 0;

        if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_pipelineState)))) {
            throw std::runtime_error("Failed to create Graphics Pipeline State Object.");
        }
    }

    void DX12PipelineState::Shutdown() noexcept {
        m_pipelineState.Reset();
    }

}