#include "Model.h"
#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <meshoptimizer.h>
#include <cstring>
#include <stdexcept>
namespace Arcueid::Scene {

    using namespace DirectX;
    using namespace RHI::DX12;

    namespace {
        // Converts a column-major Right-Handed glTF matrix to a row-major Left-Handed DirectXMath matrix
        XMMATRIX ConvertGLTFMatrixToLH(const fastgltf::math::fmat4x4& gltfMat) noexcept {
            XMFLOAT4X4 m{};
            std::memcpy(&m, gltfMat.data(), sizeof(XMFLOAT4X4));

            // Conjugation by S = diag(1, 1, -1): S * M * S
            m._13 = -m._13;
            m._23 = -m._23;
            m._31 = -m._31;
            m._32 = -m._32;
            m._34 = -m._34;
            m._43 = -m._43;

            return XMLoadFloat4x4(&m);
        }
    }

    SubMesh Model::AppendPrimitiveMeshlets(
        BuildData& build,
        std::span<const Vertex> primVertices,
        std::span<const uint32_t> primIndices,
        uint32_t materialIndex) {

        const uint32_t baseVertex = static_cast<uint32_t>(build.vertices.size());
        const uint32_t meshletOffset = static_cast<uint32_t>(build.meshlets.size());

        build.vertices.insert(build.vertices.end(), primVertices.begin(), primVertices.end());

        const size_t maxMeshlets = meshopt_buildMeshletsBound(
            primIndices.size(), Mesh::MAX_MESHLET_VERTICES, Mesh::MAX_MESHLET_TRIANGLES
        );

        std::vector<meshopt_Meshlet> rawMeshlets(maxMeshlets);
        std::vector<uint32_t> localMeshletVertices(maxMeshlets * Mesh::MAX_MESHLET_VERTICES);
        std::vector<uint8_t> rawMeshletTriangles(maxMeshlets * Mesh::MAX_MESHLET_TRIANGLES * 3);

        const size_t meshletCount = meshopt_buildMeshlets(
            rawMeshlets.data(),
            localMeshletVertices.data(),
            rawMeshletTriangles.data(),
            primIndices.data(),
            primIndices.size(),
            &primVertices[0].position[0],
            primVertices.size(),
            sizeof(Vertex),
            Mesh::MAX_MESHLET_VERTICES,
            Mesh::MAX_MESHLET_TRIANGLES,
            0.0f
        );

        if (meshletCount == 0) {
            return { meshletOffset, 0, materialIndex };
        }

        const meshopt_Meshlet& last = rawMeshlets[meshletCount - 1];
        localMeshletVertices.resize(last.vertex_offset + last.vertex_count);
        rawMeshletTriangles.resize(last.triangle_offset + last.triangle_count * 3);
        rawMeshlets.resize(meshletCount);

        const uint32_t baseMeshletVertex = static_cast<uint32_t>(build.meshletVertices.size());
        build.meshletVertices.reserve(build.meshletVertices.size() + localMeshletVertices.size());
        for (uint32_t localIdx : localMeshletVertices) {
            build.meshletVertices.push_back(baseVertex + localIdx);
        }

        build.meshlets.reserve(build.meshlets.size() + meshletCount);
        for (const auto& m : rawMeshlets) {
            Meshlet out{};
            out.vertexOffset = baseMeshletVertex + m.vertex_offset;
            out.triangleOffset = static_cast<uint32_t>(build.packedTriangles.size());
            out.vertexCount = m.vertex_count;
            out.triangleCount = m.triangle_count;
            build.meshlets.push_back(out);

            const meshopt_Bounds bounds = meshopt_computeMeshletBounds(
                &localMeshletVertices[m.vertex_offset],
                &rawMeshletTriangles[m.triangle_offset],
                m.triangle_count,
                &primVertices[0].position[0],
                primVertices.size(),
                sizeof(Vertex)
            );

            MeshletBounds mb{};
            std::memcpy(mb.center, bounds.center, sizeof(float) * 3);
            mb.radius = bounds.radius;
            std::memcpy(mb.coneApex, bounds.cone_apex, sizeof(float) * 3);
            mb.packedCone =
                (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_axis_s8[0]))) |
                (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_axis_s8[1])) << 8) |
                (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_axis_s8[2])) << 16) |
                (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_cutoff_s8)) << 24);
            build.meshletBounds.push_back(mb);

            for (uint32_t t = 0; t < m.triangle_count; ++t) {
                const uint32_t i0 = rawMeshletTriangles[m.triangle_offset + t * 3 + 0];
                const uint32_t i1 = rawMeshletTriangles[m.triangle_offset + t * 3 + 1];
                const uint32_t i2 = rawMeshletTriangles[m.triangle_offset + t * 3 + 2];
                build.packedTriangles.push_back(i0 | (i1 << 8) | (i2 << 16));
            }
        }

        return { meshletOffset, static_cast<uint32_t>(meshletCount), materialIndex };
    }

    void Model::LoadFromGLTF(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        DX12DescriptorManager* descriptorManager,
        const std::filesystem::path& filepath) {

        auto data = fastgltf::GltfDataBuffer::FromPath(filepath);
        if (data.error() != fastgltf::Error::None) {
            throw std::runtime_error("Failed to read glTF file: " + filepath.string());
        }

        fastgltf::Parser parser;
        constexpr auto options =
            fastgltf::Options::LoadExternalBuffers |
            fastgltf::Options::DecomposeNodeMatrices;

        auto assetExpected = parser.loadGltf(data.get(), filepath.parent_path(), options);
        if (assetExpected.error() != fastgltf::Error::None) {
            throw std::runtime_error("Failed to parse glTF asset: " + filepath.string());
        }

        fastgltf::Asset& asset = assetExpected.get();

        BuildData build;
        std::vector<std::vector<SubMesh>> meshSubMeshes(asset.meshes.size());

        constexpr float kMaxF = std::numeric_limits<float>::max();
        std::vector<XMFLOAT3> meshMin(asset.meshes.size(), { kMaxF,  kMaxF,  kMaxF });
        std::vector<XMFLOAT3> meshMax(asset.meshes.size(), { -kMaxF, -kMaxF, -kMaxF });

        // 1. Build meshlets once per glTF mesh / primitive
        for (size_t meshIdx = 0; meshIdx < asset.meshes.size(); ++meshIdx) {
            const auto& gltfMesh = asset.meshes[meshIdx];

            for (const auto& primitive : gltfMesh.primitives) {
                if (primitive.type != fastgltf::PrimitiveType::Triangles) {
                    continue;
                }

                const auto posIt = primitive.findAttribute("POSITION");
                if (posIt == primitive.attributes.end()) {
                    continue;
                }

                const auto& posAccessor = asset.accessors[posIt->accessorIndex];
                std::vector<Vertex> primVertices(posAccessor.count);

                // Positions (RH -> LH: negate Z)
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, posAccessor, [&](fastgltf::math::fvec3 p, size_t idx) {
                        const float x = p.x();
                        const float y = p.y();
                        const float z = -p.z();
                        primVertices[idx].position[0] = x;
                        primVertices[idx].position[1] = y;
                        primVertices[idx].position[2] = z;
                        primVertices[idx].normal[0] = 0.0f;
                        primVertices[idx].normal[1] = 1.0f;
                        primVertices[idx].normal[2] = 0.0f;
                        primVertices[idx].uv[0] = 0.0f;
                        primVertices[idx].uv[1] = 0.0f;

                        meshMin[meshIdx].x = std::min(meshMin[meshIdx].x, x);
                        meshMin[meshIdx].y = std::min(meshMin[meshIdx].y, y);
                        meshMin[meshIdx].z = std::min(meshMin[meshIdx].z, z);
                        meshMax[meshIdx].x = std::max(meshMax[meshIdx].x, x);
                        meshMax[meshIdx].y = std::max(meshMax[meshIdx].y, y);
                        meshMax[meshIdx].z = std::max(meshMax[meshIdx].z, z);
                    }
                );

                // Normals (RH -> LH: negate Z)
                if (const auto normIt = primitive.findAttribute("NORMAL"); normIt != primitive.attributes.end()) {
                    const auto& normAccessor = asset.accessors[normIt->accessorIndex];
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                        asset, normAccessor, [&](fastgltf::math::fvec3 n, size_t idx) {
                            primVertices[idx].normal[0] = n.x();
                            primVertices[idx].normal[1] = n.y();
                            primVertices[idx].normal[2] = -n.z();
                        }
                    );
                }

                // UVs
                if (const auto uvIt = primitive.findAttribute("TEXCOORD_0"); uvIt != primitive.attributes.end()) {
                    const auto& uvAccessor = asset.accessors[uvIt->accessorIndex];
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                        asset, uvAccessor, [&](fastgltf::math::fvec2 uv, size_t idx) {
                            primVertices[idx].uv[0] = uv.x();
                            primVertices[idx].uv[1] = uv.y();
                        }
                    );
                }

                // Indices
                std::vector<uint32_t> primIndices;
                if (primitive.indicesAccessor.has_value()) {
                    const auto& idxAccessor = asset.accessors[*primitive.indicesAccessor];
                    primIndices.resize(idxAccessor.count);
                    fastgltf::iterateAccessorWithIndex<uint32_t>(
                        asset, idxAccessor, [&](uint32_t index, size_t idx) {
                            primIndices[idx] = index;
                        }
                    );
                }
                else {
                    primIndices.resize(primVertices.size());
                    for (uint32_t i = 0; i < static_cast<uint32_t>(primIndices.size()); ++i) {
                        primIndices[i] = i;
                    }
                }

                // Flip triangle winding (CCW -> CW for Left-Handed)
                for (size_t i = 0; i + 2 < primIndices.size(); i += 3) {
                    std::swap(primIndices[i + 1], primIndices[i + 2]);
                }

                const uint32_t matIdx = primitive.materialIndex.has_value()
                    ? static_cast<uint32_t>(*primitive.materialIndex)
                    : 0u;

                const SubMesh sub = AppendPrimitiveMeshlets(build, primVertices, primIndices, matIdx);
                if (sub.meshletCount > 0) {
                    meshSubMeshes[meshIdx].push_back(sub);
                }
            }
        }

        // 2. Traverse scene node hierarchy and collect world transforms + draw items
        m_drawItems.clear();
        std::vector<InstanceData> instances;

        const size_t sceneIndex = asset.defaultScene.value_or(0);

        m_boundsMin = { kMaxF,  kMaxF,  kMaxF };
        m_boundsMax = { -kMaxF, -kMaxF, -kMaxF };

        if (sceneIndex < asset.scenes.size()) {
            fastgltf::iterateSceneNodes(
                asset,
                sceneIndex,
                fastgltf::math::fmat4x4(),
                [&](fastgltf::Node& node, fastgltf::math::fmat4x4 worldMat) {
                    if (!node.meshIndex.has_value()) {
                        return;
                    }

                    const size_t meshIdx = *node.meshIndex;
                    if (meshSubMeshes[meshIdx].empty()) {
                        return;
                    }

                    const uint32_t instanceIndex = static_cast<uint32_t>(instances.size());
                    const XMMATRIX worldLH = ConvertGLTFMatrixToLH(worldMat);

                    const XMFLOAT3& lMin = meshMin[meshIdx];
                    const XMFLOAT3& lMax = meshMax[meshIdx];
                    for (int i = 0; i < 8; ++i) {
                        const XMVECTOR corner = XMVectorSet(
                            (i & 1) ? lMax.x : lMin.x,
                            (i & 2) ? lMax.y : lMin.y,
                            (i & 4) ? lMax.z : lMin.z,
                            1.0f
                        );
                        XMFLOAT3 w{};
                        XMStoreFloat3(&w, XMVector3TransformCoord(corner, worldLH));
                        m_boundsMin.x = std::min(m_boundsMin.x, w.x);
                        m_boundsMin.y = std::min(m_boundsMin.y, w.y);
                        m_boundsMin.z = std::min(m_boundsMin.z, w.z);
                        m_boundsMax.x = std::max(m_boundsMax.x, w.x);
                        m_boundsMax.y = std::max(m_boundsMax.y, w.y);
                        m_boundsMax.z = std::max(m_boundsMax.z, w.z);
                    }

                    InstanceData inst{};
                    XMStoreFloat4x4(&inst.world, XMMatrixTranspose(worldLH));
                    instances.push_back(inst);

                    for (const SubMesh& sub : meshSubMeshes[meshIdx]) {
                        m_drawItems.push_back({
                            sub.meshletOffset,
                            sub.meshletCount,
                            instanceIndex,
                            sub.materialIndex
                            });
                    }
                }
            );
        }

        if (build.meshlets.empty() || instances.empty()) {
            throw std::runtime_error("glTF asset contains no renderable triangle meshes: " + filepath.string());
        }

        UploadBuffers(device, queue, descriptorManager, build, instances);
    }

    void Model::InitializeFromGeometry(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        DX12DescriptorManager* descriptorManager,
        std::span<const Vertex> vertices,
        std::span<const uint32_t> indices) {

        BuildData build;
        const SubMesh sub = AppendPrimitiveMeshlets(build, vertices, indices, 0);

        InstanceData identity{};
        XMStoreFloat4x4(&identity.world, XMMatrixIdentity());
        std::vector<InstanceData> instances = { identity };

        m_drawItems = { { sub.meshletOffset, sub.meshletCount, 0u, 0u } };
        constexpr float kMaxF = std::numeric_limits<float>::max();
        m_boundsMin = { kMaxF,  kMaxF,  kMaxF };
        m_boundsMax = { -kMaxF, -kMaxF, -kMaxF };
        for (const Vertex& v : vertices) {
            m_boundsMin.x = std::min(m_boundsMin.x, v.position[0]);
            m_boundsMin.y = std::min(m_boundsMin.y, v.position[1]);
            m_boundsMin.z = std::min(m_boundsMin.z, v.position[2]);
            m_boundsMax.x = std::max(m_boundsMax.x, v.position[0]);
            m_boundsMax.y = std::max(m_boundsMax.y, v.position[1]);
            m_boundsMax.z = std::max(m_boundsMax.z, v.position[2]);
        }
        UploadBuffers(device, queue, descriptorManager, build, instances);
    }

    void Model::UploadBuffers(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        DX12DescriptorManager* descriptorManager,
        const BuildData& build,
        const std::vector<InstanceData>& instances) {

        m_totalMeshletCount = static_cast<uint32_t>(build.meshlets.size());

        auto upload = [&](DX12Buffer& dst, const void* data, size_t sizeInBytes, uint32_t stride) {
            dst.Initialize(device, descriptorManager, {
                .usage = BufferUsage::Default,
                .sizeInBytes = sizeInBytes,
                .stride = stride,
                .createSRV = true
                });
            dst.UploadToGPU(device, queue, data, sizeInBytes);
            };

        upload(m_vertexBuffer, build.vertices.data(), build.vertices.size() * sizeof(Vertex), sizeof(Vertex));
        upload(m_meshletBuffer, build.meshlets.data(), build.meshlets.size() * sizeof(Meshlet), sizeof(Meshlet));
        upload(m_meshletVerticesBuffer, build.meshletVertices.data(), build.meshletVertices.size() * sizeof(uint32_t), sizeof(uint32_t));
        upload(m_meshletTrianglesBuffer, build.packedTriangles.data(), build.packedTriangles.size() * sizeof(uint32_t), sizeof(uint32_t));
        upload(m_instanceBuffer, instances.data(), instances.size() * sizeof(InstanceData), sizeof(InstanceData));
        upload(m_meshletBoundsBuffer, build.meshletBounds.data(), build.meshletBounds.size() * sizeof(MeshletBounds), sizeof(MeshletBounds));


    }



}