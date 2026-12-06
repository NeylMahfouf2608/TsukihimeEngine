#include "Arcueid/Platforms/Window.h"
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include "Arcueid/RHI/DX12CommandContext.h"
#include "Arcueid/RHI/DX12DescriptorManager.h"
#include "Arcueid/RHI/DX12SwapChain.h"
#include "Arcueid/RHI/DX12ShaderCompiler.h"
#include "Arcueid/RHI/DX12RootSignature.h"
#include "Arcueid/RHI/DX12Buffer.h"
#include "Arcueid/RHI/DX12PipelineState.h"

#include <array>
#include <iostream>

using namespace Arcueid::Platform;
using namespace Arcueid::RHI::DX12;

struct Vertex {
    float position[3];
    float color[3];
};

constexpr std::string_view kTriangleShader = R"(
    struct Vertex {
        float3 position;
        float3 color;
    };

    struct DrawConstants {
        uint vertexBufferIndex;
    };
    ConstantBuffer<DrawConstants> gDraw : register(b0);

    struct VSOutput {
        float4 position : SV_Position;
        float3 color : COLOR0;
    };

    [shader("vertex")]
    VSOutput vsMain(uint vertexID : SV_VertexID) {
        StructuredBuffer<Vertex> vertices = ResourceDescriptorHeap[gDraw.vertexBufferIndex];
        Vertex v = vertices[vertexID];

        VSOutput output;
        output.position = float4(v.position, 1.0);
        output.color = v.color;
        return output;
    }

    [shader("pixel")]
    float4 psMain(VSOutput input) : SV_Target {
        return float4(input.color, 1.0);
    }
)";

int main() {
    try {
        ArcWindow window;
        window.Initialize({ 1280, 720, "Tsukihime Engine - Shiki" });

        DX12Device device;
        device.Initialize();

        DX12CommandQueue directQueue;
        directQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT);

        DX12DescriptorManager descriptorManager;
        descriptorManager.Initialize(device.GetD3D12Device());

        DX12SwapChain swapChain;
        swapChain.Initialize(&device, &directQueue, &descriptorManager, window.GetNativeHandle(), window.GetWidth(), window.GetHeight());

        DX12CommandContext commandContext;
        commandContext.Initialize(device.GetD3D12Device(), &directQueue, D3D12_COMMAND_LIST_TYPE_DIRECT);

        DX12ShaderCompiler shaderCompiler;
        shaderCompiler.Initialize();
        ShaderBytecode vsBytecode = shaderCompiler.CompileFromSource("BindlessTriangle", kTriangleShader, "vsMain");
        ShaderBytecode psBytecode = shaderCompiler.CompileFromSource("BindlessTriangle", kTriangleShader, "psMain");

        DX12RootSignature rootSignature;
        rootSignature.InitializeBindless(device.GetD3D12Device());

        DX12PipelineState trianglePSO;
        GraphicsPipelineDesc psoDesc{};
        psoDesc.rootSignature = rootSignature.GetD3D12RootSignature();
        psoDesc.vertexShader = &vsBytecode;
        psoDesc.pixelShader = &psBytecode;
        psoDesc.rtvFormat = DX12SwapChain::FORMAT;
        trianglePSO.InitializeGraphics(device.GetD3D12Device(), psoDesc);

        const std::array<Vertex, 3> vertices = { {
            { { 0.0f,  0.5f, 0.0f },{ 1.f, 0.25f, 0.25f } },
            { { 0.5f, -0.5f, 0.0f },{ 0.25f, 1.f, 0.5f } },
            { { -0.5f, -0.5f, 0.0f },{ 0.25f, 0.5f, 1.f } }
        } };

        DX12Buffer vertexBuffer;
        BufferDesc vbDesc{};
        vbDesc.usage = BufferUsage::Upload;
        vbDesc.sizeInBytes = sizeof(vertices);
        vbDesc.stride = sizeof(Vertex);
        vbDesc.createSRV = true;
        vertexBuffer.Initialize(device.GetD3D12Device(), &descriptorManager, vbDesc);
        vertexBuffer.UpdateData(vertices.data(), sizeof(vertices));

        std::array<uint64_t, DX12CommandContext::FRAME_BUFFER_COUNT> frameFences{};
        uint32_t frameIndex = 0;

        while (!window.ShouldClose()) {
            window.PollEvents();

            if (window.ConsumeResize()) {
                swapChain.Resize(window.GetWidth(), window.GetHeight());
                frameFences.fill(0);
            }

            const uint32_t slot = frameIndex % DX12CommandContext::FRAME_BUFFER_COUNT;
            if (frameFences[slot] != 0) {
                directQueue.WaitForFenceValue(frameFences[slot]);
            }

            descriptorManager.ProcessDeferredReleases(directQueue.GetLastCompletedFence());

            commandContext.Begin(frameIndex);
            ID3D12GraphicsCommandList7* cmd = commandContext.GetCommandList();

            descriptorManager.BindShaderVisibleHeaps(cmd);

            ID3D12Resource* backBuffer = swapChain.GetCurrentBackBuffer();
            D3D12_CPU_DESCRIPTOR_HANDLE rtv = swapChain.GetCurrentRTV().cpuHandle;

            // Transition Present -> RenderTarget
            D3D12_TEXTURE_BARRIER toRenderTarget{};
            toRenderTarget.SyncBefore = D3D12_BARRIER_SYNC_NONE;
            toRenderTarget.SyncAfter = D3D12_BARRIER_SYNC_RENDER_TARGET;
            toRenderTarget.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
            toRenderTarget.AccessAfter = D3D12_BARRIER_ACCESS_RENDER_TARGET;
            toRenderTarget.LayoutBefore = D3D12_BARRIER_LAYOUT_PRESENT;
            toRenderTarget.LayoutAfter = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
            toRenderTarget.pResource = backBuffer;
            toRenderTarget.Subresources = { 0, 1, 0, 1, 0, 1 };

            D3D12_BARRIER_GROUP barrierGroup{};
            barrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
            barrierGroup.NumBarriers = 1;
            barrierGroup.pTextureBarriers = &toRenderTarget;
            cmd->Barrier(1, &barrierGroup);

            const float clearColor[4] = { 0.08f, 0.09f, 0.14f, 1.0f };
            cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
            cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

            D3D12_VIEWPORT viewport{ 0.0f, 0.0f, static_cast<float>(swapChain.GetWidth()), static_cast<float>(swapChain.GetHeight()), 0.0f, 1.0f };
            D3D12_RECT scissorRect{ 0, 0, static_cast<LONG>(swapChain.GetWidth()), static_cast<LONG>(swapChain.GetHeight()) };
            cmd->RSSetViewports(1, &viewport);
            cmd->RSSetScissorRects(1, &scissorRect);

            cmd->SetGraphicsRootSignature(rootSignature.GetD3D12RootSignature());
            cmd->SetPipelineState(trianglePSO.GetD3D12PipelineState());
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            const uint32_t vbIndex = vertexBuffer.GetSRVIndex();
            cmd->SetGraphicsRoot32BitConstants(DX12RootSignature::ROOT_CONSTANTS_SLOT, 1, &vbIndex, 0);
            cmd->DrawInstanced(3, 1, 0, 0);

            // Transition RenderTarget -> Present
            D3D12_TEXTURE_BARRIER toPresent{};
            toPresent.SyncBefore = D3D12_BARRIER_SYNC_RENDER_TARGET;
            toPresent.SyncAfter = D3D12_BARRIER_SYNC_NONE;
            toPresent.AccessBefore = D3D12_BARRIER_ACCESS_RENDER_TARGET;
            toPresent.AccessAfter = D3D12_BARRIER_ACCESS_NO_ACCESS;
            toPresent.LayoutBefore = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
            toPresent.LayoutAfter = D3D12_BARRIER_LAYOUT_PRESENT;
            toPresent.pResource = backBuffer;
            toPresent.Subresources = { 0, 1, 0, 1, 0, 1 };

            barrierGroup.pTextureBarriers = &toPresent;
            cmd->Barrier(1, &barrierGroup);

            frameFences[slot] = commandContext.Execute();
            swapChain.Present(true);
            ++frameIndex;
        }

        directQueue.Flush();
    }
    catch (const std::exception& e) {
        std::cerr << "[Fatal] " << e.what() << std::endl;
        return 1;
    }

    return 0;
}