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

    void ArcWindow::PollEvents() const noexcept {
        glfwPollEvents();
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