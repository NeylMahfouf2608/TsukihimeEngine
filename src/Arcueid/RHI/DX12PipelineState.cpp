#include "DX12PipelineState.h"
#include <cassert>
#include <stdexcept>

namespace {
    template <typename T, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type>
    struct alignas(void*) PipelineStateSubobject {
        D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type{ Type };
        T value{};
    };
    struct MeshPipelineStateStream {
        PipelineStateSubobject<ID3D12RootSignature*, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE> rootSignature;
        PipelineStateSubobject<D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS> as;
        PipelineStateSubobject<D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS> ms;
        PipelineStateSubobject<D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS> ps;
        PipelineStateSubobject<D3D12_RASTERIZER_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER> rasterizer;
        PipelineStateSubobject<D3D12_BLEND_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND> blend;
        PipelineStateSubobject<D3D12_DEPTH_STENCIL_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL> depthStencil;
        PipelineStateSubobject<D3D12_RT_FORMAT_ARRAY, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS> rtvFormats;
        PipelineStateSubobject<DXGI_FORMAT, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT> dsvFormat;
        PipelineStateSubobject<DXGI_SAMPLE_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC> sampleDesc;
    };
}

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

        psoDesc.DepthStencilState.DepthEnable = desc.depthEnable ? TRUE : FALSE;
        psoDesc.DepthStencilState.DepthWriteMask = desc.depthEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        psoDesc.DepthStencilState.StencilEnable = FALSE;
        psoDesc.DSVFormat = desc.depthEnable ? desc.dsvFormat : DXGI_FORMAT_UNKNOWN;

        psoDesc.SampleMask = UINT_MAX;
        psoDesc.PrimitiveTopologyType = desc.topologyType;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = desc.rtvFormat;
        psoDesc.SampleDesc.Count = 1;
        psoDesc.SampleDesc.Quality = 0;
        psoDesc.DepthStencilState.DepthFunc = desc.depthFunc;



        if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_pipelineState)))) {
            throw std::runtime_error("Failed to create Graphics Pipeline State Object.");
        }
    }

    void DX12PipelineState::InitializeMesh(ID3D12Device10* device, const MeshPipelineDesc& desc) {
        assert(device != nullptr);
        assert(desc.rootSignature != nullptr);
        assert(desc.meshShader != nullptr && desc.meshShader->IsValid());
        assert(desc.pixelShader != nullptr && desc.pixelShader->IsValid());

        MeshPipelineStateStream stream{};
        stream.rootSignature.value = desc.rootSignature;
        stream.ms.value = { desc.meshShader->GetBufferPointer(), desc.meshShader->GetBufferSize() };
        stream.ps.value = { desc.pixelShader->GetBufferPointer(), desc.pixelShader->GetBufferSize() };

        if (desc.amplificationShader && desc.amplificationShader->IsValid()) {
            stream.as.value = { desc.amplificationShader->GetBufferPointer(), desc.amplificationShader->GetBufferSize() };
        }

        stream.rasterizer.value.FillMode = desc.fillMode;
        stream.rasterizer.value.CullMode = desc.cullMode;
        stream.rasterizer.value.FrontCounterClockwise = FALSE;
        stream.rasterizer.value.DepthClipEnable = TRUE;

        stream.blend.value.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        stream.depthStencil.value.DepthEnable = desc.depthEnable ? TRUE : FALSE;
        stream.depthStencil.value.DepthWriteMask = desc.depthEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        stream.depthStencil.value.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        stream.depthStencil.value.StencilEnable = FALSE;

        stream.rtvFormats.value.NumRenderTargets = 1;
        stream.rtvFormats.value.RTFormats[0] = desc.rtvFormat;
        stream.dsvFormat.value = desc.depthEnable ? desc.dsvFormat : DXGI_FORMAT_UNKNOWN;
        stream.sampleDesc.value = { 1, 0 };
        stream.depthStencil.value.DepthFunc = desc.depthFunc;

        D3D12_PIPELINE_STATE_STREAM_DESC streamDesc{};
        streamDesc.SizeInBytes = sizeof(stream);
        streamDesc.pPipelineStateSubobjectStream = &stream;

        if (FAILED(device->CreatePipelineState(&streamDesc, IID_PPV_ARGS(&m_pipelineState)))) {
            throw std::runtime_error("Failed to create Mesh Pipeline State Object.");
        }
    }

    void DX12PipelineState::Shutdown() noexcept {
        m_pipelineState.Reset();
    }

}