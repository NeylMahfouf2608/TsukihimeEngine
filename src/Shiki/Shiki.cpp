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
#include "Arcueid/RHI/DX12Texture.h"

#include "Arcueid/Scene/Camera.h"
#include "Arcueid/Scene/CameraController.h"
#include "Arcueid/Scene/Mesh.h"
#include "Arcueid/Scene/Model.h"
#include <array>
#include <chrono>
#include <iostream>
#include <vector>

#include <DirectXMath.h>
#include <GLFW/glfw3.h>

using namespace DirectX;
using namespace Arcueid::Platform;
using namespace Arcueid::RHI::DX12;
using namespace Arcueid::Scene;

struct DrawConstants {
    uint32_t vertexBufferIndex;
    uint32_t meshletBufferIndex;
    uint32_t meshletVerticesIndex;
    uint32_t meshletTrianglesIndex;
    uint32_t instanceBufferIndex;
    uint32_t meshletOffset;
    uint32_t instanceIndex;
    uint32_t debugMeshlets;
};

struct alignas(256) FrameConstants {
    XMFLOAT4X4 viewProj;
};

constexpr std::string_view kMeshletShader = R"(
    struct Vertex {
        float3 position;
        float3 normal;
        float2 uv;
    };

    struct Meshlet {
        uint vertexOffset;
        uint triangleOffset;
        uint vertexCount;
        uint triangleCount;
    };

    struct InstanceData {
        float4x4 world;
    };

    struct DrawConstants {
        uint vertexBufferIndex;
        uint meshletBufferIndex;
        uint meshletVerticesIndex;
        uint meshletTrianglesIndex;
        uint instanceBufferIndex;
        uint meshletOffset;
        uint instanceIndex;
        uint debugMeshlets;
    };
    ConstantBuffer<DrawConstants> gDraw : register(b0);

    struct FrameConstants {
        float4x4 viewProj;
    };
    ConstantBuffer<FrameConstants> gFrame : register(b1);

    struct MSOutput {
        float4 position : SV_Position;
        float3 worldNormal : NORMAL0;
        nointerpolation uint meshletID : COLOR1;
    };

    [shader("mesh")]
    [numthreads(128, 1, 1)]
    [outputtopology("triangle")]
    void msMain(
        uint gtid : SV_GroupThreadID,
        uint gid : SV_GroupID,
        out vertices MSOutput verts[64],
        out indices uint3 tris[124])
    {
        StructuredBuffer<Meshlet> meshlets = ResourceDescriptorHeap[gDraw.meshletBufferIndex];
        StructuredBuffer<Vertex> vertices = ResourceDescriptorHeap[gDraw.vertexBufferIndex];
        StructuredBuffer<uint> meshletVertices = ResourceDescriptorHeap[gDraw.meshletVerticesIndex];
        StructuredBuffer<uint> meshletTriangles = ResourceDescriptorHeap[gDraw.meshletTrianglesIndex];
        StructuredBuffer<InstanceData> instances = ResourceDescriptorHeap[gDraw.instanceBufferIndex];

        uint globalMeshletID = gDraw.meshletOffset + gid;
        Meshlet m = meshlets[globalMeshletID];
        InstanceData inst = instances[gDraw.instanceIndex];

        SetMeshOutputCounts(m.vertexCount, m.triangleCount);

        if (gtid < m.vertexCount) {
            uint vertexIndex = meshletVertices[m.vertexOffset + gtid];
            Vertex v = vertices[vertexIndex];
            float4 worldPos = mul(inst.world, float4(v.position, 1.0));
            verts[gtid].position = mul(gFrame.viewProj, worldPos);
            verts[gtid].worldNormal = normalize(mul((float3x3)inst.world, v.normal));
            verts[gtid].meshletID = globalMeshletID;
        }

        if (gtid < m.triangleCount) {
            uint packed = meshletTriangles[m.triangleOffset + gtid];
            tris[gtid] = uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
        }
    }

    float3 MeshletColor(uint id) {
        uint hash = id * 747796405u + 2891336453u;
        hash = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
        hash = (hash >> 22u) ^ hash;
        return float3(
            float(hash & 0xFFu) / 255.0,
            float((hash >> 8u) & 0xFFu) / 255.0,
            float((hash >> 16u) & 0xFFu) / 255.0
        );
    }

    [shader("pixel")]
    float4 psMain(MSOutput input) : SV_Target {
        float3 N = normalize(input.worldNormal);
        float3 L = normalize(float3(0.5, 0.8, -0.4));
        float ndotl = saturate(dot(N, L)) * 0.75 + 0.25;

        if (gDraw.debugMeshlets != 0) {
            return float4(MeshletColor(input.meshletID) * ndotl, 1.0);
        }
        return float4(float3(0.85, 0.86, 0.90) * ndotl, 1.0);
    }
)";

int main(int argc, char** argv) {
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

        DX12Texture depthBuffer;
        auto createDepthBuffer = [&](uint32_t width, uint32_t height) {
            TextureDesc depthDesc{};
            depthDesc.width = width;
            depthDesc.height = height;
            depthDesc.format = DXGI_FORMAT_D32_FLOAT;
            depthDesc.flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            depthDesc.initialLayout = D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE;
            depthDesc.createDSV = true;
            depthDesc.clearDepth = 1.0f;
            depthBuffer.Initialize(device.GetD3D12Device(), &descriptorManager, depthDesc);
            };
        createDepthBuffer(swapChain.GetWidth(), swapChain.GetHeight());

        DX12CommandContext commandContext;
        commandContext.Initialize(device.GetD3D12Device(), &directQueue, D3D12_COMMAND_LIST_TYPE_DIRECT);

        DX12ShaderCompiler shaderCompiler;
        shaderCompiler.Initialize();
        ShaderBytecode msBytecode = shaderCompiler.CompileFromSource("BindlessMeshlet", kMeshletShader, "msMain");
        ShaderBytecode psBytecode = shaderCompiler.CompileFromSource("BindlessMeshlet", kMeshletShader, "psMain");

        DX12RootSignature rootSignature;
        rootSignature.InitializeBindless(device.GetD3D12Device());

        DX12PipelineState meshPSO;
        MeshPipelineDesc psoDesc{};
        psoDesc.rootSignature = rootSignature.GetD3D12RootSignature();
        psoDesc.meshShader = &msBytecode;
        psoDesc.pixelShader = &psBytecode;
        psoDesc.rtvFormat = DX12SwapChain::FORMAT;
        psoDesc.depthEnable = true;
        psoDesc.dsvFormat = DXGI_FORMAT_D32_FLOAT;
        psoDesc.cullMode = D3D12_CULL_MODE_NONE;
        meshPSO.InitializeMesh(device.GetD3D12Device(), psoDesc);

        std::vector<Vertex> sphereVertices;
        std::vector<uint32_t> sphereIndices;
        Mesh::GenerateUVSphere(1.0f, 48, 32, sphereVertices, sphereIndices);

        Model sceneModel;
        if (argc > 1 && std::filesystem::exists(argv[1])) {
            sceneModel.LoadFromGLTF(device.GetD3D12Device(), &directQueue, &descriptorManager, argv[1]);
            std::cout << "[Shiki] Loaded glTF: " << argv[1]
                << " (" << sceneModel.GetDrawItems().size() << " submeshes, "
                << sceneModel.GetTotalMeshletCount() << " meshlets)\n";
        }
        else {
            std::vector<Vertex> sphereVertices;
            std::vector<uint32_t> sphereIndices;
            Mesh::GenerateUVSphere(1.0f, 48, 32, sphereVertices, sphereIndices);
            sceneModel.InitializeFromGeometry(device.GetD3D12Device(), &directQueue, &descriptorManager, sphereVertices, sphereIndices);
        }


        std::array<DX12Buffer, DX12CommandContext::FRAME_BUFFER_COUNT> frameCBVs;
        for (auto& cbv : frameCBVs) {
            cbv.Initialize(device.GetD3D12Device(), &descriptorManager, {
                .usage = BufferUsage::Upload,
                .sizeInBytes = sizeof(FrameConstants)
                });
        }

        std::array<uint64_t, DX12CommandContext::FRAME_BUFFER_COUNT> frameFences{};
        uint32_t frameIndex = 0;

        const XMFLOAT3 bMin = sceneModel.GetBoundsMin();
        const XMFLOAT3 bMax = sceneModel.GetBoundsMax();
        const XMFLOAT3 center{
            (bMin.x + bMax.x) * 0.5f,
            (bMin.y + bMax.y) * 0.5f,
            (bMin.z + bMax.z) * 0.5f
        };
        const float dx = bMax.x - bMin.x;
        const float dy = bMax.y - bMin.y;
        const float dz = bMax.z - bMin.z;
        const float radius = std::max(0.5f, std::sqrt(dx * dx + dy * dy + dz * dz) * 0.5f);

        std::cout << "[Shiki] Bounds radius: " << radius
            << " | Center: (" << center.x << ", " << center.y << ", " << center.z << ")\n";

        Camera camera;
        camera.SetPerspective(
            XMConvertToRadians(60.0f),
            static_cast<float>(swapChain.GetWidth()) / static_cast<float>(swapChain.GetHeight()),
            std::max(0.01f, radius * 0.001f),
            radius * 10.0f
        );
        camera.LookAt({ center.x, center.y, center.z - radius * 1.5f }, center);

        CameraController cameraController;
        cameraController.moveSpeed = radius * 0.5f;

        const auto startTime = std::chrono::steady_clock::now();
        auto lastFrameTime = startTime;

        bool debugMeshlets = true;
        bool prevMKeyDown = false;

        while (!window.ShouldClose()) {
            window.PollEvents();
            const auto now = std::chrono::steady_clock::now();
            const float deltaTime = std::chrono::duration<float>(now - lastFrameTime).count();
            lastFrameTime = now;

            cameraController.Update(camera, window, deltaTime);

            const bool mKeyDown = window.IsKeyDown(GLFW_KEY_M);
            if (mKeyDown && !prevMKeyDown) {
                debugMeshlets = !debugMeshlets;
            }
            prevMKeyDown = mKeyDown;

            if (window.ConsumeResize()) {
                swapChain.Resize(window.GetWidth(), window.GetHeight());
                createDepthBuffer(swapChain.GetWidth(), swapChain.GetHeight());
                camera.SetAspectRatio(
                    static_cast<float>(swapChain.GetWidth()) / static_cast<float>(swapChain.GetHeight())
                );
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
            D3D12_CPU_DESCRIPTOR_HANDLE dsv = depthBuffer.GetDSV().cpuHandle;
            cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
            cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

            D3D12_VIEWPORT viewport{ 0.0f, 0.0f, static_cast<float>(swapChain.GetWidth()), static_cast<float>(swapChain.GetHeight()), 0.0f, 1.0f };
            D3D12_RECT scissorRect{ 0, 0, static_cast<LONG>(swapChain.GetWidth()), static_cast<LONG>(swapChain.GetHeight()) };
            cmd->RSSetViewports(1, &viewport);
            cmd->RSSetScissorRects(1, &scissorRect);

            const float elapsed = std::chrono::duration<float>(now - startTime).count();
            const XMMATRIX model = XMMatrixRotationY(elapsed) * XMMatrixRotationX(elapsed * 0.6f);

            FrameConstants frameData{};
            XMStoreFloat4x4(&frameData.viewProj, XMMatrixTranspose(camera.GetViewProjectionMatrix()));
            frameCBVs[slot].UpdateData(&frameData, sizeof(FrameConstants));

            cmd->SetGraphicsRootSignature(rootSignature.GetD3D12RootSignature());
            cmd->SetPipelineState(meshPSO.GetD3D12PipelineState());
            cmd->SetGraphicsRootConstantBufferView(DX12RootSignature::FRAME_CBV_SLOT, frameCBVs[slot].GetGPUVirtualAddress());

            for (const DrawItem& item : sceneModel.GetDrawItems()) {
                const DrawConstants drawConstants{
                    sceneModel.GetVertexBufferSRV(),
                    sceneModel.GetMeshletBufferSRV(),
                    sceneModel.GetMeshletVerticesSRV(),
                    sceneModel.GetMeshletTrianglesSRV(),
                    sceneModel.GetInstanceBufferSRV(),
                    item.meshletOffset,
                    item.instanceIndex,
                    debugMeshlets ? 1u : 0u
                };
                cmd->SetGraphicsRoot32BitConstants(DX12RootSignature::ROOT_CONSTANTS_SLOT, 8, &drawConstants, 0);
                cmd->DispatchMesh(item.meshletCount, 1, 1);
            }

            cmd->SetGraphicsRootSignature(rootSignature.GetD3D12RootSignature());
            cmd->SetPipelineState(meshPSO.GetD3D12PipelineState());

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