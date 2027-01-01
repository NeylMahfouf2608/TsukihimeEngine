#include "Model.h"
#include "Arcueid/RHI/DX12UploadBatch.h"
#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <meshoptimizer.h>
#include <stb_image.h>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>

namespace Arcueid::Scene {

    using namespace DirectX;
    using namespace RHI::DX12;

    namespace {

        constexpr float kMeshletConeWeight = 0.25f;

        using StbiPtr = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;

        struct DecodedImage {
            StbiPtr pixels{nullptr, &stbi_image_free};
            int width{0};
            int height{0};
        };

        struct MeshBoundsTable {
            std::vector<std::vector<SubMesh>> subMeshes;
            std::vector<XMFLOAT3> minBounds;
            std::vector<XMFLOAT3> maxBounds;
        };

        D3D12_TEXTURE_ADDRESS_MODE ToDX12Wrap(fastgltf::Wrap wrap) noexcept {
            switch (wrap) {
            case fastgltf::Wrap::ClampToEdge:
                return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            case fastgltf::Wrap::MirroredRepeat:
                return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
            case fastgltf::Wrap::Repeat:
            default:
                return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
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

        void ApplyGLTFFilter(const fastgltf::Sampler& gltfSampler, D3D12_SAMPLER_DESC& desc) noexcept {
            if (!gltfSampler.minFilter.has_value() && !gltfSampler.magFilter.has_value()) {
                desc.Filter = D3D12_FILTER_ANISOTROPIC;
                desc.MaxAnisotropy = 16;
                return;
            }

            const bool magLinear =
                gltfSampler.magFilter.value_or(fastgltf::Filter::Linear) != fastgltf::Filter::Nearest;

            bool minLinear = true;
            bool mipLinear = true;
            if (gltfSampler.minFilter.has_value()) {
                switch (*gltfSampler.minFilter) {
                case fastgltf::Filter::Nearest:
                case fastgltf::Filter::NearestMipMapNearest:
                    minLinear = false;
                    mipLinear = false;
                    break;
                case fastgltf::Filter::NearestMipMapLinear:
                    minLinear = false;
                    mipLinear = true;
                    break;
                case fastgltf::Filter::LinearMipMapNearest:
                    minLinear = true;
                    mipLinear = false;
                    break;
                case fastgltf::Filter::Linear:
                case fastgltf::Filter::LinearMipMapLinear:
                default:
                    minLinear = true;
                    mipLinear = true;
                    break;
                }
            }

            if (minLinear && magLinear && mipLinear) {
                desc.Filter = D3D12_FILTER_ANISOTROPIC;
                desc.MaxAnisotropy = 16;
            } else {
                desc.Filter = D3D12_ENCODE_BASIC_FILTER(minLinear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
                                                        magLinear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
                                                        mipLinear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
                                                        D3D12_FILTER_REDUCTION_TYPE_STANDARD);
                desc.MaxAnisotropy = 1;
            }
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

        std::vector<std::byte> ReadFileBytes(const std::filesystem::path& path) {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file) {
                return {};
            }
            const std::streamsize size = file.tellg();
            if (size <= 0) {
                return {};
            }
            file.seekg(0, std::ios::beg);

            std::vector<std::byte> bytes(static_cast<size_t>(size));
            if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
                return {};
            }
            return bytes;
        }

        stbi_uc* DecodeImageFromMemory(const std::byte* data, size_t size, int& width, int& height, int& channels) {
            if (!data || size == 0 || size > static_cast<size_t>(std::numeric_limits<int>::max())) {
                return nullptr;
            }
            return stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data), static_cast<int>(size), &width,
                                         &height, &channels, STBI_rgb_alpha);
        }

        fastgltf::Asset ParseGLTFAsset(const std::filesystem::path& filepath) {
            auto data = fastgltf::GltfDataBuffer::FromPath(filepath);
            if (data.error() != fastgltf::Error::None) {
                throw std::runtime_error("Failed to read glTF file: " + filepath.string());
            }

            fastgltf::Parser parser;
            constexpr auto options = fastgltf::Options::LoadExternalBuffers | fastgltf::Options::LoadExternalImages;

            auto assetExpected = parser.loadGltf(data.get(), filepath.parent_path(), options);
            if (assetExpected.error() != fastgltf::Error::None) {
                throw std::runtime_error("Failed to parse glTF asset (" +
                                         std::string(fastgltf::getErrorMessage(assetExpected.error())) +
                                         "): " + filepath.string());
            }
            return std::move(assetExpected.get());
        }

        uint32_t LoadSamplers(const fastgltf::Asset& asset, DX12DescriptorManager* descriptorManager,
                              std::vector<uint32_t>& outSamplers) {

            const uint32_t defaultSampler = descriptorManager->GetOrCreateSampler(MakeDefaultSamplerDesc());
            outSamplers.clear();
            outSamplers.reserve(asset.samplers.size());

            for (const auto& gltfSampler : asset.samplers) {
                D3D12_SAMPLER_DESC desc = MakeDefaultSamplerDesc();
                desc.AddressU = ToDX12Wrap(gltfSampler.wrapS);
                desc.AddressV = ToDX12Wrap(gltfSampler.wrapT);
                ApplyGLTFFilter(gltfSampler, desc);
                outSamplers.push_back(descriptorManager->GetOrCreateSampler(desc));
            }
            return defaultSampler;
        }

        DecodedImage DecodeImageData(const fastgltf::Asset& asset, const fastgltf::DataSource& source,
                                     const std::filesystem::path& baseDir) {

            int width = 0, height = 0, channels = 0;
            stbi_uc* pixels = nullptr;

            std::visit(
                fastgltf::visitor{
                    [](const auto&) {},
                    [&](const fastgltf::sources::URI& uri) {
                        const std::filesystem::path imgPath = baseDir / uri.uri.fspath();
                        const std::vector<std::byte> fileBytes = ReadFileBytes(imgPath);
                        if (!fileBytes.empty()) {
                            pixels = DecodeImageFromMemory(fileBytes.data(), fileBytes.size(), width, height, channels);
                        }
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
                                           pixels = DecodeImageFromMemory(arr.bytes.data() + bv.byteOffset,
                                                                          bv.byteLength, width, height, channels);
                                       },
                                       [&](const fastgltf::sources::Vector& vec) {
                                           pixels = DecodeImageFromMemory(vec.bytes.data() + bv.byteOffset,
                                                                          bv.byteLength, width, height, channels);
                                       },
                                       [&](const fastgltf::sources::ByteView& byteView) {
                                           pixels = DecodeImageFromMemory(byteView.bytes.data() + bv.byteOffset,
                                                                          bv.byteLength, width, height, channels);
                                       }},
                                   buf.data);
                    }},
                source);

            return {StbiPtr(pixels, &stbi_image_free), width, height};
        }

        void LoadTextures(const fastgltf::Asset& asset, const std::filesystem::path& baseDir, ID3D12Device10* device,
                          DX12DescriptorManager* descriptorManager, std::vector<DX12Texture>& outTextures,
                          const DX12MipmapGenerator& mipGen, DX12UploadBatch& uploadBatch) {

            const size_t imageCount = asset.images.size();
            std::vector<bool> imageIsSRGB(imageCount, false);
            for (const auto& mat : asset.materials) {
                if (mat.pbrData.baseColorTexture.has_value()) {
                    const size_t texIdx = mat.pbrData.baseColorTexture->textureIndex;
                    if (texIdx < asset.textures.size() && asset.textures[texIdx].imageIndex.has_value()) {
                        const size_t imgIdx = *asset.textures[texIdx].imageIndex;
                        if (imgIdx < imageCount) {
                            imageIsSRGB[imgIdx] = true;
                        }
                    }
                }
            }

            std::vector<DecodedImage> decodedImages(imageCount);
            if (imageCount > 0) {
                std::atomic<size_t> nextIndex{0};
                const size_t threadCount =
                    std::min<size_t>(imageCount, std::max(1u, std::thread::hardware_concurrency()));

                auto worker = [&]() {
                    while (true) {
                        const size_t i = nextIndex.fetch_add(1, std::memory_order_relaxed);
                        if (i >= imageCount) {
                            break;
                        }
                        decodedImages[i] = DecodeImageData(asset, asset.images[i].data, baseDir);
                    }
                };

                std::vector<std::jthread> workers;
                workers.reserve(threadCount);
                for (size_t t = 0; t < threadCount; ++t) {
                    workers.emplace_back(worker);
                }
            }

            outTextures.clear();
            outTextures.reserve(imageCount);
            for (size_t i = 0; i < imageCount; ++i) {
                DX12Texture tex;
                auto& img = decodedImages[i];
                if (img.pixels && img.width > 0 && img.height > 0) {
                    TextureDesc texDesc{};
                    texDesc.width = static_cast<uint32_t>(img.width);
                    texDesc.height = static_cast<uint32_t>(img.height);
                    texDesc.mipLevels = 0u;
                    texDesc.format = imageIsSRGB[i] ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
                    texDesc.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                    texDesc.createSRV = true;
                    tex.Initialize(device, descriptorManager, texDesc);
                    uploadBatch.UploadTexture(tex, img.pixels.get(), 4);
                    uploadBatch.GenerateMips(mipGen, tex);

                    img.pixels.reset();
                }
                outTextures.push_back(std::move(tex));
            }
        }

        void BuildMaterials(const fastgltf::Asset& asset, const std::vector<DX12Texture>& textures,
                            const std::vector<uint32_t>& samplerIndices, uint32_t defaultSampler,
                            std::vector<MaterialData>& outMaterials) {

            auto resolveTex = [&](size_t gltfTexIdx, uint32_t& outTexSRV, uint32_t& outSamplerIdx) {
                if (gltfTexIdx >= asset.textures.size()) {
                    return;
                }
                const auto& gltfTex = asset.textures[gltfTexIdx];
                if (gltfTex.imageIndex.has_value() && *gltfTex.imageIndex < textures.size()) {
                    outTexSRV = textures[*gltfTex.imageIndex].GetSRVIndex();
                }
                if (gltfTex.samplerIndex.has_value() && *gltfTex.samplerIndex < samplerIndices.size()) {
                    outSamplerIdx = samplerIndices[*gltfTex.samplerIndex];
                } else {
                    outSamplerIdx = defaultSampler;
                }
            };

            outMaterials.clear();
            outMaterials.reserve(asset.materials.size() + 1);

            MaterialData defaultMat{};
            defaultMat.albedoSamplerIndex = defaultSampler;
            defaultMat.normalSamplerIndex = defaultSampler;
            defaultMat.metallicRoughnessSamplerIndex = defaultSampler;
            outMaterials.push_back(defaultMat);

            for (const auto& mat : asset.materials) {
                MaterialData md{};
                std::memcpy(md.baseColorFactor, mat.pbrData.baseColorFactor.data(), sizeof(float) * 4);
                md.metallicFactor = mat.pbrData.metallicFactor;
                md.roughnessFactor = mat.pbrData.roughnessFactor;
                md.alphaCutoff = mat.alphaCutoff;
                if (mat.doubleSided)
                    md.flags |= 1u;
                if (mat.alphaMode == fastgltf::AlphaMode::Mask)
                    md.flags |= 2u;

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
                    resolveTex(mat.pbrData.metallicRoughnessTexture->textureIndex, md.metallicRoughnessTexIndex,
                               md.metallicRoughnessSamplerIndex);
                } else if (md.metallicFactor == 1.0f && mat.pbrData.baseColorTexture.has_value()) {
                    md.metallicFactor = 0.0f;
                }

                outMaterials.push_back(md);
            }
        }

        bool ExtractPrimitiveGeometry(const fastgltf::Asset& asset, const fastgltf::Primitive& primitive,
                                      std::vector<Vertex>& outVertices, std::vector<uint32_t>& outIndices,
                                      XMFLOAT3& inOutMin, XMFLOAT3& inOutMax) {

            if (primitive.type != fastgltf::PrimitiveType::Triangles) {
                return false;
            }
            const auto posIt = primitive.findAttribute("POSITION");
            if (posIt == primitive.attributes.end()) {
                return false;
            }

            const auto& posAccessor = asset.accessors[posIt->accessorIndex];
            if (posAccessor.count == 0) {
                return false;
            }

            outVertices.resize(posAccessor.count);

            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                asset, posAccessor, [&](fastgltf::math::fvec3 p, size_t idx) {
                    const float x = p.x();
                    const float y = p.y();
                    const float z = -p.z();
                    outVertices[idx] = {{x, y, z}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}};
                    inOutMin.x = std::min(inOutMin.x, x);
                    inOutMin.y = std::min(inOutMin.y, y);
                    inOutMin.z = std::min(inOutMin.z, z);
                    inOutMax.x = std::max(inOutMax.x, x);
                    inOutMax.y = std::max(inOutMax.y, y);
                    inOutMax.z = std::max(inOutMax.z, z);
                });

            if (const auto normIt = primitive.findAttribute("NORMAL"); normIt != primitive.attributes.end()) {
                const auto& normAccessor = asset.accessors[normIt->accessorIndex];
                if (normAccessor.count == outVertices.size()) {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(asset, normAccessor,
                                                                              [&](fastgltf::math::fvec3 n, size_t idx) {
                                                                                  outVertices[idx].normal[0] = n.x();
                                                                                  outVertices[idx].normal[1] = n.y();
                                                                                  outVertices[idx].normal[2] = -n.z();
                                                                              });
                }
            }

            if (const auto uvIt = primitive.findAttribute("TEXCOORD_0"); uvIt != primitive.attributes.end()) {
                const auto& uvAccessor = asset.accessors[uvIt->accessorIndex];
                if (uvAccessor.count == outVertices.size()) {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                        asset, uvAccessor, [&](fastgltf::math::fvec2 uv, size_t idx) {
                            outVertices[idx].uv[0] = uv.x();
                            outVertices[idx].uv[1] = uv.y();
                        });
                }
            }

            if (primitive.indicesAccessor.has_value()) {
                const auto& idxAccessor = asset.accessors[*primitive.indicesAccessor];
                outIndices.resize(idxAccessor.count);
                fastgltf::iterateAccessorWithIndex<uint32_t>(
                    asset, idxAccessor, [&](uint32_t index, size_t idx) { outIndices[idx] = index; });
            } else {
                outIndices.resize(outVertices.size());
                for (uint32_t i = 0; i < static_cast<uint32_t>(outIndices.size()); ++i) {
                    outIndices[i] = i;
                }
            }

            if (outIndices.size() < 3) {
                return false;
            }

            // Flip triangle winding (CCW -> CW for Left-Handed)
            for (size_t i = 0; i + 2 < outIndices.size(); i += 3) {
                std::swap(outIndices[i + 1], outIndices[i + 2]);
            }

            return true;
        }

        void CollectSceneInstances(fastgltf::Asset& asset, const MeshBoundsTable& meshes,
                                   std::vector<InstanceData>& outInstances, std::vector<DrawItem>& outDrawItems,
                                   XMFLOAT3& outBoundsMin, XMFLOAT3& outBoundsMax) {

            constexpr float kMaxF = std::numeric_limits<float>::max();
            outDrawItems.clear();
            outInstances.clear();
            outBoundsMin = {kMaxF, kMaxF, kMaxF};
            outBoundsMax = {-kMaxF, -kMaxF, -kMaxF};

            const size_t sceneIndex = asset.defaultScene.value_or(0);
            if (sceneIndex >= asset.scenes.size()) {
                return;
            }

            fastgltf::iterateSceneNodes(
                asset, sceneIndex, fastgltf::math::fmat4x4(),
                [&](const fastgltf::Node& node, fastgltf::math::fmat4x4 worldMat) {
                    if (!node.meshIndex.has_value()) {
                        return;
                    }
                    const size_t meshIdx = *node.meshIndex;
                    if (meshIdx >= meshes.subMeshes.size() || meshes.subMeshes[meshIdx].empty()) {
                        return;
                    }

                    const uint32_t instanceIndex = static_cast<uint32_t>(outInstances.size());
                    const XMMATRIX worldLH = ConvertGLTFMatrixToLH(worldMat);

                    const XMFLOAT3& lMin = meshes.minBounds[meshIdx];
                    const XMFLOAT3& lMax = meshes.maxBounds[meshIdx];
                    for (int i = 0; i < 8; ++i) {
                        const XMVECTOR corner = XMVectorSet((i & 1) ? lMax.x : lMin.x, (i & 2) ? lMax.y : lMin.y,
                                                            (i & 4) ? lMax.z : lMin.z, 1.0f);
                        XMFLOAT3 w{};
                        XMStoreFloat3(&w, XMVector3TransformCoord(corner, worldLH));
                        outBoundsMin.x = std::min(outBoundsMin.x, w.x);
                        outBoundsMin.y = std::min(outBoundsMin.y, w.y);
                        outBoundsMin.z = std::min(outBoundsMin.z, w.z);
                        outBoundsMax.x = std::max(outBoundsMax.x, w.x);
                        outBoundsMax.y = std::max(outBoundsMax.y, w.y);
                        outBoundsMax.z = std::max(outBoundsMax.z, w.z);
                    }

                    InstanceData inst{};
                    XMStoreFloat4x4(&inst.world, XMMatrixTranspose(worldLH));
                    outInstances.push_back(inst);

                    for (const SubMesh& sub : meshes.subMeshes[meshIdx]) {
                        outDrawItems.push_back({sub.meshletOffset, sub.meshletCount, instanceIndex, sub.materialIndex});
                    }
                });
        }

    } // namespace

    Model::~Model() {
        Shutdown();
    }

    void Model::Shutdown() noexcept {
        m_vertexBuffer.Shutdown();
        m_meshletBuffer.Shutdown();
        m_meshletVerticesBuffer.Shutdown();
        m_meshletTrianglesBuffer.Shutdown();
        m_meshletBoundsBuffer.Shutdown();
        m_instanceBuffer.Shutdown();
        m_materialBuffer.Shutdown();

        m_textures.clear();
        m_drawItems.clear();
        m_totalMeshletCount = 0;
        m_boundsMin = {0.0f, 0.0f, 0.0f};
        m_boundsMax = {0.0f, 0.0f, 0.0f};
    }

    SubMesh Model::AppendPrimitiveMeshlets(BuildData& build, std::span<const Vertex> primVertices,
                                           std::span<const uint32_t> primIndices, uint32_t materialIndex) {

        const uint32_t meshletOffset = static_cast<uint32_t>(build.meshlets.size());
        if (primVertices.empty() || primIndices.size() < 3) {
            return {meshletOffset, 0, materialIndex};
        }

        const uint32_t baseVertex = static_cast<uint32_t>(build.vertices.size());
        build.vertices.insert(build.vertices.end(), primVertices.begin(), primVertices.end());

        const size_t maxMeshlets =
            meshopt_buildMeshletsBound(primIndices.size(), MAX_MESHLET_VERTICES, MAX_MESHLET_TRIANGLES);

        build.scratchMeshlets.resize(maxMeshlets);
        build.scratchMeshletVertices.resize(maxMeshlets * MAX_MESHLET_VERTICES);
        build.scratchMeshletTriangles.resize(maxMeshlets * MAX_MESHLET_TRIANGLES * 3);

        const size_t meshletCount = meshopt_buildMeshlets(
            build.scratchMeshlets.data(), build.scratchMeshletVertices.data(), build.scratchMeshletTriangles.data(),
            primIndices.data(), primIndices.size(), &primVertices[0].position[0], primVertices.size(), sizeof(Vertex),
            MAX_MESHLET_VERTICES, MAX_MESHLET_TRIANGLES, kMeshletConeWeight);

        if (meshletCount == 0) {
            return {meshletOffset, 0, materialIndex};
        }

        const meshopt_Meshlet& last = build.scratchMeshlets[meshletCount - 1];
        const size_t totalLocalVerts = last.vertex_offset + last.vertex_count;
        const size_t totalLocalTris = (last.triangle_offset + last.triangle_count * 3) / 3;

        build.meshlets.reserve(build.meshlets.size() + meshletCount);
        build.meshletBounds.reserve(build.meshletBounds.size() + meshletCount);
        build.meshletVertices.reserve(build.meshletVertices.size() + totalLocalVerts);
        build.packedTriangles.reserve(build.packedTriangles.size() + totalLocalTris);

        for (size_t i = 0; i < meshletCount; ++i) {
            const meshopt_Meshlet& m = build.scratchMeshlets[i];
            uint32_t* localVerts = &build.scratchMeshletVertices[m.vertex_offset];
            uint8_t* localTris = &build.scratchMeshletTriangles[m.triangle_offset];

            meshopt_optimizeMeshlet(localVerts, localTris, m.triangle_count, m.vertex_count);

            Meshlet out{};
            out.vertexOffset = static_cast<uint32_t>(build.meshletVertices.size());
            out.triangleOffset = static_cast<uint32_t>(build.packedTriangles.size());
            out.vertexCount = m.vertex_count;
            out.triangleCount = m.triangle_count;
            build.meshlets.push_back(out);

            for (uint32_t v = 0; v < m.vertex_count; ++v) {
                build.meshletVertices.push_back(baseVertex + localVerts[v]);
            }

            const meshopt_Bounds bounds =
                meshopt_computeMeshletBounds(localVerts, localTris, m.triangle_count, &primVertices[0].position[0],
                                             primVertices.size(), sizeof(Vertex));

            MeshletBounds mb{};
            std::memcpy(mb.center, bounds.center, sizeof(float) * 3);
            mb.radius = bounds.radius;
            std::memcpy(mb.coneApex, bounds.cone_apex, sizeof(float) * 3);
            mb.packedCone = (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_axis_s8[0]))) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_axis_s8[1])) << 8) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_axis_s8[2])) << 16) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(bounds.cone_cutoff_s8)) << 24);
            build.meshletBounds.push_back(mb);

            for (uint32_t t = 0; t < m.triangle_count; ++t) {
                const uint32_t i0 = localTris[t * 3 + 0];
                const uint32_t i1 = localTris[t * 3 + 1];
                const uint32_t i2 = localTris[t * 3 + 2];
                build.packedTriangles.push_back(i0 | (i1 << 8) | (i2 << 16));
            }
        }

        return {meshletOffset, static_cast<uint32_t>(meshletCount), materialIndex};
    }

    void Model::LoadFromGLTF(ID3D12Device10* device, DX12CommandQueue* queue, DX12DescriptorManager* descriptorManager,
                             const std::filesystem::path& filepath, const DX12MipmapGenerator& mipGen) {

        assert(device != nullptr && queue != nullptr && descriptorManager != nullptr);
        Shutdown();

        fastgltf::Asset asset = ParseGLTFAsset(filepath);
        BuildData build;

        DX12UploadBatch uploadBatch;
        uploadBatch.Initialize(device, queue, descriptorManager);
        uploadBatch.Begin();

        std::vector<uint32_t> samplerIndices;
        const uint32_t defaultSampler = LoadSamplers(asset, descriptorManager, samplerIndices);
        LoadTextures(asset, filepath.parent_path(), device, descriptorManager, m_textures, mipGen, uploadBatch);
        BuildMaterials(asset, m_textures, samplerIndices, defaultSampler, build.materials);

        constexpr float kMaxF = std::numeric_limits<float>::max();
        MeshBoundsTable meshes{.subMeshes = std::vector<std::vector<SubMesh>>(asset.meshes.size()),
                               .minBounds = std::vector<XMFLOAT3>(asset.meshes.size(), {kMaxF, kMaxF, kMaxF}),
                               .maxBounds = std::vector<XMFLOAT3>(asset.meshes.size(), {-kMaxF, -kMaxF, -kMaxF})};

        std::vector<Vertex> primVertices;
        std::vector<uint32_t> primIndices;
        for (size_t meshIdx = 0; meshIdx < asset.meshes.size(); ++meshIdx) {
            for (const auto& primitive : asset.meshes[meshIdx].primitives) {
                if (!ExtractPrimitiveGeometry(asset, primitive, primVertices, primIndices, meshes.minBounds[meshIdx],
                                              meshes.maxBounds[meshIdx])) {
                    continue;
                }
                const uint32_t matIdx =
                    primitive.materialIndex.has_value() ? static_cast<uint32_t>(*primitive.materialIndex) + 1u : 0u;
                const SubMesh sub = AppendPrimitiveMeshlets(build, primVertices, primIndices, matIdx);
                if (sub.meshletCount > 0) {
                    meshes.subMeshes[meshIdx].push_back(sub);
                }
            }
        }

        std::vector<InstanceData> instances;
        CollectSceneInstances(asset, meshes, instances, m_drawItems, m_boundsMin, m_boundsMax);

        if (build.meshlets.empty() || instances.empty()) {
            Shutdown();
            throw std::runtime_error("glTF asset contains no renderable triangle meshes: " + filepath.string());
        }

        uint32_t validTextures = 0;
        for (const auto& t : m_textures) {
            if (t.GetSRVIndex() != DescriptorHandle::INVALID_INDEX)
                ++validTextures;
        }
        std::cout << "[Model] Textures uploaded: " << validTextures << " / " << asset.images.size()
                  << " | Materials: " << build.materials.size() << "\n";

        UploadBuffers(device, descriptorManager, uploadBatch, build, instances);
        uploadBatch.SubmitAndWait();
    }

    void Model::InitializeFromGeometry(ID3D12Device10* device, DX12CommandQueue* queue,
                                       DX12DescriptorManager* descriptorManager, std::span<const Vertex> vertices,
                                       std::span<const uint32_t> indices) {

        assert(device != nullptr && queue != nullptr && descriptorManager != nullptr);
        Shutdown();

        if (vertices.empty() || indices.size() < 3) {
            throw std::runtime_error("Cannot initialize Model from empty geometry.");
        }

        BuildData build;
        const uint32_t defaultSampler = descriptorManager->GetOrCreateSampler(MakeDefaultSamplerDesc());
        MaterialData defaultMat{};
        defaultMat.albedoSamplerIndex = defaultSampler;
        defaultMat.normalSamplerIndex = defaultSampler;
        defaultMat.metallicRoughnessSamplerIndex = defaultSampler;
        build.materials.push_back(defaultMat);

        const SubMesh sub = AppendPrimitiveMeshlets(build, vertices, indices, 0);
        if (sub.meshletCount == 0) {
            throw std::runtime_error("Geometry produced zero meshlets.");
        }

        InstanceData identity{};
        XMStoreFloat4x4(&identity.world, XMMatrixIdentity());
        std::vector<InstanceData> instances = {identity};

        m_drawItems = {{sub.meshletOffset, sub.meshletCount, 0u, 0u}};
        constexpr float kMaxF = std::numeric_limits<float>::max();
        m_boundsMin = {kMaxF, kMaxF, kMaxF};
        m_boundsMax = {-kMaxF, -kMaxF, -kMaxF};
        for (const Vertex& v : vertices) {
            m_boundsMin.x = std::min(m_boundsMin.x, v.position[0]);
            m_boundsMin.y = std::min(m_boundsMin.y, v.position[1]);
            m_boundsMin.z = std::min(m_boundsMin.z, v.position[2]);
            m_boundsMax.x = std::max(m_boundsMax.x, v.position[0]);
            m_boundsMax.y = std::max(m_boundsMax.y, v.position[1]);
            m_boundsMax.z = std::max(m_boundsMax.z, v.position[2]);
        }

        DX12UploadBatch uploadBatch;
        uploadBatch.Initialize(device, queue, descriptorManager);
        uploadBatch.Begin();
        UploadBuffers(device, descriptorManager, uploadBatch, build, instances);
        uploadBatch.SubmitAndWait();
    }

    void Model::UploadBuffers(ID3D12Device10* device, DX12DescriptorManager* descriptorManager,
                              DX12UploadBatch& uploadBatch, const BuildData& build,
                              const std::vector<InstanceData>& instances) {

        m_totalMeshletCount = static_cast<uint32_t>(build.meshlets.size());

        auto upload = [&](DX12Buffer& dst, const void* data, size_t sizeInBytes, uint32_t stride) {
            dst.Initialize(
                device, descriptorManager,
                {.usage = BufferUsage::Default, .sizeInBytes = sizeInBytes, .stride = stride, .createSRV = true});
            uploadBatch.UploadBuffer(dst, data, sizeInBytes);
        };

        upload(m_vertexBuffer, build.vertices.data(), build.vertices.size() * sizeof(Vertex), sizeof(Vertex));
        upload(m_meshletBuffer, build.meshlets.data(), build.meshlets.size() * sizeof(Meshlet), sizeof(Meshlet));
        upload(m_meshletVerticesBuffer, build.meshletVertices.data(), build.meshletVertices.size() * sizeof(uint32_t),
               sizeof(uint32_t));
        upload(m_meshletTrianglesBuffer, build.packedTriangles.data(), build.packedTriangles.size() * sizeof(uint32_t),
               sizeof(uint32_t));
        upload(m_meshletBoundsBuffer, build.meshletBounds.data(), build.meshletBounds.size() * sizeof(MeshletBounds),
               sizeof(MeshletBounds));
        upload(m_instanceBuffer, instances.data(), instances.size() * sizeof(InstanceData), sizeof(InstanceData));
        upload(m_materialBuffer, build.materials.data(), build.materials.size() * sizeof(MaterialData),
               sizeof(MaterialData));
    }

} // namespace Arcueid::Scene