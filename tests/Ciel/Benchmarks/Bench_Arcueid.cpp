#include <catch2/catch_all.hpp>
#include "Arcueid/RootAllocator.h"
#include "Arcueid/LinearAllocator.h"
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include "Arcueid/RHI/DX12DescriptorManager.h"
#include "Arcueid/RHI/DX12ShaderCompiler.h"
#include "Arcueid/RHI/DX12Texture.h"
#include "Arcueid/RHI/DX12MipGenerator.h"
#include "Arcueid/Scene/Mesh.h"
#include "Arcueid/RHI/DX12UploadBatch.h"
#include <meshoptimizer.h>
#include <cstdlib>
#include <vector>

using namespace Core::Memory;
using namespace Arcueid::RHI::DX12;
using namespace Arcueid::Scene;

TEST_CASE("Benchmark: LinearAllocator vs malloc/free", "[.][Benchmark][Memory]") {
    constexpr size_t kAllocCount = 10'000;
    constexpr size_t kAllocSize = 64;
    constexpr size_t kAlignment = 32;

    RootAllocator root(kAllocCount * (kAllocSize + kAlignment));
    LinearAllocator linear(root.GetTotalSize(), root.GetStartPointer());

    BENCHMARK("LinearAllocator: 10k x 64B aligned(32) + Reset") {
        linear.Reset();
        uintptr_t acc = 0;
        for (size_t i = 0; i < kAllocCount; ++i) {
            void* p = linear.Allocate(kAllocSize, kAlignment);
            acc ^= reinterpret_cast<uintptr_t>(p);
        }
        return acc;
    };

    std::vector<void*> ptrs(kAllocCount);
    BENCHMARK("std::malloc + std::free: 10k x 64B") {
        uintptr_t acc = 0;
        for (size_t i = 0; i < kAllocCount; ++i) {
            ptrs[i] = std::malloc(kAllocSize);
            acc ^= reinterpret_cast<uintptr_t>(ptrs[i]);
        }
        for (size_t i = 0; i < kAllocCount; ++i) {
            std::free(ptrs[i]);
        }
        return acc;
    };
}

TEST_CASE("Benchmark: DX12DescriptorManager throughput and fragmentation", "[.][Benchmark][RHI]") {
    DX12Device device;
    device.Initialize({.enableDebugLayer = false, .enableGpuValidation = false});

    DX12DescriptorManager manager;
    manager.Initialize(device.GetD3D12Device()); // Full 1,000,000 SRV/CBV/UAV heap

    constexpr uint32_t kBatch = 10'000;
    std::vector<uint32_t> indices(kBatch);

    BENCHMARK("Allocate + ReleaseImmediate 10k descriptors (clean heap)") {
        for (uint32_t i = 0; i < kBatch; ++i) {
            indices[i] = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV).index;
        }
        for (uint32_t i = 0; i < kBatch; ++i) {
            manager.ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, indices[i]);
        }
        return indices.back();
    };

    // Pre-fill 200k descriptors and free slot 0 to benchmark worst-case linear scan from m_firstFreeWord
    constexpr uint32_t kPreFill = 200'000;
    std::vector<uint32_t> occupied;
    occupied.reserve(kPreFill);
    for (uint32_t i = 0; i < kPreFill; ++i) {
        occupied.push_back(manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV).index);
    }

    BENCHMARK("Allocate after freeing slot 0 with 200k occupied (fragmentation)") {
        manager.ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, occupied[0]);
        auto h0 = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); // Hits slot 0
        auto h1 = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); // Scans past 200k bits
        manager.ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, h1.index);
        return h0.index + h1.index;
    };

    for (uint32_t idx : occupied) {
        manager.ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, idx);
    }

    BENCHMARK("ReleaseDeferred + ProcessDeferredReleases 10k descriptors") {
        for (uint32_t i = 0; i < kBatch; ++i) {
            const uint32_t idx = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV).index;
            manager.ReleaseDeferred(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, idx, 42);
        }
        manager.ProcessDeferredReleases(42);
        return manager.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    };

    manager.Shutdown();
    device.Shutdown();
}

TEST_CASE("Benchmark: Meshlet generation (CPU)", "[.][Benchmark][Scene]") {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    // 128x96 sphere ~= 24,576 triangles
    GenerateUVSphere(1.0f, 128, 96, vertices, indices);

    const size_t maxMeshlets = meshopt_buildMeshletsBound(indices.size(), MAX_MESHLET_VERTICES, MAX_MESHLET_TRIANGLES);
    std::vector<meshopt_Meshlet> rawMeshlets(maxMeshlets);
    std::vector<uint32_t> meshletVertices(maxMeshlets * MAX_MESHLET_VERTICES);
    std::vector<uint8_t> meshletTriangles(maxMeshlets * MAX_MESHLET_TRIANGLES * 3);

    BENCHMARK("meshopt_buildMeshlets + bounds (24.5k tris, cone_weight=0.25)") {
        const size_t count =
            meshopt_buildMeshlets(rawMeshlets.data(), meshletVertices.data(), meshletTriangles.data(), indices.data(),
                                  indices.size(), &vertices[0].position[0], vertices.size(), sizeof(Vertex),
                                  MAX_MESHLET_VERTICES, MAX_MESHLET_TRIANGLES, 0.25f);

        float radiusSum = 0.0f;
        for (size_t i = 0; i < count; ++i) {
            const auto& m = rawMeshlets[i];
            const meshopt_Bounds b = meshopt_computeMeshletBounds(
                &meshletVertices[m.vertex_offset], &meshletTriangles[m.triangle_offset], m.triangle_count,
                &vertices[0].position[0], vertices.size(), sizeof(Vertex));
            radiusSum += b.radius;
        }
        return radiusSum;
    };
}

TEST_CASE("Benchmark: Slang shader compilation", "[.][Benchmark][RHI]") {
    DX12ShaderCompiler compiler;
    compiler.Initialize();
    compiler.AddSearchPath(ARCUEID_SHADER_DIR);

    BENCHMARK("Compile MeshletPBR (asMain + msMain + psMain)") {
        auto as = compiler.CompileFromFile("MeshletPBR", "asMain");
        auto ms = compiler.CompileFromFile("MeshletPBR", "msMain");
        auto ps = compiler.CompileFromFile("MeshletPBR", "psMain");
        return as.GetBufferSize() + ms.GetBufferSize() + ps.GetBufferSize();
    };

    compiler.Shutdown();
}

TEST_CASE("Benchmark: GPU texture upload + mipmap generation (1024x1024)", "[.][Benchmark][RHI][GPU]") {
    DX12Device device;
    device.Initialize({.enableDebugLayer = false, .enableGpuValidation = false});

    DX12CommandQueue queue;
    queue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT);

    DX12DescriptorManager descriptors;
    descriptors.Initialize(device.GetD3D12Device(),
                           {.maxResources = 512, .maxSamplers = 16, .maxRTVs = 8, .maxDSVs = 4});

    DX12ShaderCompiler compiler;
    compiler.Initialize();
    compiler.AddSearchPath(ARCUEID_SHADER_DIR);

    DX12MipmapGenerator mipGen;
    mipGen.Initialize(device.GetD3D12Device(), &descriptors, compiler);

    DX12UploadBatch uploadBatch;
    uploadBatch.Initialize(device.GetD3D12Device(), &queue, &descriptors);

    constexpr uint32_t kSize = 1024;
    constexpr uint32_t kTextureCount = 16;
    std::vector<uint8_t> pixels(kSize * kSize * 4, 180);

    const TextureDesc texDesc{.width = kSize,
                              .height = kSize,
                              .mipLevels = 0,
                              .format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                              .flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                              .createSRV = true};

    BENCHMARK_ADVANCED("One-shot: 16x (Create + Upload + GenerateMips 1024x1024)")(
        Catch::Benchmark::Chronometer meter) {
        meter.measure([&] {
            std::vector<DX12Texture> textures(kTextureCount);
            uint32_t totalMips = 0;
            for (auto& tex : textures) {
                tex.Initialize(device.GetD3D12Device(), &descriptors, texDesc);
                tex.UploadToGPU(device.GetD3D12Device(), &queue, pixels.data(), 4);
                mipGen.Generate(device.GetD3D12Device(), &queue, &descriptors, tex);
                totalMips += tex.GetMipLevels();
            }
            return totalMips;
        });
    };

    BENCHMARK_ADVANCED("Batched: 16x (Create + Upload + GenerateMips 1024x1024)")(Catch::Benchmark::Chronometer meter) {
        meter.measure([&] {
            std::vector<DX12Texture> textures(kTextureCount);
            uint32_t totalMips = 0;
            uploadBatch.Begin();
            for (auto& tex : textures) {
                tex.Initialize(device.GetD3D12Device(), &descriptors, texDesc);
                uploadBatch.UploadTexture(tex, pixels.data(), 4);
                uploadBatch.GenerateMips(mipGen, tex);
                totalMips += tex.GetMipLevels();
            }
            uploadBatch.SubmitAndWait();
            return totalMips;
        });
    };

    uploadBatch.Shutdown();
    mipGen.Shutdown();
    compiler.Shutdown();
    descriptors.Shutdown();
    queue.Shutdown();
    device.Shutdown();
}