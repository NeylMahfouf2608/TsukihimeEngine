#include <catch2/catch_all.hpp>
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include "Arcueid/RHI/DX12CommandContext.h"
#include "Arcueid/RHI/DX12DescriptorManager.h"
#include "Arcueid/RHI/DX12ShaderCompiler.h"
#include "Arcueid/RHI/DX12Texture.h"
#include "Arcueid/RHI/DX12MipGenerator.h"
#include "Arcueid/RHI/DX12Buffer.h"
#include <cmath>
#include <cstdint>
#include <vector>

using namespace Arcueid::RHI::DX12;

namespace {
    void ReadbackTextureMipPixel0(ID3D12Device10* device, DX12CommandQueue* queue, DX12Texture& texture,
                                  uint32_t mipIndex, uint8_t outRGBA[4]) {

        const D3D12_RESOURCE_DESC texDesc = texture.GetResource()->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT numRows = 0;
        UINT64 rowSize = 0;
        UINT64 totalBytes = 0;
        device->GetCopyableFootprints(&texDesc, mipIndex, 1, 0, &footprint, &numRows, &rowSize, &totalBytes);

        if (footprint.Footprint.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS) {
            footprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        }

        DX12Buffer readback;
        readback.Initialize(device, nullptr, {.usage = BufferUsage::Readback, .sizeInBytes = totalBytes});

        DX12CommandContext ctx;
        ctx.Initialize(device, queue);
        ctx.Begin(0);
        auto* cmd = ctx.GetCommandList();

        D3D12_TEXTURE_BARRIER toCopySrc{};
        toCopySrc.SyncBefore = D3D12_BARRIER_SYNC_ALL_SHADING;
        toCopySrc.SyncAfter = D3D12_BARRIER_SYNC_COPY;
        toCopySrc.AccessBefore = D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        toCopySrc.AccessAfter = D3D12_BARRIER_ACCESS_COPY_SOURCE;
        toCopySrc.LayoutBefore = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
        toCopySrc.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_SOURCE;
        toCopySrc.pResource = texture.GetResource();
        toCopySrc.Subresources = {mipIndex, 1, 0, 1, 0, 1};

        D3D12_BARRIER_GROUP group{};
        group.Type = D3D12_BARRIER_TYPE_TEXTURE;
        group.NumBarriers = 1;
        group.pTextureBarriers = &toCopySrc;
        cmd->Barrier(1, &group);

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = readback.GetResource();
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint = footprint;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = texture.GetResource();
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = mipIndex;

        cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

        const uint64_t fence = ctx.Execute();
        queue->WaitForFenceValue(fence);

        const auto* bytes = static_cast<const uint8_t*>(readback.GetMappedData()) + footprint.Offset;
        for (int c = 0; c < 4; ++c) {
            outRGBA[c] = bytes[c];
        }
        ctx.Shutdown();
    }
} // namespace

TEST_CASE("DX12Texture::CalculateMipLevels computes exact mip counts", "[RHI][DX12]") {
    REQUIRE(DX12Texture::CalculateMipLevels(1, 1) == 1);
    REQUIRE(DX12Texture::CalculateMipLevels(2, 2) == 2);
    REQUIRE(DX12Texture::CalculateMipLevels(16, 16) == 5);
    REQUIRE(DX12Texture::CalculateMipLevels(1024, 512) == 11);
    REQUIRE(DX12Texture::CalculateMipLevels(300, 100) == 9);
}

TEST_CASE("DX12Texture lifecycle, move semantics, and GPU mipmap generation", "[RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12CommandQueue queue;
    REQUIRE_NOTHROW(queue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT));

    DX12DescriptorManager descriptors;
    REQUIRE_NOTHROW(descriptors.Initialize(device.GetD3D12Device(),
                                           {.maxResources = 128, .maxSamplers = 16, .maxRTVs = 8, .maxDSVs = 8}));

    SECTION("Depth texture creates and releases DSV cleanly") {
        {
            DX12Texture depth;
            REQUIRE_NOTHROW(depth.Initialize(device.GetD3D12Device(), &descriptors,
                                             {.width = 128,
                                              .height = 128,
                                              .format = DXGI_FORMAT_D32_FLOAT,
                                              .flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                              .initialLayout = D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE,
                                              .createDSV = true}));
            REQUIRE(depth.GetDSV().IsValid());
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_DSV) == 1);
        }
        REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_DSV) == 0);
    }

    SECTION("Move constructor and move assignment transfer ownership without leaking descriptors") {
        {
            DX12Texture texA;
            texA.Initialize(device.GetD3D12Device(), &descriptors, {.width = 32, .height = 32, .createSRV = true});
            const uint32_t originalSRV = texA.GetSRVIndex();
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 1);

            DX12Texture texB(std::move(texA));
            REQUIRE(texA.GetResource() == nullptr);
            REQUIRE(texB.GetSRVIndex() == originalSRV);
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 1);

            DX12Texture texC;
            texC.Initialize(device.GetD3D12Device(), &descriptors, {.width = 16, .height = 16, .createSRV = true});
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 2);

            texC = std::move(texB);
            REQUIRE(texC.GetSRVIndex() == originalSRV);
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 1);
        }
        REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 0);
    }

    SECTION("DX12MipmapGenerator downsamples linear and sRGB textures accurately without leaking UAVs") {
        DX12ShaderCompiler compiler;
        compiler.Initialize();
        compiler.AddSearchPath(ARCUEID_SHADER_DIR);

        DX12MipmapGenerator mipGen;
        REQUIRE_NOTHROW(mipGen.Initialize(device.GetD3D12Device(), &descriptors, compiler));

        constexpr uint32_t kSize = 16; // 5 mips: 16 -> 8 -> 4 -> 2 -> 1
        std::vector<uint8_t> pixels(kSize * kSize * 4);
        for (size_t i = 0; i < kSize * kSize; ++i) {
            pixels[i * 4 + 0] = 200;
            pixels[i * 4 + 1] = 100;
            pixels[i * 4 + 2] = 50;
            pixels[i * 4 + 3] = 255;
        }

        for (DXGI_FORMAT fmt : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB}) {
            DX12Texture tex;
            tex.Initialize(device.GetD3D12Device(), &descriptors,
                           {.width = kSize,
                            .height = kSize,
                            .mipLevels = 0,
                            .format = fmt,
                            .flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                            .createSRV = true});
            REQUIRE(tex.GetMipLevels() == 5);

            const uint32_t srvCountBefore = descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            tex.UploadToGPU(device.GetD3D12Device(), &queue, pixels.data(), 4);
            mipGen.Generate(device.GetD3D12Device(), &queue, &descriptors, tex);

            // Temporary UAVs created during mip generation must all be released
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == srvCountBefore);

            uint8_t mip4[4] = {};
            ReadbackTextureMipPixel0(device.GetD3D12Device(), &queue, tex, 4, mip4);

            REQUIRE(std::abs(int(mip4[0]) - 200) <= 1);
            REQUIRE(std::abs(int(mip4[1]) - 100) <= 1);
            REQUIRE(std::abs(int(mip4[2]) - 50) <= 1);
            REQUIRE(mip4[3] == 255);
        }

        mipGen.Shutdown();
        compiler.Shutdown();
    }

    descriptors.Shutdown();
    queue.Shutdown();
    device.Shutdown();
}