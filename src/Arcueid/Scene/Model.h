#pragma once

#include "Mesh.h"
#include <DirectXMath.h>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace Arcueid::Scene {

    struct SubMesh {
        uint32_t meshletOffset{ 0 };
        uint32_t meshletCount{ 0 };
        uint32_t materialIndex{ 0 };
    };

    struct InstanceData {
        DirectX::XMFLOAT4X4 world; // Transposed for HLSL/Slang column-major mul()
    };

    struct DrawItem {
        uint32_t meshletOffset{ 0 };
        uint32_t meshletCount{ 0 };
        uint32_t instanceIndex{ 0 };
        uint32_t materialIndex{ 0 };
    };

    class Model {
    public:
        void LoadFromGLTF(
            ID3D12Device10* device,
            RHI::DX12::DX12CommandQueue* queue,
            RHI::DX12::DX12DescriptorManager* descriptorManager,
            const std::filesystem::path& filepath
        );

        void InitializeFromGeometry(
            ID3D12Device10* device,
            RHI::DX12::DX12CommandQueue* queue,
            RHI::DX12::DX12DescriptorManager* descriptorManager,
            std::span<const Vertex> vertices,
            std::span<const uint32_t> indices
        );

        [[nodiscard]] const std::vector<DrawItem>& GetDrawItems() const noexcept { return m_drawItems; }
        [[nodiscard]] uint32_t GetTotalMeshletCount() const noexcept { return m_totalMeshletCount; }

        [[nodiscard]] uint32_t GetVertexBufferSRV() const noexcept { return m_vertexBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMeshletBufferSRV() const noexcept { return m_meshletBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMeshletVerticesSRV() const noexcept { return m_meshletVerticesBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetMeshletTrianglesSRV() const noexcept { return m_meshletTrianglesBuffer.GetSRVIndex(); }
        [[nodiscard]] uint32_t GetInstanceBufferSRV() const noexcept { return m_instanceBuffer.GetSRVIndex(); }

        [[nodiscard]] DirectX::XMFLOAT3 GetBoundsMin() const noexcept { return m_boundsMin; }
        [[nodiscard]] DirectX::XMFLOAT3 GetBoundsMax() const noexcept { return m_boundsMax; }
        [[nodiscard]] uint32_t GetMeshletBoundsSRV() const noexcept { return m_meshletBoundsBuffer.GetSRVIndex(); }

    private:

        RHI::DX12::DX12Buffer m_meshletBoundsBuffer;
        DirectX::XMFLOAT3 m_boundsMin{ 0.0f, 0.0f, 0.0f };
        DirectX::XMFLOAT3 m_boundsMax{ 0.0f, 0.0f, 0.0f };
        struct BuildData {
            std::vector<Vertex> vertices;
            std::vector<Meshlet> meshlets;
            std::vector<uint32_t> meshletVertices;
            std::vector<uint32_t> packedTriangles;
            std::vector<MeshletBounds> meshletBounds;
        };

        static SubMesh AppendPrimitiveMeshlets(
            BuildData& build,
            std::span<const Vertex> primVertices,
            std::span<const uint32_t> primIndices,
            uint32_t materialIndex
        );

        void UploadBuffers(
            ID3D12Device10* device,
            RHI::DX12::DX12CommandQueue* queue,
            RHI::DX12::DX12DescriptorManager* descriptorManager,
            const BuildData& build,
            const std::vector<InstanceData>& instances
        );

        RHI::DX12::DX12Buffer m_vertexBuffer;
        RHI::DX12::DX12Buffer m_meshletBuffer;
        RHI::DX12::DX12Buffer m_meshletVerticesBuffer;
        RHI::DX12::DX12Buffer m_meshletTrianglesBuffer;
        RHI::DX12::DX12Buffer m_instanceBuffer;

        std::vector<DrawItem> m_drawItems;
        uint32_t m_totalMeshletCount{ 0 };
    };

}