#include "Window.h"
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif
#include <stdexcept>
#include <string>

namespace Arcueid::Platform {

    ArcWindow::~ArcWindow() {
        Shutdown();
    }

    void ArcWindow::Initialize(const WindowDesc& desc) {
        if (!glfwInit()) {
            throw std::runtime_error("Failed to initialize GLFW.");
        }

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        std::string title(desc.title);

        m_window = glfwCreateWindow(
            static_cast<int>(desc.width),
            static_cast<int>(desc.height),
            title.c_str(),
            nullptr,
            nullptr
        );

        if (!m_window) {
            glfwTerminate();
            throw std::runtime_error("Failed to create GLFW window.");
        }

        m_width = desc.width;
        m_height = desc.height;

        glfwSetWindowUserPointer(m_window, this);
        glfwSetFramebufferSizeCallback(m_window, FramebufferSizeCallback);
    }

    void ArcWindow::Shutdown() noexcept {
        if (m_window) {
            glfwDestroyWindow(m_window);
            m_window = nullptr;
            glfwTerminate();
        }
    }

    void ArcWindow::PollEvents() {
        glfwPollEvents();

        double mouseX = 0.0;
        double mouseY = 0.0;
        glfwGetCursorPos(m_window, &mouseX, &mouseY);

        if (m_firstMouse) {
            m_lastMouseX = mouseX;
            m_lastMouseY = mouseY;
            m_firstMouse = false;
        }

        m_mouseDeltaX = static_cast<float>(mouseX - m_lastMouseX);
        m_mouseDeltaY = static_cast<float>(mouseY - m_lastMouseY);
        m_lastMouseX = mouseX;
        m_lastMouseY = mouseY;
    }

    bool ArcWindow::IsKeyDown(int key) const noexcept {
        return m_window && glfwGetKey(m_window, key) == GLFW_PRESS;
    }

    bool ArcWindow::IsMouseButtonDown(int button) const noexcept {
        return m_window && glfwGetMouseButton(m_window, button) == GLFW_PRESS;
    }

    void ArcWindow::GetMouseDelta(float& outDeltaX, float& outDeltaY) const noexcept {
        outDeltaX = m_mouseDeltaX;
        outDeltaY = m_mouseDeltaY;
    }

    void ArcWindow::SetCursorLocked(bool locked) noexcept {
        if (!m_window || m_cursorLocked == locked) {
            return;
        }

        m_cursorLocked = locked;
        glfwSetInputMode(m_window, GLFW_CURSOR, locked ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
        m_firstMouse = true;
    }

    bool ArcWindow::ShouldClose() const noexcept {
        return m_window ? glfwWindowShouldClose(m_window) != 0 : true;
    }

    void* ArcWindow::GetNativeHandle() const noexcept {
#ifdef _WIN32
        return m_window ? static_cast<void*>(glfwGetWin32Window(m_window)) : nullptr;
#else
        return nullptr;
#endif
    }

    bool ArcWindow::ConsumeResize() noexcept {
        const bool wasResized = m_resized;
        m_resized = false;
        return wasResized;
    }

    void ArcWindow::FramebufferSizeCallback(GLFWwindow* handle, int width, int height) {
        auto* window = static_cast<ArcWindow*>(glfwGetWindowUserPointer(handle));
        if (window && width > 0 && height > 0) {
            window->m_width = static_cast<uint32_t>(width);
            window->m_height = static_cast<uint32_t>(height);
            window->m_resized = true;
        }
    }

}