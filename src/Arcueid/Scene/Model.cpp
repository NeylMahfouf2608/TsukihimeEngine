#include "Model.h"
#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <meshoptimizer.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <iostream>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace Arcueid::Scene {

    using namespace DirectX;
    using namespace RHI::DX12;

    namespace {
        D3D12_TEXTURE_ADDRESS_MODE ToDX12Wrap(fastgltf::Wrap wrap) noexcept {
            switch (wrap) {
            case fastgltf::Wrap::ClampToEdge:    return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            case fastgltf::Wrap::MirroredRepeat: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
            case fastgltf::Wrap::Repeat:
            default:                             return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            }
        }

        D3D12_SAMPLER_DESC MakeDefaultSamplerDesc() noexcept {
            D3D12_SAMPLER_DESC desc{};
            desc.Filter = D3D12_FILTER_ANISOTROPIC;
            desc.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            desc.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            desc.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            desc.MaxAnisotropy = 16;
            desc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            desc.MinLOD = 0.0f;
            desc.MaxLOD = D3D12_FLOAT32_MAX;
            return desc;
        }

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

        stbi_uc* DecodeImageFromMemory(const std::byte* data, size_t size, int& width, int& height, int& channels) {
            return stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(data),
                static_cast<int>(size),
                &width, &height, &channels, STBI_rgb_alpha
            );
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
            fastgltf::Options::DecomposeNodeMatrices |
            fastgltf::Options::LoadExternalImages;

        auto assetExpected = parser.loadGltf(data.get(), filepath.parent_path(), options);
        if (assetExpected.error() != fastgltf::Error::None) {
            throw std::runtime_error(
                "Failed to parse glTF asset (" +
                std::string(fastgltf::getErrorMessage(assetExpected.error())) +
                "): " + filepath.string()
            );
        }

        fastgltf::Asset& asset = assetExpected.get();
        BuildData build;

        const uint32_t defaultSampler = descriptorManager->CreateSampler(MakeDefaultSamplerDesc());
        m_samplerIndices.clear();
        m_samplerIndices.reserve(asset.samplers.size());
        for (const auto& gltfSampler : asset.samplers) {
            D3D12_SAMPLER_DESC desc = MakeDefaultSamplerDesc();
            desc.AddressU = ToDX12Wrap(gltfSampler.wrapS);
            desc.AddressV = ToDX12Wrap(gltfSampler.wrapT);
            if (gltfSampler.magFilter == fastgltf::Filter::Nearest &&
                gltfSampler.minFilter == fastgltf::Filter::Nearest) {
                desc.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
            }
            m_samplerIndices.push_back(descriptorManager->CreateSampler(desc));
        }

        std::vector<bool> imageIsSRGB(asset.images.size(), false);
        for (const auto& mat : asset.materials) {
            if (mat.pbrData.baseColorTexture.has_value()) {
                const size_t texIdx = mat.pbrData.baseColorTexture->textureIndex;
                if (texIdx < asset.textures.size() && asset.textures[texIdx].imageIndex.has_value()) {
                    imageIsSRGB[*asset.textures[texIdx].imageIndex] = true;
                }
            }
        }

        const std::filesystem::path baseDir = filepath.parent_path();
        m_textures.clear();
        m_textures.reserve(asset.images.size());

        for (size_t i = 0; i < asset.images.size(); ++i) {
            int width = 0, height = 0, channels = 0;
            stbi_uc* pixels = nullptr;
            std::filesystem::path debugPath;

            std::visit(fastgltf::visitor{
                [](const auto&) {},
                [&](const fastgltf::sources::URI& uri) {
                    debugPath = baseDir / uri.uri.fspath();
                    pixels = stbi_load(debugPath.string().c_str(), &width, &height, &channels, STBI_rgb_alpha);
                },
                [&](const fastgltf::sources::Array& arr) {
                    pixels = DecodeImageFromMemory(arr.bytes.data(), arr.bytes.size(), width, height, channels);
                },
                [&](const fastgltf::sources::Vector& vec) {
                    pixels = DecodeImageFromMemory(vec.bytes.data(), vec.bytes.size(), width, height, channels);
                },
                [&](const fastgltf::sources::ByteView& view) {
                    pixels = DecodeImageFromMemory(view.bytes.data(), view.bytes.size(), width, height, channels);
                },
                [&](const fastgltf::sources::BufferView& view) {
                    const auto& bv = asset.bufferViews[view.bufferViewIndex];
                    const auto& buf = asset.buffers[bv.bufferIndex];
                    std::visit(fastgltf::visitor{
                        [](const auto&) {},
                        [&](const fastgltf::sources::Array& arr) {
                            pixels = DecodeImageFromMemory(arr.bytes.data() + bv.byteOffset, bv.byteLength, width, height, channels);
                        },
                        [&](const fastgltf::sources::Vector& vec) {
                            pixels = DecodeImageFromMemory(vec.bytes.data() + bv.byteOffset, bv.byteLength, width, height, channels);
                        },
                        [&](const fastgltf::sources::ByteView& byteView) {
                            pixels = DecodeImageFromMemory(byteView.bytes.data() + bv.byteOffset, bv.byteLength, width, height, channels);
                        }
                    }, buf.data);
                }
                }, asset.images[i].data);

            DX12Texture tex;
            if (pixels && width > 0 && height > 0) {
                TextureDesc texDesc{};
                texDesc.width = static_cast<uint32_t>(width);
                texDesc.height = static_cast<uint32_t>(height);
                texDesc.format = imageIsSRGB[i] ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
                texDesc.createSRV = true;
                tex.Initialize(device, descriptorManager, texDesc);
                tex.UploadToGPU(device, queue, pixels, 4);
                stbi_image_free(pixels);
            }
            else if (i < 3) {
                std::cerr << "[Model] Image " << i << " failed | path: " << debugPath
                    << " | exists: " << std::filesystem::exists(debugPath)
                    << " | reason: " << (stbi_failure_reason() ? stbi_failure_reason() : "no visitor match")
                    << " | variant_idx: " << asset.images[i].data.index() 
                    << "\n";
            }
            m_textures.push_back(std::move(tex));
        }
        auto resolveTex = [&](size_t gltfTexIdx, uint32_t& outTexSRV, uint32_t& outSamplerIdx) {
            if (gltfTexIdx >= asset.textures.size()) {
                return;
            }
            const auto& gltfTex = asset.textures[gltfTexIdx];
            if (gltfTex.imageIndex.has_value() && *gltfTex.imageIndex < m_textures.size()) {
                outTexSRV = m_textures[*gltfTex.imageIndex].GetSRVIndex();
            }
            if (gltfTex.samplerIndex.has_value() && *gltfTex.samplerIndex < m_samplerIndices.size()) {
                outSamplerIdx = m_samplerIndices[*gltfTex.samplerIndex];
            }
            else {
                outSamplerIdx = defaultSampler;
            }
            };

        MaterialData defaultMat{};
        defaultMat.albedoSamplerIndex = defaultSampler;
        defaultMat.normalSamplerIndex = defaultSampler;
        defaultMat.metallicRoughnessSamplerIndex = defaultSampler;
        build.materials.push_back(defaultMat);

        build.materials.reserve(asset.materials.size() + 1);
        for (const auto& mat : asset.materials) {
            MaterialData md{};
            std::memcpy(md.baseColorFactor, mat.pbrData.baseColorFactor.data(), sizeof(float) * 4);
            md.metallicFactor = mat.pbrData.metallicFactor;
            md.roughnessFactor = mat.pbrData.roughnessFactor;
            md.alphaCutoff = mat.alphaCutoff;
            if (mat.doubleSided) md.flags |= 1u;
            if (mat.alphaMode == fastgltf::AlphaMode::Mask) md.flags |= 2u;

            md.albedoSamplerIndex = defaultSampler;
            md.normalSamplerIndex = defaultSampler;
            md.metallicRoughnessSamplerIndex = defaultSampler;

            if (mat.pbrData.baseColorTexture.has_value()) {
                resolveTex(mat.pbrData.baseColorTexture->textureIndex, md.albedoTexIndex, md.albedoSamplerIndex);
            }
            if (mat.normalTexture.has_value()) {
                resolveTex(mat.normalTexture->textureIndex, md.normalTexIndex, md.normalSamplerIndex);
            }
            if (mat.pbrData.metallicRoughnessTexture.has_value()) {
                resolveTex(mat.pbrData.metallicRoughnessTexture->textureIndex, md.metallicRoughnessTexIndex, md.metallicRoughnessSamplerIndex);
            }

            build.materials.push_back(md);
        }

        std::vector<std::vector<SubMesh>> meshSubMeshes(asset.meshes.size());

        constexpr float kMaxF = std::numeric_limits<float>::max();
        std::vector<XMFLOAT3> meshMin(asset.meshes.size(), { kMaxF,  kMaxF,  kMaxF });
        std::vector<XMFLOAT3> meshMax(asset.meshes.size(), { -kMaxF, -kMaxF, -kMaxF });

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

                for (size_t i = 0; i + 2 < primIndices.size(); i += 3) {
                    std::swap(primIndices[i + 1], primIndices[i + 2]);
                }

                // +1 because index 0 is the fallback default material
                const uint32_t matIdx = primitive.materialIndex.has_value()
                    ? static_cast<uint32_t>(*primitive.materialIndex) + 1u
                    : 0u;

                const SubMesh sub = AppendPrimitiveMeshlets(build, primVertices, primIndices, matIdx);
                if (sub.meshletCount > 0) {
                    meshSubMeshes[meshIdx].push_back(sub);
                }
            }
        }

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

        uint32_t validTextures = 0;
        for (const auto& t : m_textures) {
            if (t.GetSRVIndex() != DescriptorHandle::INVALID_INDEX) ++validTextures;
        }
        std::cout << "[Model] Textures uploaded: " << validTextures << " / " << asset.images.size()
            << " | Materials: " << build.materials.size() << "\n";

        UploadBuffers(device, queue, descriptorManager, build, instances);

        UploadBuffers(device, queue, descriptorManager, build, instances);
    }

    void Model::InitializeFromGeometry(
        ID3D12Device10* device,
        DX12CommandQueue* queue,
        DX12DescriptorManager* descriptorManager,
        std::span<const Vertex> vertices,
        std::span<const uint32_t> indices) {

        BuildData build;
        const uint32_t defaultSampler = descriptorManager->CreateSampler(MakeDefaultSamplerDesc());
        MaterialData defaultMat{};
        defaultMat.albedoSamplerIndex = defaultSampler;
        defaultMat.normalSamplerIndex = defaultSampler;
        defaultMat.metallicRoughnessSamplerIndex = defaultSampler;
        build.materials.push_back(defaultMat);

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
        upload(m_meshletBoundsBuffer, build.meshletBounds.data(), build.meshletBounds.size() * sizeof(MeshletBounds), sizeof(MeshletBounds));
        upload(m_instanceBuffer, instances.data(), instances.size() * sizeof(InstanceData), sizeof(InstanceData));
        upload(m_materialBuffer, build.materials.data(), build.materials.size() * sizeof(MaterialData), sizeof(MaterialData));
    }

}