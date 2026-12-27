#include <catch2/catch_all.hpp>
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include "Arcueid/RHI/DX12CommandContext.h"
#include <array>

using namespace Arcueid::RHI::DX12;

TEST_CASE("DX12CommandContext records and submits across ring-buffered frames", "[RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12CommandQueue directQueue;
    REQUIRE_NOTHROW(directQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT));

    DX12CommandContext ctx;
    REQUIRE_NOTHROW(ctx.Initialize(device.GetD3D12Device(), &directQueue, D3D12_COMMAND_LIST_TYPE_DIRECT));

    REQUIRE(ctx.GetCommandList() != nullptr);
    REQUIRE(ctx.GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT);

    SECTION("Multiple frames wrap around allocators cleanly") {
        std::array<uint64_t, DX12CommandContext::FRAME_BUFFER_COUNT> frameFences{};
        constexpr uint32_t kTotalFrames = DX12CommandContext::FRAME_BUFFER_COUNT * 4;

        uint64_t lastFence = 0;
        for (uint32_t frame = 0; frame < kTotalFrames; ++frame) {
            const uint32_t slot = frame % DX12CommandContext::FRAME_BUFFER_COUNT;
            if (frameFences[slot] != 0) {
                directQueue.WaitForFenceValue(frameFences[slot]);
            }

            REQUIRE_NOTHROW(ctx.Begin(frame));
            const uint64_t fence = ctx.Execute();
            REQUIRE(fence > lastFence);

            frameFences[slot] = fence;
            lastFence = fence;
        }

        directQueue.WaitForFenceValue(lastFence);
        REQUIRE(directQueue.IsFenceComplete(lastFence));
    }

    SECTION("Compute command context works on a compute queue") {
        DX12CommandQueue computeQueue;
        REQUIRE_NOTHROW(computeQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_COMPUTE));

        DX12CommandContext computeCtx;
        REQUIRE_NOTHROW(computeCtx.Initialize(device.GetD3D12Device(), &computeQueue, D3D12_COMMAND_LIST_TYPE_COMPUTE));
        REQUIRE(computeCtx.GetType() == D3D12_COMMAND_LIST_TYPE_COMPUTE);

        computeCtx.Begin(0);
        const uint64_t fence = computeCtx.Execute();
        computeQueue.WaitForFenceValue(fence);
        REQUIRE(computeQueue.IsFenceComplete(fence));

        computeCtx.Shutdown();
        computeQueue.Shutdown();
    }

    ctx.Shutdown();
    directQueue.Shutdown();
    device.Shutdown();
}
