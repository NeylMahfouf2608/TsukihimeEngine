#include <catch2/catch_all.hpp>
#include "../../../src/Arcueid/RHI/DX12Device.h"

using namespace Arcueid::RHI::DX12;

TEST_CASE("DX12Device initializes and shuts down cleanly", "[RHI][DX12]") {
    DX12Device device;

    REQUIRE(device.GetD3D12Device() == nullptr);
    REQUIRE(device.GetFactory() == nullptr);
    REQUIRE(device.GetAdapter() == nullptr);

    SECTION("Standard initialization with DX12 Ultimate features") {
        REQUIRE_NOTHROW(device.Initialize());

        REQUIRE(device.GetD3D12Device() != nullptr);
        REQUIRE(device.GetFactory() != nullptr);
        REQUIRE(device.GetAdapter() != nullptr);
        REQUIRE_FALSE(device.GetAdapterName().empty());

        device.Shutdown();

        REQUIRE(device.GetD3D12Device() == nullptr);
        REQUIRE(device.GetFactory() == nullptr);
        REQUIRE(device.GetAdapter() == nullptr);
        REQUIRE(device.GetAdapterName().empty());
    }

    SECTION("Shutdown is idempotent") {
        REQUIRE_NOTHROW(device.Initialize());
        REQUIRE_NOTHROW(device.Shutdown());
        REQUIRE_NOTHROW(device.Shutdown());
    }
}