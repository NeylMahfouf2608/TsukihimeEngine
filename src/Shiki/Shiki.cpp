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

    struct MeshletBounds {
        float3 center;
        float radius;
        float3 coneApex;
        uint packedCone;
    };

    struct InstanceData {
        float4x4 world;
    };

struct MaterialData {
        float4 baseColorFactor;
        float metallicFactor;
        float roughnessFactor;
        float alphaCutoff;
        uint flags; // bit 0: doubleSided, bit 1: alphaMask

        uint albedoTexIndex;
        uint albedoSamplerIndex;
        uint normalTexIndex;
        uint normalSamplerIndex;

        uint metallicRoughnessTexIndex;
        uint metallicRoughnessSamplerIndex;
        uint pad0;
        uint pad1;
    };

    struct DrawConstants {
        uint vertexBufferIndex;
        uint meshletBufferIndex;
        uint meshletVerticesIndex;
        uint meshletTrianglesIndex;
        uint meshletBoundsIndex;
        uint instanceBufferIndex;
        uint materialBufferIndex;
        uint meshletOffset;
        uint meshletCount;
        uint instanceIndex;
        uint materialIndex;
        uint debugMeshlets;
    };
    ConstantBuffer<DrawConstants> gDraw : register(b0);

    struct FrameConstants {
        float4x4 viewProj;
        float4 frustumPlanes[6];
        float4 cameraPos;
    };
    ConstantBuffer<FrameConstants> gFrame : register(b1);

    struct MeshletPayload {
        uint meshletIndices[32];
    };
    groupshared MeshletPayload sPayload;

    bool IsVisible(MeshletBounds b, float4x4 world) {
        // 1. Transform bounding sphere to world space
        float3 centerWS = mul(world, float4(b.center, 1.0)).xyz;
        float sx = length(float3(world[0][0], world[1][0], world[2][0]));
        float sy = length(float3(world[0][1], world[1][1], world[2][1]));
        float sz = length(float3(world[0][2], world[1][2], world[2][2]));
        float radiusWS = b.radius * max(sx, max(sy, sz));

        // 2. Frustum culling (6 planes)
        [unroll]
        for (uint i = 0; i < 6; ++i) {
            if (dot(gFrame.frustumPlanes[i].xyz, centerWS) + gFrame.frustumPlanes[i].w < -radiusWS) {
                return false;
            }
        }

        // 3. Backface cone culling (skipped if cutoff >= 1.0)
        int4 unpacked = int4(
            int(b.packedCone << 24) >> 24,
            int(b.packedCone << 16) >> 24,
            int(b.packedCone << 8)  >> 24,
            int(b.packedCone)       >> 24
        );
        float4 cone = float4(unpacked) / 127.0;
        if (cone.w < 0.99) {
            float3 apexWS = mul(world, float4(b.coneApex, 1.0)).xyz;
            float3 axisWS = normalize(mul((float3x3)world, cone.xyz));
            float3 viewDir = normalize(apexWS - gFrame.cameraPos.xyz);
            if (dot(viewDir, axisWS) >= cone.w) {
                return false;
            }
        }

        return true;
    }

    [shader("amplification")]
    [numthreads(32, 1, 1)]
    void asMain(uint gtid : SV_GroupThreadID, uint gid : SV_GroupID) {
        uint localMeshlet = gid * 32 + gtid;
        bool visible = false;

        if (localMeshlet < gDraw.meshletCount) {
            StructuredBuffer<MeshletBounds> boundsBuf = ResourceDescriptorHeap[gDraw.meshletBoundsIndex];
            StructuredBuffer<InstanceData> instances = ResourceDescriptorHeap[gDraw.instanceBufferIndex];
            visible = IsVisible(boundsBuf[gDraw.meshletOffset + localMeshlet], instances[gDraw.instanceIndex].world);
        }

        // Hardware exclusive prefix scan across the wave (zero barriers, zero atomics)
        if (visible) {
            uint outIndex = WavePrefixCountBits(visible);
            sPayload.meshletIndices[outIndex] = gDraw.meshletOffset + localMeshlet;
        }

        uint visibleCount = WaveActiveCountBits(visible);
        DispatchMesh(visibleCount, 1, 1, sPayload);
    }

struct MSOutput {
        float4 position : SV_Position;
        float3 worldPos : POSITION0;
        float3 worldNormal : NORMAL0;
        float2 uv : TEXCOORD0;
        nointerpolation uint meshletID : COLOR1;
    };

    [shader("mesh")]
    [numthreads(128, 1, 1)]
    [outputtopology("triangle")]
    void msMain(
        uint gtid : SV_GroupThreadID,
        uint gid : SV_GroupID,
        in payload MeshletPayload payload,
        out vertices MSOutput verts[64],
        out indices uint3 tris[124])
    {
        StructuredBuffer<Meshlet> meshlets = ResourceDescriptorHeap[gDraw.meshletBufferIndex];
        StructuredBuffer<Vertex> vertices = ResourceDescriptorHeap[gDraw.vertexBufferIndex];
        StructuredBuffer<uint> meshletVertices = ResourceDescriptorHeap[gDraw.meshletVerticesIndex];
        StructuredBuffer<uint> meshletTriangles = ResourceDescriptorHeap[gDraw.meshletTrianglesIndex];
        StructuredBuffer<InstanceData> instances = ResourceDescriptorHeap[gDraw.instanceBufferIndex];

        uint globalMeshletID = payload.meshletIndices[gid];
        Meshlet m = meshlets[globalMeshletID];
        InstanceData inst = instances[gDraw.instanceIndex];

        SetMeshOutputCounts(m.vertexCount, m.triangleCount);

        if (gtid < m.vertexCount) {
            uint vertexIndex = meshletVertices[m.vertexOffset + gtid];
            Vertex v = vertices[vertexIndex];
            float4 worldPos = mul(inst.world, float4(v.position, 1.0));
            verts[gtid].position = mul(gFrame.viewProj, worldPos);
            verts[gtid].worldPos = worldPos.xyz;
            verts[gtid].worldNormal = normalize(mul((float3x3)inst.world, v.normal));
            verts[gtid].uv = v.uv;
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

    float3 PerturbNormal(float3 N, float3 worldPos, float2 uv, float3 mapNormal) {
        float3 dp1 = ddx(worldPos);
        float3 dp2 = ddy(worldPos);
        float2 duv1 = ddx(uv);
        float2 duv2 = ddy(uv);

        float3 dp2perp = cross(dp2, N);
        float3 dp1perp = cross(N, dp1);
        float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
        float3 B = dp2perp * duv1.y + dp1perp * duv2.y;

        float invmax = rsqrt(max(dot(T, T), dot(B, B)) + 1e-8);
        float3x3 TBN = float3x3(T * invmax, B * invmax, N);
        return normalize(mul(mapNormal, TBN));
    }

static const float PI = 3.14159265359;

    float DistributionGGX(float NdotH, float roughness) {
        float a = roughness * roughness;
        float a2 = a * a;
        float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
        return a2 / (PI * denom * denom + 1e-7);
    }

    float GeometrySchlickGGX(float NdotX, float roughness) {
        float r = roughness + 1.0;
        float k = (r * r) / 8.0;
        return NdotX / (NdotX * (1.0 - k) + k + 1e-7);
    }

    float GeometrySmith(float NdotV, float NdotL, float roughness) {
        return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
    }

    float3 FresnelSchlick(float cosTheta, float3 F0) {
        return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
    }

    float3 ACESFilm(float3 x) {
        float a = 2.51;
        float b = 0.03;
        float c = 2.43;
        float d = 0.59;
        float e = 0.14;
        return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
    }
    [shader("pixel")]
    float4 psMain(MSOutput input, bool isFrontFace : SV_IsFrontFace) : SV_Target {
        StructuredBuffer<MaterialData> materials = ResourceDescriptorHeap[gDraw.materialBufferIndex];
        MaterialData mat = materials[gDraw.materialIndex];

        float4 baseColor = mat.baseColorFactor;
        if (mat.albedoTexIndex != 0xFFFFFFFFu) {
            Texture2D albedoTex = ResourceDescriptorHeap[mat.albedoTexIndex];
            SamplerState samp = SamplerDescriptorHeap[mat.albedoSamplerIndex];
            baseColor *= albedoTex.Sample(samp, input.uv);
        }

        if ((mat.flags & 2u) != 0 && baseColor.a < mat.alphaCutoff) {
            discard;
        }

        float3 N = normalize(input.worldNormal);
        if (!isFrontFace) {
            N = -N;
        }
        if (mat.normalTexIndex != 0xFFFFFFFFu) {
            Texture2D normalTex = ResourceDescriptorHeap[mat.normalTexIndex];
            SamplerState samp = SamplerDescriptorHeap[mat.normalSamplerIndex];
            float3 mapN = normalTex.Sample(samp, input.uv).xyz * 2.0 - 1.0;
            N = PerturbNormal(N, input.worldPos, input.uv, mapN);
        }

        float roughness = mat.roughnessFactor;
        float metallic = mat.metallicFactor;
        if (mat.metallicRoughnessTexIndex != 0xFFFFFFFFu) {
            Texture2D mrTex = ResourceDescriptorHeap[mat.metallicRoughnessTexIndex];
            SamplerState samp = SamplerDescriptorHeap[mat.metallicRoughnessSamplerIndex];
            float4 mr = mrTex.Sample(samp, input.uv);
            roughness *= mr.g;
            metallic *= mr.b;
        }
        roughness = clamp(roughness, 0.04, 1.0);

        if (gDraw.debugMeshlets != 0) {
            float3 Ldbg = normalize(float3(0.4, 0.9, -0.3));
            float ndotl = saturate(dot(N, Ldbg)) * 0.8 + 0.2;
            return float4(MeshletColor(input.meshletID) * ndotl, 1.0);
        }

        float3 V = normalize(gFrame.cameraPos.xyz - input.worldPos);
        float3 L = normalize(float3(0.35, 0.92, -0.2));
        float3 H = normalize(V + L);

        float NdotV = max(dot(N, V), 1e-4);
        float NdotL = max(dot(N, L), 0.0);
        float NdotH = max(dot(N, H), 0.0);
        float HdotV = max(dot(H, V), 0.0);

        float3 F0 = lerp(float3(0.04, 0.04, 0.04), baseColor.rgb, metallic);
        float3 F  = FresnelSchlick(HdotV, F0);
        float  D  = DistributionGGX(NdotH, roughness);
        float  G  = GeometrySmith(NdotV, NdotL, roughness);

        float3 specular = (D * G * F) / (4.0 * NdotV * NdotL + 1e-4);
        float3 kD = (1.0 - F) * (1.0 - metallic);
        float3 diffuse = kD * baseColor.rgb / PI;

        float3 sunRadiance = float3(3.2, 3.0, 2.7);
        float3 Lo = (diffuse + specular) * sunRadiance * NdotL;
        float3 skyColor = float3(0.18, 0.22, 0.30);
        float3 groundColor = float3(0.08, 0.07, 0.06);
        float3 ambient = lerp(groundColor, skyColor, N.y * 0.5 + 0.5) * baseColor.rgb * (1.0 - metallic * 0.5);

        float3 color = ACESFilm(Lo + ambient);
        color = pow(color, 1.0 / 2.2);
        return float4(color, 1.0);
    }
)";

void ExtractFrustumPlanesLH(XMMATRIX viewProj, XMFLOAT4 outPlanes[6]) noexcept {
	XMFLOAT4X4 m{};
	XMStoreFloat4x4(&m, viewProj);

	auto normalizePlane = [](float a, float b, float c, float d) -> XMFLOAT4 {
		const float len = std::sqrt(a * a + b * b + c * c);
		return { a / len, b / len, c / len, d / len };
		};

	outPlanes[0] = normalizePlane(m._14 + m._11, m._24 + m._21, m._34 + m._31, m._44 + m._41); // Left
	outPlanes[1] = normalizePlane(m._14 - m._11, m._24 - m._21, m._34 - m._31, m._44 - m._41); // Right
	outPlanes[2] = normalizePlane(m._14 + m._12, m._24 + m._22, m._34 + m._32, m._44 + m._42); // Bottom
	outPlanes[3] = normalizePlane(m._14 - m._12, m._24 - m._22, m._34 - m._32, m._44 - m._42); // Top
	outPlanes[4] = normalizePlane(m._13, m._23, m._33, m._43);         // Near
	outPlanes[5] = normalizePlane(m._14 - m._13, m._24 - m._23, m._34 - m._33, m._44 - m._43); // Far
}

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
		ShaderBytecode asBytecode = shaderCompiler.CompileFromSource("BindlessMeshlet", kMeshletShader, "asMain");
		ShaderBytecode msBytecode = shaderCompiler.CompileFromSource("BindlessMeshlet", kMeshletShader, "msMain");
		ShaderBytecode psBytecode = shaderCompiler.CompileFromSource("BindlessMeshlet", kMeshletShader, "psMain");

		DX12RootSignature rootSignature;
		rootSignature.InitializeBindless(device.GetD3D12Device());

		DX12PipelineState meshPSO;
		MeshPipelineDesc psoDesc{};
		psoDesc.rootSignature = rootSignature.GetD3D12RootSignature();
		psoDesc.amplificationShader = &asBytecode;
		psoDesc.meshShader = &msBytecode;
		psoDesc.pixelShader = &psBytecode;
		psoDesc.rtvFormat = DX12SwapChain::FORMAT;
		psoDesc.depthEnable = true;
		psoDesc.dsvFormat = DXGI_FORMAT_D32_FLOAT;
		psoDesc.cullMode = D3D12_CULL_MODE_NONE;
		meshPSO.InitializeMesh(device.GetD3D12Device(), psoDesc);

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

		auto lastFrameTime = std::chrono::steady_clock::now();

		bool debugMeshlets = true;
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

			const XMMATRIX cullVP = freezeCulling ? frozenViewProj : camera.GetViewProjectionMatrix();
			const XMFLOAT3 cullPos = freezeCulling ? frozenCamPos : camera.GetPosition();

			FrameConstants frameData{};
			XMStoreFloat4x4(&frameData.viewProj, XMMatrixTranspose(camera.GetViewProjectionMatrix()));
			ExtractFrustumPlanesLH(cullVP, frameData.frustumPlanes);
			frameData.cameraPos = { cullPos.x, cullPos.y, cullPos.z, 1.0f };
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
					sceneModel.GetMeshletBoundsSRV(),
					sceneModel.GetInstanceBufferSRV(),
					sceneModel.GetMaterialBufferSRV(),
					item.meshletOffset,
					item.meshletCount,
					item.instanceIndex,
					item.materialIndex,
					debugMeshlets ? 1u : 0u
				};
				cmd->SetGraphicsRoot32BitConstants(DX12RootSignature::ROOT_CONSTANTS_SLOT, 12, &drawConstants, 0);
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