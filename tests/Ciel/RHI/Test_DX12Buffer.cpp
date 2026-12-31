#include <catch2/catch_all.hpp>
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include "Arcueid/RHI/DX12CommandContext.h"
#include "Arcueid/RHI/DX12DescriptorManager.h"
#include "Arcueid/RHI/DX12Buffer.h"
#include <cstring>
#include <numeric>
#include <vector>

using namespace Arcueid::RHI::DX12;

TEST_CASE("DX12Buffer manages heaps, descriptors, and GPU transfers", "[RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12CommandQueue queue;
    REQUIRE_NOTHROW(queue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT));

    DX12DescriptorManager descriptors;
    REQUIRE_NOTHROW(descriptors.Initialize(device.GetD3D12Device(),
                                           {.maxResources = 64, .maxSamplers = 16, .maxRTVs = 8, .maxDSVs = 4}));

    SECTION("Upload buffer maps CPU memory and UpdateData writes at offset") {
        DX12Buffer uploadBuf;
        REQUIRE_NOTHROW(
            uploadBuf.Initialize(device.GetD3D12Device(), nullptr, {.usage = BufferUsage::Upload, .sizeInBytes = 256}));

        REQUIRE(uploadBuf.GetResource() != nullptr);
        REQUIRE(uploadBuf.GetGPUVirtualAddress() != 0);
        REQUIRE(uploadBuf.GetMappedData() != nullptr);

        const uint32_t payload[4] = {0xDEADBEEF, 0xCAFEBABE, 42, 1337};
        uploadBuf.UpdateData(payload, sizeof(payload), 64);

        const auto* mapped = static_cast<const uint8_t*>(uploadBuf.GetMappedData()) + 64;
        REQUIRE(std::memcmp(mapped, payload, sizeof(payload)) == 0);
    }

    SECTION("Structured and raw buffers allocate and release SRV/UAV descriptors cleanly") {
        {
            DX12Buffer structured;
            REQUIRE_NOTHROW(structured.Initialize(device.GetD3D12Device(), &descriptors,
                                                  {.usage = BufferUsage::Default,
                                                   .sizeInBytes = 1024,
                                                   .stride = 16,
                                                   .createSRV = true,
                                                   .createUAV = true}));

            REQUIRE(structured.GetSRVIndex() != DescriptorHandle::INVALID_INDEX);
            REQUIRE(structured.GetUAVIndex() != DescriptorHandle::INVALID_INDEX);
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 2);

            DX12Buffer rawBuf;
            REQUIRE_NOTHROW(rawBuf.Initialize(device.GetD3D12Device(), &descriptors,
                                              {.usage = BufferUsage::Default,
                                               .sizeInBytes = 256,
                                               .stride = 0,
                                               .createSRV = true,
                                               .createUAV = true}));
            REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 4);
        }

        // All descriptors must be returned after destruction
        REQUIRE(descriptors.GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) == 0);
    }

    SECTION("UploadToGPU transfers exact bytes to Default heap (verified via Readback)") {
        constexpr size_t kCount = 256;
        std::vector<uint32_t> srcData(kCount);
        std::iota(srcData.begin(), srcData.end(), 100u);
        const size_t byteSize = srcData.size() * sizeof(uint32_t);

        DX12Buffer gpuBuf;
        gpuBuf.Initialize(
            device.GetD3D12Device(), &descriptors,
            {.usage = BufferUsage::Default, .sizeInBytes = byteSize, .stride = sizeof(uint32_t), .createSRV = true});
        REQUIRE_NOTHROW(gpuBuf.UploadToGPU(device.GetD3D12Device(), &queue, srcData.data(), byteSize));

        DX12Buffer readbackBuf;
        readbackBuf.Initialize(device.GetD3D12Device(), nullptr,
                               {.usage = BufferUsage::Readback, .sizeInBytes = byteSize});

        DX12CommandContext ctx;
        ctx.Initialize(device.GetD3D12Device(), &queue);
        ctx.Begin(0);
        ctx.GetCommandList()->CopyBufferRegion(readbackBuf.GetResource(), 0, gpuBuf.GetResource(), 0, byteSize);
        const uint64_t fence = ctx.Execute();
        queue.WaitForFenceValue(fence);

        REQUIRE(std::memcmp(readbackBuf.GetMappedData(), srcData.data(), byteSize) == 0);
        ctx.Shutdown();
    }

    descriptors.Shutdown();
    queue.Shutdown();
    device.Shutdown();
}