#include "Mesh.h"
#include <meshoptimizer.h>
#include <cmath>
#include <numbers>

namespace Arcueid::Scene {

    using namespace RHI::DX12;

    void Mesh::Initialize(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        DX12DescriptorManager* descriptorManager,
        std::span<const Vertex> vertices,
        std::span<const uint32_t> indices) {

        const size_t maxMeshlets = meshopt_buildMeshletsBound(
            indices.size(), MAX_MESHLET_VERTICES, MAX_MESHLET_TRIANGLES
        );

        std::vector<meshopt_Meshlet> rawMeshlets(maxMeshlets);
        std::vector<uint32_t> meshletVertices(maxMeshlets * MAX_MESHLET_VERTICES);
        std::vector<uint8_t> rawMeshletTriangles(maxMeshlets * MAX_MESHLET_TRIANGLES * 3);

        const size_t meshletCount = meshopt_buildMeshlets(
            rawMeshlets.data(),
            meshletVertices.data(),
            rawMeshletTriangles.data(),
            indices.data(),
            indices.size(),
            &vertices[0].position[0],
            vertices.size(),
            sizeof(Vertex),
            MAX_MESHLET_VERTICES,
            MAX_MESHLET_TRIANGLES,
            0.0f
        );

        const meshopt_Meshlet& last = rawMeshlets[meshletCount - 1];
        meshletVertices.resize(last.vertex_offset + last.vertex_count);
        rawMeshletTriangles.resize(last.triangle_offset + last.triangle_count * 3);
        rawMeshlets.resize(meshletCount);

        // Pack 3 local uint8 indices per triangle into a single uint32 for clean shader reads
        std::vector<Meshlet> meshlets;
        meshlets.reserve(meshletCount);
        std::vector<uint32_t> packedTriangles;
        packedTriangles.reserve(rawMeshletTriangles.size() / 3);

        for (const auto& m : rawMeshlets) {
            Meshlet out{};
            out.vertexOffset = m.vertex_offset;
            out.triangleOffset = static_cast<uint32_t>(packedTriangles.size());
            out.vertexCount = m.vertex_count;
            out.triangleCount = m.triangle_count;
            meshlets.push_back(out);

            for (uint32_t t = 0; t < m.triangle_count; ++t) {
                const uint32_t i0 = rawMeshletTriangles[m.triangle_offset + t * 3 + 0];
                const uint32_t i1 = rawMeshletTriangles[m.triangle_offset + t * 3 + 1];
                const uint32_t i2 = rawMeshletTriangles[m.triangle_offset + t * 3 + 2];
                packedTriangles.push_back(i0 | (i1 << 8) | (i2 << 16));
            }
        }

        m_meshletCount = static_cast<uint32_t>(meshlets.size());

        auto uploadBuffer = [&](DX12Buffer& dst, const void* data, size_t sizeInBytes, uint32_t stride) {
            dst.Initialize(device, descriptorManager, {
                .usage = BufferUsage::Default,
                .sizeInBytes = sizeInBytes,
                .stride = stride,
                .createSRV = true
                });
            dst.UploadToGPU(device, queue, data, sizeInBytes);
            };

        uploadBuffer(m_vertexBuffer, vertices.data(), vertices.size_bytes(), sizeof(Vertex));
        uploadBuffer(m_meshletBuffer, meshlets.data(), meshlets.size() * sizeof(Meshlet), sizeof(Meshlet));
        uploadBuffer(m_meshletVerticesBuffer, meshletVertices.data(), meshletVertices.size() * sizeof(uint32_t), sizeof(uint32_t));
        uploadBuffer(m_meshletTrianglesBuffer, packedTriangles.data(), packedTriangles.size() * sizeof(uint32_t), sizeof(uint32_t));
    }

    void Mesh::GenerateUVSphere(
        float radius,
        uint32_t slices,
        uint32_t stacks,
        std::vector<Vertex>& outVertices,
        std::vector<uint32_t>& outIndices) {
        outVertices.clear();
        outIndices.clear();

        constexpr float pi = std::numbers::pi_v<float>;

        for (uint32_t stack = 0; stack <= stacks; ++stack) {
            const float v = static_cast<float>(stack) / static_cast<float>(stacks);
            const float phi = v * pi;

            for (uint32_t slice = 0; slice <= slices; ++slice) {
                const float u = static_cast<float>(slice) / static_cast<float>(slices);
                const float theta = u * 2.0f * pi;

                const float nx = std::sin(phi) * std::cos(theta);
                const float ny = std::cos(phi);
                const float nz = std::sin(phi) * std::sin(theta);

                outVertices.push_back({
                    { nx * radius, ny * radius, nz * radius },
                    { nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, nz * 0.5f + 0.5f },
                    {u,v}
                    });
            }
        }

        const uint32_t ring = slices + 1;
        for (uint32_t stack = 0; stack < stacks; ++stack) {
            for (uint32_t slice = 0; slice < slices; ++slice) {
                const uint32_t a = stack * ring + slice;
                const uint32_t b = a + ring;
                const uint32_t c = b + 1;
                const uint32_t d = a + 1;

                outIndices.push_back(a);
                outIndices.push_back(d);
                outIndices.push_back(b);

                outIndices.push_back(d);
                outIndices.push_back(c);
                outIndices.push_back(b);
            }
        }
    }

}