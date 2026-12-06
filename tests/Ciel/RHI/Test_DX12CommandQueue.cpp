#include <catch2/catch_all.hpp>
#include "../../../src/Arcueid/RHI/DX12Device.h"
#include "../../../src/Arcueid/RHI/DX12CommandQueue.h"

using namespace Arcueid::RHI::DX12;

TEST_CASE("DX12CommandQueue handles fences and synchronization", "[RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12CommandQueue directQueue;
    REQUIRE_NOTHROW(directQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT));

    SECTION("Signal and WaitForFenceValue complete properly") {
        const uint64_t fence1 = directQueue.Signal();
        const uint64_t fence2 = directQueue.Signal();

        REQUIRE(fence2 > fence1);

        directQueue.WaitForFenceValue(fence2);
        REQUIRE(directQueue.IsFenceComplete(fence1));
        REQUIRE(directQueue.IsFenceComplete(fence2));
    }

    SECTION("GPU-GPU cross-queue wait succeeds") {
        DX12CommandQueue computeQueue;
        REQUIRE_NOTHROW(computeQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_COMPUTE));

        const uint64_t computeFence = computeQueue.Signal();
        directQueue.Wait(computeQueue, computeFence);
        directQueue.Flush();

        REQUIRE(computeQueue.IsFenceComplete(computeFence));
        computeQueue.Shutdown();
    }

    directQueue.Shutdown();
    device.Shutdown();
}