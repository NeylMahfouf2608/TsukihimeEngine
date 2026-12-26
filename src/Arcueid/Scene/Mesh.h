#pragma once

#include "Arcueid/RHI/DX12Buffer.h"
#include <cstdint>
#include <span>
#include <vector>

namespace Arcueid::Scene {
    inline constexpr size_t MAX_MESHLET_VERTICES = 64;
    inline constexpr size_t MAX_MESHLET_TRIANGLES = 124;


    struct Vertex {
        float position[3];
        float normal[3];
        float uv[2];
    };

    struct MaterialData {
        float baseColorFactor[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
        float metallicFactor{ 1.0f };
        float roughnessFactor{ 1.0f };
        float alphaCutoff{ 0.5f };
        uint32_t flags{ 0 }; // bit 0: doubleSided, bit 1: alphaMask

        uint32_t albedoTexIndex{ ~0u };
        uint32_t albedoSamplerIndex{ 0 };
        uint32_t normalTexIndex{ ~0u };
        uint32_t normalSamplerIndex{ 0 };

        uint32_t metallicRoughnessTexIndex{ ~0u };
        uint32_t metallicRoughnessSamplerIndex{ 0 };
        uint32_t pad0{ 0 };
        uint32_t pad1{ 0 };
    };
        
    struct Meshlet {
        uint32_t vertexOffset;
        uint32_t triangleOffset;
        uint32_t vertexCount;
        uint32_t triangleCount;
    };

    struct MeshletBounds {
        float center[3];
        float radius;
        float coneApex[3];
        uint32_t packedCone; // [0..7]: axisX, [8..15]: axisY, [16..23]: axisZ, [24..31]: cutoff (int8)
    };
    static_assert(sizeof(MeshletBounds) == 32, "MeshletBounds layout mismatch");
    void GenerateUVSphere(
        float radius,
        uint32_t slices,
        uint32_t stacks,
        std::vector<Vertex>& outVertices,
        std::vector<uint32_t>& outIndices);
}