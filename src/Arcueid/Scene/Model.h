#pragma once

#include "Mesh.h"
#include "Arcueid/RHI/DX12Texture.h"
#include "Arcueid/RHI/DX12MipGenerator.h"
#include <DirectXMath.h>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

struct meshopt_Meshlet;

namespace Arcueid::RHI::DX12 {
    class DX12UploadBatch;
}

namespace Arcueid::Scene {

    struct SubMesh {
        uint32_t meshletOffset{0};
        uint32_t meshletCount{0};
        uint32_t materialIndex{0};
    };

    struct InstanceData {
        DirectX::XMFLOAT4X4 world; // Transposed for HLSL/Slang column-major mul()
    };

    struct DrawItem {
        uint32_t meshletOffset{0};
        uint32_t meshletCount{0};
        uint32_t instanceIndex{0};
        uint32_t materialIndex{0};
    };

    class Model {
    public:
        Model() = default;
        ~Model();

        Model(const Model&) = delete;
        Model& operator=(const Model&) = delete;

        void Shutdown() noexcept;

        void LoadFromGLTF(ID3D12Device10* device, RHI::DX12::DX12CommandQueue* queue,
                          RHI::DX12::DX12DescriptorManager* descriptorManager, const std::filesystem::path& filepath,
                          const RHI::DX12::DX12MipmapGenerator& mipGen);

        void InitializeFromGeometry(ID3D12Device10* device, RHI::DX12::DX12CommandQueue* queue,
                                    RHI::DX12::DX12DescriptorManager* descriptorManager,
                                    std::span<const Vertex> vertices, std::span<const uint32_t> indices);

        [[nodiscard]] const std::vector<DrawItem>& GetDrawItems() const noexcept { return m_drawItems; }
        [[nodiscard]] uint32_t GetTotalMeshletCount() const noexcept { return m_totalMeshletCount; }

        [[nodiscard]] uint32_t GetVertexBufferSRV() const noexcept { return m_vertexBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMeshletBufferSRV() const noexcept { return m_meshletBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMeshletVerticesSRV() const noexcept { return m_meshletVerticesBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMeshletTrianglesSRV() const noexcept {
            return m_meshletTrianglesBuffer.GetSRVIndex();
        }
        [[nodiscard]] uint32_t GetMeshletBoundsSRV() const noexcept { return m_meshletBoundsBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetInstanceBufferSRV() const noexcept { return m_instanceBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMaterialBufferSRV() const noexcept { return m_materialBuffer.GetSRVIndex(); }

        [[nodiscard]] DirectX::XMFLOAT3 GetBoundsMin() const noexcept { return m_boundsMin; }
        [[nodiscard]] DirectX::XMFLOAT3 GetBoundsMax() const noexcept { return m_boundsMax; }

    private:
        struct BuildData {
            std::vector<Vertex> vertices;
            std::vector<Meshlet> meshlets;
            std::vector<uint32_t> meshletVertices;
            std::vector<uint32_t> packedTriangles;
            std::vector<MeshletBounds> meshletBounds;
            std::vector<MaterialData> materials;

            // Reusable scratch buffers across primitives
            std::vector<meshopt_Meshlet> scratchMeshlets;
            std::vector<uint32_t> scratchMeshletVertices;
            std::vector<uint8_t> scratchMeshletTriangles;
        };

        static SubMesh AppendPrimitiveMeshlets(BuildData& build, std::span<const Vertex> primVertices,
                                               std::span<const uint32_t> primIndices, uint32_t materialIndex);

        void UploadBuffers(ID3D12Device10* device, RHI::DX12::DX12DescriptorManager* descriptorManager,
                           RHI::DX12::DX12UploadBatch& uploadBatch, const BuildData& build,
                           const std::vector<InstanceData>& instances);

        RHI::DX12::DX12Buffer m_vertexBuffer;
        RHI::DX12::DX12Buffer m_meshletBuffer;
        RHI::DX12::DX12Buffer m_meshletVerticesBuffer;
        RHI::DX12::DX12Buffer m_meshletTrianglesBuffer;
        RHI::DX12::DX12Buffer m_meshletBoundsBuffer;
        RHI::DX12::DX12Buffer m_instanceBuffer;
        RHI::DX12::DX12Buffer m_materialBuffer;

        std::vector<RHI::DX12::DX12Texture> m_textures;
        std::vector<DrawItem> m_drawItems;
        uint32_t m_totalMeshletCount{0};

        DirectX::XMFLOAT3 m_boundsMin{0.0f, 0.0f, 0.0f};
        DirectX::XMFLOAT3 m_boundsMax{0.0f, 0.0f, 0.0f};
    };

} // namespace Arcueid::Scene