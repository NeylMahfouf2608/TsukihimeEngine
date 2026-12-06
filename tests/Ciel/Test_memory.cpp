#include <catch2/catch_all.hpp>
#include "Arcueid/RootAllocator.h"
#include "Arcueid/LinearAllocator.h"

using namespace Core::Memory;

TEST_CASE("LinearAllocator distribue correctement la memoire pre-allouee", "[Memory]")
{
    RootAllocator root(1024);

    LinearAllocator allocator(root.GetTotalSize(), root.GetStartPointer());

    SECTION("Allocation simple") {
        void* ptr = allocator.Allocate(16);
        REQUIRE(ptr != nullptr);
        REQUIRE(allocator.GetUsedMemory() >= 16);
    }

    SECTION("Test de l'alignement AVX2 (32 octets)") {
        allocator.Allocate(5, 1);

        void* ptrAligned = allocator.Allocate(32, 32);
        REQUIRE(ptrAligned != nullptr);

        uintptr_t address = reinterpret_cast<uintptr_t>(ptrAligned);
        REQUIRE((address % 32) == 0);
    }

    SECTION("Comportement OOM (Out Of Memory)") {
        void* ptr = allocator.Allocate(2048);
        REQUIRE(ptr == nullptr);
    }

    SECTION("Le Reset rembobine la memoire a cout zero") {
        allocator.Allocate(512);
        REQUIRE(allocator.GetUsedMemory() >= 512);

        allocator.Reset();
        REQUIRE(allocator.GetUsedMemory() == 0);

        void* ptr = allocator.Allocate(1024);
        REQUIRE(ptr != nullptr);
    }
}