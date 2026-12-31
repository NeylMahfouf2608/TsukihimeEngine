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

        void PollEvents();
        [[nodiscard]] bool ShouldClose() const noexcept;

        [[nodiscard]] void* GetNativeHandle() const noexcept;
        [[nodiscard]] uint32_t GetWidth() const noexcept { return m_width; }
        [[nodiscard]] uint32_t GetHeight() const noexcept { return m_height; }
        [[nodiscard]] bool ConsumeResize() noexcept;
        [[nodiscard]] bool IsKeyDown(int key) const noexcept;
        [[nodiscard]] bool IsMouseButtonDown(int button) const noexcept;
        [[nodiscard]] void GetMouseDelta(float& outDeltaX, float& outDeltaY) const noexcept;
        void SetCursorLocked(bool locked) noexcept;

    private:
        static void FramebufferSizeCallback(GLFWwindow* handle, int width, int height);
        double m_lastMouseX{0.0};
        double m_lastMouseY{0.0};
        float m_mouseDeltaX{0.0f};
        float m_mouseDeltaY{0.0f};
        bool m_firstMouse{true};
        bool m_cursorLocked{false};

        GLFWwindow* m_window{nullptr};
        uint32_t m_width{0};
        uint32_t m_height{0};
        bool m_resized{false};
    };

} // namespace Arcueid::Platform