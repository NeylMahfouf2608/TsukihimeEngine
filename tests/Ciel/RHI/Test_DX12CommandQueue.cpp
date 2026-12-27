#include <catch2/catch_all.hpp>
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include <atomic>
#include <chrono>
#include <latch>
#include <thread>
#include <vector>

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

    SECTION("Multiple threads waiting on the same blocked fence all wake up") {
        DX12CommandQueue blockerQueue;
        REQUIRE_NOTHROW(blockerQueue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_COMPUTE));

        // Hold directQueue on a future signal (value 1) from blockerQueue
        directQueue.Wait(blockerQueue, 1);
        const uint64_t targetFence = directQueue.Signal();

        constexpr int kThreadCount = 8;
        std::latch ready(kThreadCount);
        std::atomic<int> wokenCount{ 0 };

        {
            std::vector<std::jthread> workers;
            workers.reserve(kThreadCount);

            for (int i = 0; i < kThreadCount; ++i) {
                workers.emplace_back([&]() {
                    ready.count_down();
                    directQueue.WaitForFenceValue(targetFence);
                    wokenCount.fetch_add(1, std::memory_order_relaxed);
                    });
            }

            ready.wait();
            std::this_thread::sleep_for(std::chrono::milliseconds(15));

            REQUIRE_FALSE(directQueue.IsFenceComplete(targetFence));
            REQUIRE(wokenCount.load(std::memory_order_relaxed) == 0);

            // Release all waiting threads
            const uint64_t releaseFence = blockerQueue.Signal();
            REQUIRE(releaseFence == 1);
        }

        REQUIRE(wokenCount.load(std::memory_order_relaxed) == kThreadCount);
        REQUIRE(directQueue.IsFenceComplete(targetFence));
        blockerQueue.Shutdown();
    }

    SECTION("Concurrent Signal and Wait stress test preserves monotonicity") {
        constexpr int kThreadCount = 8;
        constexpr int kIterationsPerThread = 100;
        std::latch start(kThreadCount);
        std::atomic<bool> monotonicOk{ true };

        {
            std::vector<std::jthread> workers;
            workers.reserve(kThreadCount);

            for (int i = 0; i < kThreadCount; ++i) {
                workers.emplace_back([&]() {
                    start.arrive_and_wait();
                    uint64_t lastSignal = 0;
                    uint64_t lastObservedCompleted = 0;

                    for (int iter = 0; iter < kIterationsPerThread; ++iter) {
                        const uint64_t fence = directQueue.Signal();
                        if (fence <= lastSignal) {
                            monotonicOk.store(false, std::memory_order_relaxed);
                        }
                        lastSignal = fence;

                        directQueue.WaitForFenceValue(fence);

                        const uint64_t completed = directQueue.GetLastCompletedFence();
                        if (completed < fence || completed < lastObservedCompleted) {
                            monotonicOk.store(false, std::memory_order_relaxed);
                        }
                        lastObservedCompleted = completed;
                    }
                    });
            }
        }

        REQUIRE(monotonicOk.load());
        REQUIRE(directQueue.GetLastCompletedFence() >= static_cast<uint64_t>(kThreadCount * kIterationsPerThread));
        REQUIRE_FALSE(directQueue.IsDeviceRemoved());
    }

    directQueue.Shutdown();
    device.Shutdown();
}