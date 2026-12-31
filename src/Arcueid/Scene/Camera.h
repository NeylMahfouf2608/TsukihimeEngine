#pragma once

#include <DirectXMath.h>

namespace Arcueid::Scene {

    class Camera {
    public:
        Camera() = default;

        void SetPerspective(float fovYRadians, float aspectRatio, float nearZ, float farZ) noexcept;
        void SetAspectRatio(float aspectRatio) noexcept;

        void SetPosition(const DirectX::XMFLOAT3& position) noexcept;
        void SetRotation(float yawRadians, float pitchRadians) noexcept;
        void LookAt(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& target) noexcept;

        void MoveLocal(float forward, float right, float up) noexcept;
        void Rotate(float deltaYawRadians, float deltaPitchRadians) noexcept;

        [[nodiscard]] DirectX::XMFLOAT3 GetPosition() const noexcept { return m_position; }
        [[nodiscard]] DirectX::XMVECTOR GetForward() const noexcept;
        [[nodiscard]] DirectX::XMVECTOR GetRight() const noexcept;
        [[nodiscard]] DirectX::XMVECTOR GetUp() const noexcept;

        [[nodiscard]] DirectX::XMMATRIX GetViewMatrix() const noexcept;
        [[nodiscard]] DirectX::XMMATRIX GetProjectionMatrix() const noexcept;
        [[nodiscard]] DirectX::XMMATRIX GetViewProjectionMatrix() const noexcept;

    private:
        void UpdateViewMatrix() const noexcept;
        void UpdateProjectionMatrix() const noexcept;

        DirectX::XMFLOAT3 m_position{0.0f, 0.0f, -3.0f};
        float m_yaw{0.0f};
        float m_pitch{0.0f};

        float m_fovY{DirectX::XMConvertToRadians(60.0f)};
        float m_aspectRatio{16.0f / 9.0f};
        float m_nearZ{0.1f};
        float m_farZ{100.0f};

        mutable DirectX::XMFLOAT4X4 m_viewMatrix{};
        mutable DirectX::XMFLOAT4X4 m_projMatrix{};
        mutable bool m_viewDirty{true};
        mutable bool m_projDirty{true};
    };

} // namespace Arcueid::Scene