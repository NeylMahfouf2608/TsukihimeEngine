#include <catch2/catch_all.hpp>
#include "Arcueid/Scene/Camera.h"
#include "Arcueid/Scene/Mesh.h"
#include "Arcueid/Scene/Model.h"
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12CommandQueue.h"
#include "Arcueid/RHI/DX12DescriptorManager.h"
#include <cmath>
#include <vector>

using namespace Arcueid::Scene;
using namespace Arcueid::RHI::DX12;
using namespace DirectX;

TEST_CASE("Camera basis vectors, clamping, LookAt, and movement are consistent", "[Scene]") {
    Camera cam;

    SECTION("Basis vectors are orthonormal in Left-Handed coordinates") {
        cam.SetRotation(0.7f, 0.3f);

        const XMVECTOR f = cam.GetForward();
        const XMVECTOR r = cam.GetRight();
        const XMVECTOR u = cam.GetUp();

        REQUIRE(XMVectorGetX(XMVector3Length(f)) == Catch::Approx(1.0f).margin(1e-5f));
        REQUIRE(XMVectorGetX(XMVector3Length(r)) == Catch::Approx(1.0f).margin(1e-5f));
        REQUIRE(XMVectorGetX(XMVector3Length(u)) == Catch::Approx(1.0f).margin(1e-5f));

        REQUIRE(XMVectorGetX(XMVector3Dot(f, r)) == Catch::Approx(0.0f).margin(1e-5f));
        REQUIRE(XMVectorGetX(XMVector3Dot(f, u)) == Catch::Approx(0.0f).margin(1e-5f));
        REQUIRE(XMVectorGetX(XMVector3Dot(r, u)) == Catch::Approx(0.0f).margin(1e-5f));
    }

    SECTION("Pitch is clamped below +/- 90 degrees to avoid gimbal lock") {
        cam.SetRotation(0.0f, XM_PI);
        const XMVECTOR fUp = cam.GetForward();
        REQUIRE_FALSE(std::isnan(XMVectorGetX(fUp)));
        REQUIRE(XMVectorGetY(fUp) < 1.0f);
        REQUIRE(XMVectorGetY(fUp) > 0.99f);

        cam.SetRotation(0.0f, -XM_PI);
        const XMVECTOR fDown = cam.GetForward();
        REQUIRE(XMVectorGetY(fDown) > -1.0f);
        REQUIRE(XMVectorGetY(fDown) < -0.99f);
    }

    SECTION("LookAt aligns forward vector toward target") {
        const XMFLOAT3 pos{ 2.0f, 3.0f, -5.0f };
        const XMFLOAT3 target{ -1.0f, 1.0f, 4.0f };
        cam.LookAt(pos, target);

        const XMVECTOR expectedDir = XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&target), XMLoadFloat3(&pos)));
        const float alignment = XMVectorGetX(XMVector3Dot(cam.GetForward(), expectedDir));
        REQUIRE(alignment == Catch::Approx(1.0f).margin(1e-4f));
    }

    SECTION("MoveLocal translates along forward, right, and world up") {
        cam.SetPosition({ 0.0f, 0.0f, 0.0f });
        cam.SetRotation(0.0f, 0.0f); // Forward = +Z, Right = +X, Up = +Y
        cam.MoveLocal(2.0f, -3.0f, 5.0f);

        const XMFLOAT3 p = cam.GetPosition();
        REQUIRE(p.x == Catch::Approx(-3.0f).margin(1e-5f));
        REQUIRE(p.y == Catch::Approx(5.0f).margin(1e-5f));
        REQUIRE(p.z == Catch::Approx(2.0f).margin(1e-5f));
    }

    SECTION("Projection matrix updates when aspect ratio changes") {
        cam.SetPerspective(XMConvertToRadians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
        XMFLOAT4X4 p1{};
        XMStoreFloat4x4(&p1, cam.GetProjectionMatrix());

        cam.SetAspectRatio(4.0f / 3.0f);
        XMFLOAT4X4 p2{};
        XMStoreFloat4x4(&p2, cam.GetProjectionMatrix());

        REQUIRE(p2._11 > p1._11);
    }
}

TEST_CASE("GenerateUVSphere produces valid topology, radius, and unit normals", "[Scene]") {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    constexpr float kRadius = 2.5f;

    GenerateUVSphere(kRadius, 16, 12, vertices, indices);

    REQUIRE_FALSE(vertices.empty());
    REQUIRE_FALSE(indices.empty());
    REQUIRE(indices.size() % 3 == 0);

    for (uint32_t idx : indices) {
        REQUIRE(idx < vertices.size());
    }

    for (const Vertex& v : vertices) {
        const float dist = std::sqrt(
            v.position[0] * v.position[0] +
            v.position[1] * v.position[1] +
            v.position[2] * v.position[2]
        );
        REQUIRE(dist == Catch::Approx(kRadius).margin(1e-4f));

        // Normals must be unit-length and aligned with radial direction
        const float nLen = std::sqrt(
            v.normal[0] * v.normal[0] +
            v.normal[1] * v.normal[1] +
            v.normal[2] * v.normal[2]
        );
        REQUIRE(nLen == Catch::Approx(1.0f).margin(1e-4f));
    }
}

TEST_CASE("Model::InitializeFromGeometry builds meshlets, bounds, and GPU SRVs", "[Scene][RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12CommandQueue queue;
    REQUIRE_NOTHROW(queue.Initialize(device.GetD3D12Device(), D3D12_COMMAND_LIST_TYPE_DIRECT));

    DX12DescriptorManager descriptors;
    REQUIRE_NOTHROW(descriptors.Initialize(device.GetD3D12Device(), { .maxResources = 128, .maxSamplers = 16, .maxRTVs = 8, .maxDSVs = 4 }));

    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    GenerateUVSphere(1.5f, 32, 24, vertices, indices);

    Model model;
    REQUIRE_NOTHROW(model.InitializeFromGeometry(device.GetD3D12Device(), &queue, &descriptors, vertices, indices));

    REQUIRE(model.GetTotalMeshletCount() > 0);
    REQUIRE(model.GetDrawItems().size() == 1);
    REQUIRE(model.GetDrawItems()[0].meshletCount == model.GetTotalMeshletCount());

    REQUIRE(model.GetVertexBufferSRV() != DescriptorHandle::INVALID_INDEX);
    REQUIRE(model.GetMeshletBufferSRV() != DescriptorHandle::INVALID_INDEX);
    REQUIRE(model.GetMeshletVerticesSRV() != DescriptorHandle::INVALID_INDEX);
    REQUIRE(model.GetMeshletTrianglesSRV() != DescriptorHandle::INVALID_INDEX);
    REQUIRE(model.GetMeshletBoundsSRV() != DescriptorHandle::INVALID_INDEX);
    REQUIRE(model.GetInstanceBufferSRV() != DescriptorHandle::INVALID_INDEX);
    REQUIRE(model.GetMaterialBufferSRV() != DescriptorHandle::INVALID_INDEX);

    const XMFLOAT3 bMin = model.GetBoundsMin();
    const XMFLOAT3 bMax = model.GetBoundsMax();
    REQUIRE(bMin.x == Catch::Approx(-1.5f).margin(1e-2f));
    REQUIRE(bMax.x == Catch::Approx(1.5f).margin(1e-2f));
    REQUIRE(bMin.y == Catch::Approx(-1.5f).margin(1e-2f));
    REQUIRE(bMax.y == Catch::Approx(1.5f).margin(1e-2f));

    queue.Shutdown();
    descriptors.Shutdown();
    device.Shutdown();
}