#pragma once

namespace Arcueid::Platform {
    class ArcWindow;
}

namespace Arcueid::Scene {

    class Camera;

    class CameraController {
    public:
        void Update(Camera& camera, Platform::ArcWindow& window,
                    float deltaTime) noexcept; // todo : generalize to all platforms when not flemme

        float moveSpeed{3.0f};
        float sprintMultiplier{2.5f};
        float mouseSensitivity{0.0025f};
    };

} // namespace Arcueid::Scene