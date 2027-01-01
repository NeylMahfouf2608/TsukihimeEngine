#include <Windows.h>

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

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <vector>

#include <DirectXMath.h>
#include <GLFW/glfw3.h>

using namespace DirectX;
using namespace Arcueid::Platform;
using namespace Arcueid::RHI::DX12;
using namespace Arcueid::Scene;

extern "C" {
__declspec(dllexport) extern const UINT D3D12SDKVersion = 614;
__declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\";
}

struct DrawConstants {
    uint32_t vertexBufferIndex;
    uint32_t meshletBufferIndex;
    uint32_t meshletVerticesIndex;
    uint32_t meshletTrianglesIndex;
    uint32_t meshletBoundsIndex;
    uint32_t instanceBufferIndex;
    uint32_t materialBufferIndex;
    uint32_t meshletOffset;
    uint32_t meshletCount;
    uint32_t instanceIndex;
    uint32_t materialIndex;
    uint32_t debugMeshlets;
};

struct alignas(256) FrameConstants {
    XMFLOAT4X4 viewProj;
    XMFLOAT4 frustumPlanes[6];
    XMFLOAT4 cameraPos;
};

void ExtractFrustumPlanesLH(XMMATRIX viewProj, XMFLOAT4 outPlanes[6]) noexcept {
    XMFLOAT4X4 m{};
    XMStoreFloat4x4(&m, viewProj);

    auto normalizePlane = [](float a, float b, float c, float d) -> XMFLOAT4 {
        const float len = std::sqrt(a * a + b * b + c * c);
        return {a / len, b / len, c / len, d / len};
    };

    outPlanes[0] = normalizePlane(m._14 + m._11, m._24 + m._21, m._34 + m._31, m._44 + m._41); // Left
    outPlanes[1] = normalizePlane(m._14 - m._11, m._24 - m._21, m._34 - m._31, m._44 - m._41); // Right
    outPlanes[2] = normalizePlane(m._14 + m._12, m._24 + m._22, m._34 + m._32, m._44 + m._42); // Bottom
    outPlanes[3] = normalizePlane(m._14 - m._12, m._24 - m._22, m._34 - m._32, m._44 - m._42); // Top
    outPlanes[4] = normalizePlane(m._14 - m._13, m._24 - m._23, m._34 - m._33, m._44 - m._43); // Near (z <= w)
    outPlanes[5] = normalizePlane(m._13, m._23, m._33, m._43);                                 // Far  (z >= 0)
}

std::filesystem::path GetExecutableDir() {
    wchar_t path[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(path).parent_path();
}

int main(int argc, char** argv) {
    try {
        ArcWindow window;
        window.Initialize({1280, 720, "Tsukihime Engine - Shiki"});

        DX12Device device;
        device.Initialize();

        DX12CommandQueue directQueue;
        directQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT);

        DX12DescriptorManager descriptorManager;
        descriptorManager.Initialize(device.GetD3D12Device());

        DX12SwapChain swapChain;
        swapChain.Initialize(&device, &directQueue, &descriptorManager, window.GetNativeHandle(), window.GetWidth(),
                             window.GetHeight());

        DX12Texture depthBuffer;
        auto createDepthBuffer = [&](uint32_t width, uint32_t height) {
            TextureDesc depthDesc{};
            depthDesc.width = width;
            depthDesc.height = height;
            depthDesc.format = DXGI_FORMAT_D32_FLOAT;
            depthDesc.flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            depthDesc.initialLayout = D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE;
            depthDesc.createDSV = true;
            depthDesc.clearDepth = 0.0f;
            depthBuffer.Initialize(device.GetD3D12Device(), &descriptorManager, depthDesc);
        };
        createDepthBuffer(swapChain.GetWidth(), swapChain.GetHeight());

        DX12CommandContext commandContext;
        commandContext.Initialize(device.GetD3D12Device(), &directQueue, D3D12_COMMAND_LIST_TYPE_DIRECT);

        const std::filesystem::path exeDir = GetExecutableDir();

        DX12ShaderCompiler shaderCompiler;
        shaderCompiler.Initialize();
        shaderCompiler.AddSearchPath(exeDir / "shaders");
        ShaderBytecode asBytecode = shaderCompiler.CompileFromFile("MeshletPBR", "asMain");
        ShaderBytecode msBytecode = shaderCompiler.CompileFromFile("MeshletPBR", "msMain");
        ShaderBytecode psBytecode = shaderCompiler.CompileFromFile("MeshletPBR", "psMain");

        DX12RootSignature rootSignature;
        rootSignature.InitializeBindless(device.GetD3D12Device());

        DX12PipelineState meshPSO;
        MeshPipelineDesc psoDesc{};
        psoDesc.rootSignature = rootSignature.GetD3D12RootSignature();
        psoDesc.amplificationShader = &asBytecode;
        psoDesc.meshShader = &msBytecode;
        psoDesc.pixelShader = &psBytecode;
        psoDesc.depthEnable = true;
        psoDesc.dsvFormat = DXGI_FORMAT_D32_FLOAT;
        psoDesc.cullMode = D3D12_CULL_MODE_NONE;
        psoDesc.rtvFormat = DX12SwapChain::RTV_FORMAT;
        psoDesc.depthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        meshPSO.InitializeMesh(device.GetD3D12Device(), psoDesc);

        DX12MipmapGenerator mipGen;
        mipGen.Initialize(device.GetD3D12Device(), &descriptorManager, shaderCompiler);

        Model sceneModel;
        std::filesystem::path modelPath;
        if (argc > 1 && std::filesystem::exists(argv[1])) {
            modelPath = argv[1];
        } else if (const auto defaultModel = exeDir / "assets" / "DamagedHelmet.glb";
                   std::filesystem::exists(defaultModel)) {
            modelPath = defaultModel;
        }

        if (!modelPath.empty()) {
            sceneModel.LoadFromGLTF(device.GetD3D12Device(), &directQueue, &descriptorManager, modelPath, mipGen);
            std::cout << "[Shiki] Loaded glTF: " << modelPath.string() << " (" << sceneModel.GetDrawItems().size()
                      << " submeshes, " << sceneModel.GetTotalMeshletCount() << " meshlets)\n";
        } else {
            std::vector<Vertex> sphereVertices;
            std::vector<uint32_t> sphereIndices;
            GenerateUVSphere(1.0f, 48, 32, sphereVertices, sphereIndices);
            sceneModel.InitializeFromGeometry(device.GetD3D12Device(), &directQueue, &descriptorManager, sphereVertices,
                                              sphereIndices);
        }

        std::array<DX12Buffer, DX12CommandContext::FRAME_BUFFER_COUNT> frameCBVs;
        for (auto& cbv : frameCBVs) {
            cbv.Initialize(device.GetD3D12Device(), &descriptorManager,
                           {.usage = BufferUsage::Upload, .sizeInBytes = sizeof(FrameConstants)});
        }

        std::array<uint64_t, DX12CommandContext::FRAME_BUFFER_COUNT> frameFences{};
        uint32_t frameIndex = 0;

        const XMFLOAT3 bMin = sceneModel.GetBoundsMin();
        const XMFLOAT3 bMax = sceneModel.GetBoundsMax();
        const XMFLOAT3 center{(bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f, (bMin.z + bMax.z) * 0.5f};
        const float dx = bMax.x - bMin.x;
        const float dy = bMax.y - bMin.y;
        const float dz = bMax.z - bMin.z;
        const float radius = std::max(0.5f, std::sqrt(dx * dx + dy * dy + dz * dz) * 0.5f);

        std::cout << "[Shiki] Bounds radius: " << radius << " | Center: (" << center.x << ", " << center.y << ", "
                  << center.z << ")\n";

        Camera camera;
        camera.SetPerspective(XMConvertToRadians(60.0f),
                              static_cast<float>(swapChain.GetWidth()) / static_cast<float>(swapChain.GetHeight()),
                              std::max(0.01f, radius * 0.001f), radius * 10.0f);
        camera.LookAt({center.x, center.y, center.z - radius * 1.5f}, center);

        CameraController cameraController;
        cameraController.moveSpeed = radius * 0.5f;

        auto lastFrameTime = std::chrono::steady_clock::now();

        bool debugMeshlets = false;
        bool prevMKeyDown = false;

        bool freezeCulling = false;
        bool prevFKeyDown = false;
        XMMATRIX frozenViewProj = camera.GetViewProjectionMatrix();
        XMFLOAT3 frozenCamPos = camera.GetPosition();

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

            const bool fKeyDown = window.IsKeyDown(GLFW_KEY_F);
            if (fKeyDown && !prevFKeyDown) {
                freezeCulling = !freezeCulling;
                if (freezeCulling) {
                    frozenViewProj = camera.GetViewProjectionMatrix();
                    frozenCamPos = camera.GetPosition();
                }
                std::cout << "[Shiki] Culling " << (freezeCulling ? "FROZEN" : "LIVE") << "\n";
            }
            prevFKeyDown = fKeyDown;

            if (window.ConsumeResize()) {
                swapChain.Resize(window.GetWidth(), window.GetHeight());
                createDepthBuffer(swapChain.GetWidth(), swapChain.GetHeight());
                camera.SetAspectRatio(static_cast<float>(swapChain.GetWidth()) /
                                      static_cast<float>(swapChain.GetHeight()));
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
            toRenderTarget.Subresources = {0, 1, 0, 1, 0, 1};

            D3D12_BARRIER_GROUP barrierGroup{};
            barrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
            barrierGroup.NumBarriers = 1;
            barrierGroup.pTextureBarriers = &toRenderTarget;
            cmd->Barrier(1, &barrierGroup);

            const float clearColor[4] = {0.007f, 0.009f, 0.017f, 1.0f};
            D3D12_CPU_DESCRIPTOR_HANDLE dsv = depthBuffer.GetDSV().cpuHandle;
            cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
            cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);
            cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

            D3D12_VIEWPORT viewport{
                0.0f, 0.0f, static_cast<float>(swapChain.GetWidth()), static_cast<float>(swapChain.GetHeight()),
                0.0f, 1.0f};
            D3D12_RECT scissorRect{0, 0, static_cast<LONG>(swapChain.GetWidth()),
                                   static_cast<LONG>(swapChain.GetHeight())};
            cmd->RSSetViewports(1, &viewport);
            cmd->RSSetScissorRects(1, &scissorRect);

            const XMMATRIX cullVP = freezeCulling ? frozenViewProj : camera.GetViewProjectionMatrix();
            const XMFLOAT3 cullPos = freezeCulling ? frozenCamPos : camera.GetPosition();

            FrameConstants frameData{};
            XMStoreFloat4x4(&frameData.viewProj, XMMatrixTranspose(camera.GetViewProjectionMatrix()));
            ExtractFrustumPlanesLH(cullVP, frameData.frustumPlanes);
            frameData.cameraPos = {cullPos.x, cullPos.y, cullPos.z, 1.0f};
            frameCBVs[slot].UpdateData(&frameData, sizeof(FrameConstants));

            cmd->SetGraphicsRootSignature(rootSignature.GetD3D12RootSignature());
            cmd->SetPipelineState(meshPSO.GetD3D12PipelineState());
            cmd->SetGraphicsRootConstantBufferView(DX12RootSignature::FRAME_CBV_SLOT,
                                                   frameCBVs[slot].GetGPUVirtualAddress());

            for (const DrawItem& item : sceneModel.GetDrawItems()) {
                const DrawConstants drawConstants{sceneModel.GetVertexBufferSRV(),
                                                  sceneModel.GetMeshletBufferSRV(),
                                                  sceneModel.GetMeshletVerticesSRV(),
                                                  sceneModel.GetMeshletTrianglesSRV(),
                                                  sceneModel.GetMeshletBoundsSRV(),
                                                  sceneModel.GetInstanceBufferSRV(),
                                                  sceneModel.GetMaterialBufferSRV(),
                                                  item.meshletOffset,
                                                  item.meshletCount,
                                                  item.instanceIndex,
                                                  item.materialIndex,
                                                  debugMeshlets ? 1u : 0u};
                cmd->SetGraphicsRoot32BitConstants(DX12RootSignature::ROOT_CONSTANTS_SLOT,
                                                   sizeof(DrawConstants) / sizeof(uint32_t), &drawConstants, 0);
                const uint32_t asGroupCount = (item.meshletCount + 31) / 32;
                cmd->DispatchMesh(asGroupCount, 1, 1);
            }
            // Transition RenderTarget -> Present
            D3D12_TEXTURE_BARRIER toPresent{};
            toPresent.SyncBefore = D3D12_BARRIER_SYNC_RENDER_TARGET;
            toPresent.SyncAfter = D3D12_BARRIER_SYNC_NONE;
            toPresent.AccessBefore = D3D12_BARRIER_ACCESS_RENDER_TARGET;
            toPresent.AccessAfter = D3D12_BARRIER_ACCESS_NO_ACCESS;
            toPresent.LayoutBefore = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
            toPresent.LayoutAfter = D3D12_BARRIER_LAYOUT_PRESENT;
            toPresent.pResource = backBuffer;
            toPresent.Subresources = {0, 1, 0, 1, 0, 1};

            barrierGroup.pTextureBarriers = &toPresent;
            cmd->Barrier(1, &barrierGroup);

            frameFences[slot] = commandContext.Execute();
            swapChain.Present(true);
            ++frameIndex;
        }

        directQueue.Flush();
    } catch (const std::exception& e) {
        std::cerr << "[Fatal] " << e.what() << std::endl;
        return 1;
    }

    return 0;
}