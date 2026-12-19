#include "Camera.h"
#include <algorithm>
#include <cmath>

namespace Arcueid::Scene {

    using namespace DirectX;

    namespace {
        constexpr float kMaxPitch = XM_PIDIV2 - 0.01f;
    }

    void Camera::SetPerspective(float fovYRadians, float aspectRatio, float nearZ, float farZ) noexcept {
        m_fovY = fovYRadians;
        m_aspectRatio = aspectRatio;
        m_nearZ = nearZ;
        m_farZ = farZ;
        m_projDirty = true;
    }

    void Camera::SetAspectRatio(float aspectRatio) noexcept {
        if (aspectRatio > 0.0f) {
            m_aspectRatio = aspectRatio;
            m_projDirty = true;
        }
    }

    void Camera::SetPosition(const XMFLOAT3& position) noexcept {
        m_position = position;
        m_viewDirty = true;
    }

    void Camera::SetRotation(float yawRadians, float pitchRadians) noexcept {
        m_yaw = yawRadians;
        m_pitch = std::clamp(pitchRadians, -kMaxPitch, kMaxPitch);
        m_viewDirty = true;
    }

    void Camera::LookAt(const XMFLOAT3& position, const XMFLOAT3& target) noexcept {
        m_position = position;

        const XMVECTOR posVec = XMLoadFloat3(&position);
        const XMVECTOR targetVec = XMLoadFloat3(&target);
        const XMVECTOR dir = XMVector3Normalize(XMVectorSubtract(targetVec, posVec));

        XMFLOAT3 forward{};
        XMStoreFloat3(&forward, dir);

        m_pitch = std::clamp(std::asin(forward.y), -kMaxPitch, kMaxPitch);
        m_yaw = std::atan2(forward.x, forward.z);
        m_viewDirty = true;
    }

    void Camera::MoveLocal(float forward, float right, float up) noexcept {
        XMVECTOR pos = XMLoadFloat3(&m_position);
        pos = XMVectorAdd(pos, XMVectorScale(GetForward(), forward));
        pos = XMVectorAdd(pos, XMVectorScale(GetRight(), right));
        pos = XMVectorAdd(pos, XMVectorScale(XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), up));
        XMStoreFloat3(&m_position, pos);
        m_viewDirty = true;
    }

    void Camera::Rotate(float deltaYawRadians, float deltaPitchRadians) noexcept {
        SetRotation(m_yaw + deltaYawRadians, m_pitch + deltaPitchRadians);
    }

    XMVECTOR Camera::GetForward() const noexcept {
        const float cosPitch = std::cos(m_pitch);
        return XMVector3Normalize(XMVectorSet(
            std::sin(m_yaw) * cosPitch,
            std::sin(m_pitch),
            std::cos(m_yaw) * cosPitch,
            0.0f
        ));
    }

    XMVECTOR Camera::GetRight() const noexcept {
        const XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        return XMVector3Normalize(XMVector3Cross(worldUp, GetForward()));
    }

    XMVECTOR Camera::GetUp() const noexcept {
        return XMVector3Normalize(XMVector3Cross(GetForward(), GetRight()));
    }

    XMMATRIX Camera::GetViewMatrix() const noexcept {
        if (m_viewDirty) {
            UpdateViewMatrix();
        }
        return XMLoadFloat4x4(&m_viewMatrix);
    }

    XMMATRIX Camera::GetProjectionMatrix() const noexcept {
        if (m_projDirty) {
            UpdateProjectionMatrix();
        }
        return XMLoadFloat4x4(&m_projMatrix);
    }

    XMMATRIX Camera::GetViewProjectionMatrix() const noexcept {
        return XMMatrixMultiply(GetViewMatrix(), GetProjectionMatrix());
    }

    void Camera::UpdateViewMatrix() const noexcept {
        const XMVECTOR pos = XMLoadFloat3(&m_position);
        const XMVECTOR target = XMVectorAdd(pos, GetForward());
        const XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

        XMStoreFloat4x4(&m_viewMatrix, XMMatrixLookAtLH(pos, target, worldUp));
        m_viewDirty = false;
    }

    void Camera::UpdateProjectionMatrix() const noexcept {
        XMStoreFloat4x4(&m_projMatrix, XMMatrixPerspectiveFovLH(m_fovY, m_aspectRatio, m_nearZ, m_farZ));
        m_projDirty = false;
    }

}