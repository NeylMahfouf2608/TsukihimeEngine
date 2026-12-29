#pragma once

#include "DX12ShaderCompiler.h"
#include <directx/d3d12.h>
#include <wrl/client.h>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    struct GraphicsPipelineDesc {
        ID3D12RootSignature* rootSignature{ nullptr };
        const ShaderBytecode* vertexShader{ nullptr };
        const ShaderBytecode* pixelShader{ nullptr };
        DXGI_FORMAT rtvFormat{ DXGI_FORMAT_R8G8B8A8_UNORM };
        D3D12_CULL_MODE cullMode{ D3D12_CULL_MODE_NONE };
        D3D12_FILL_MODE fillMode{ D3D12_FILL_MODE_SOLID };
        D3D12_PRIMITIVE_TOPOLOGY_TYPE topologyType{ D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE };
        DXGI_FORMAT dsvFormat{ DXGI_FORMAT_UNKNOWN };
        D3D12_COMPARISON_FUNC depthFunc{ D3D12_COMPARISON_FUNC_GREATER_EQUAL };
        bool depthEnable{ false };
    };

    struct MeshPipelineDesc {
        ID3D12RootSignature* rootSignature{ nullptr };
        const ShaderBytecode* meshShader{ nullptr };
        const ShaderBytecode* amplificationShader{ nullptr };
        const ShaderBytecode* pixelShader{ nullptr };
        DXGI_FORMAT rtvFormat{ DXGI_FORMAT_R8G8B8A8_UNORM };
        DXGI_FORMAT dsvFormat{ DXGI_FORMAT_UNKNOWN };
        bool depthEnable{ false };
        D3D12_CULL_MODE cullMode{ D3D12_CULL_MODE_BACK };
        D3D12_FILL_MODE fillMode{ D3D12_FILL_MODE_SOLID };
        D3D12_COMPARISON_FUNC depthFunc{ D3D12_COMPARISON_FUNC_GREATER_EQUAL };

    };

    class DX12PipelineState {
    public:
        DX12PipelineState() = default;
        ~DX12PipelineState();

        DX12PipelineState(const DX12PipelineState&) = delete;
        DX12PipelineState& operator=(const DX12PipelineState&) = delete;

        void InitializeGraphics(ID3D12Device* device, const GraphicsPipelineDesc& desc);
        void InitializeMesh(ID3D12Device10* device, const MeshPipelineDesc& desc);
        void Shutdown() noexcept;

        [[nodiscard]] ID3D12PipelineState* GetD3D12PipelineState() const noexcept { return m_pipelineState.Get(); }

    private:
        ComPtr<ID3D12PipelineState> m_pipelineState;
    };

}