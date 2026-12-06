#pragma once

#include <cstdint>
#include <string_view>

struct GLFWwindow;

namespace Arcueid::Platform {

    struct WindowDesc {
        uint32_t width = 1280;
        uint32_t height = 720;
        std::string_view title = "Tsukihime Engine";
    };

    class ArcWindow {
    public:
        ArcWindow() = default;
        ~ArcWindow();

        ArcWindow(const ArcWindow&) = delete;
        ArcWindow& operator=(const ArcWindow&) = delete;

        void Initialize(const WindowDesc& desc = {});
        void Shutdown() noexcept;

        void PollEvents() const noexcept;
        [[nodiscard]] bool ShouldClose() const noexcept;

        [[nodiscard]] void* GetNativeHandle() const noexcept;
        [[nodiscard]] uint32_t GetWidth() const noexcept { return m_width; }
        [[nodiscard]] uint32_t GetHeight() const noexcept { return m_height; }
        [[nodiscard]] bool ConsumeResize() noexcept;

    private:
        static void FramebufferSizeCallback(GLFWwindow* handle, int width, int height);

        GLFWwindow* m_window{ nullptr };
        uint32_t m_width{ 0 };
        uint32_t m_height{ 0 };
        bool m_resized{ false };
    };

}