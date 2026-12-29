#include <catch2/catch_all.hpp>
#include "../../../src/Arcueid/RHI/DX12Device.h"
#include "../../../src/Arcueid/RHI/DX12DescriptorManager.h"

using namespace Arcueid::RHI::DX12;

TEST_CASE("DX12DescriptorManager manages bindless and CPU-only heaps", "[RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12DescriptorManager manager;
    DescriptorHeapConfig config{};
    config.maxResources = 100;
    config.maxSamplers = 16;
    config.maxRTVs = 8;
    config.maxDSVs = 4;

    REQUIRE_NOTHROW(manager.Initialize(device.GetD3D12Device(), config));

    SECTION("Shader-visible vs CPU-only handles") {
        auto srv = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto rtv = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        REQUIRE(srv.IsValid());
        REQUIRE(srv.IsShaderVisible());
        REQUIRE(srv.cpuHandle.ptr != 0);
        REQUIRE(srv.gpuHandle.ptr != 0);

        REQUIRE(rtv.IsValid());
        REQUIRE_FALSE(rtv.IsShaderVisible());
        REQUIRE(rtv.cpuHandle.ptr != 0);
        REQUIRE(rtv.gpuHandle.ptr == 0);
    }

    SECTION("Immediate release recycles the freed slot") {
        auto h0 = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto h1 = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        REQUIRE(h0.index == 0);
        REQUIRE(h1.index == 1);
        REQUIRE(manager.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 2);

        manager.ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, h0.index);
        REQUIRE(manager.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 1);

        auto hRecycled = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        REQUIRE(hRecycled.index == 0);
    }

    SECTION("Deferred release waits for fence completion") {
        auto h = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        manager.ReleaseDeferred(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, h.index, 5);

        manager.ProcessDeferredReleases(4);
        REQUIRE(manager.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 1);

        manager.ProcessDeferredReleases(5);
        REQUIRE(manager.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 0);
    }

    SECTION("Heap saturation returns invalid handle") {
        for (uint32_t i = 0; i < config.maxDSVs; ++i) {
            REQUIRE(manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_DSV).IsValid());
        }

        auto overflow = manager.Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        REQUIRE_FALSE(overflow.IsValid());
    }

    SECTION("GetOrCreateSampler deduplicates identical sampler descriptions") {
        D3D12_SAMPLER_DESC descA{};
        descA.Filter = D3D12_FILTER_ANISOTROPIC;
        descA.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        descA.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        descA.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        descA.MaxAnisotropy = 16;
        descA.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        descA.MaxLOD = D3D12_FLOAT32_MAX;

        D3D12_SAMPLER_DESC descB = descA;
        descB.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        descB.MaxAnisotropy = 1;

        const uint32_t s0 = manager.GetOrCreateSampler(descA);
        const uint32_t s1 = manager.GetOrCreateSampler(descA);
        const uint32_t s2 = manager.GetOrCreateSampler(descB);

        REQUIRE(s0 == s1);
        REQUIRE(s0 != s2);
        REQUIRE(manager.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER) == 2);
    }

    manager.Shutdown();
    device.Shutdown();
}