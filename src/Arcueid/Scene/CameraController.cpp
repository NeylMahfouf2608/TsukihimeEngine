#include "CameraController.h"
#include "Camera.h"
#include "Arcueid/Platforms/Window.h"
#include <GLFW/glfw3.h>

namespace Arcueid::Scene {

    void CameraController::Update(Camera& camera, Platform::ArcWindow& window, float deltaTime) noexcept {
        const bool rightClickHeld = window.IsMouseButtonDown(GLFW_MOUSE_BUTTON_RIGHT);
        window.SetCursorLocked(rightClickHeld);

        if (rightClickHeld) {
            float deltaX = 0.0f;
            float deltaY = 0.0f;
            window.GetMouseDelta(deltaX, deltaY);

            camera.Rotate(deltaX * mouseSensitivity, -deltaY * mouseSensitivity);
        }

        float forward = 0.0f;
        float right = 0.0f;
        float up = 0.0f;

        if (window.IsKeyDown(GLFW_KEY_W))
            forward += 1.0f;
        if (window.IsKeyDown(GLFW_KEY_S))
            forward -= 1.0f;
        if (window.IsKeyDown(GLFW_KEY_D))
            right += 1.0f;
        if (window.IsKeyDown(GLFW_KEY_A))
            right -= 1.0f;
        if (window.IsKeyDown(GLFW_KEY_SPACE))
            up += 1.0f;
        if (window.IsKeyDown(GLFW_KEY_LEFT_CONTROL))
            up -= 1.0f;

        if (forward != 0.0f || right != 0.0f || up != 0.0f) {
            float speed = moveSpeed;
            if (window.IsKeyDown(GLFW_KEY_LEFT_SHIFT)) {
                speed *= sprintMultiplier;
            }
            const float step = speed * deltaTime;
            camera.MoveLocal(forward * step, right * step, up * step);
        }
    }

} // namespace Arcueid::Scene