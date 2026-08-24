#pragma once
#include "input/input.h"

#include <string_view>
struct GLFWwindow;

struct Window {
   private:
    GLFWwindow* m_handle = nullptr;
    InputSystem* m_inputSystem = nullptr;

   public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    auto operator=(const Window&) -> Window& = delete;
    Window(Window&&) = delete;
    auto operator=(Window&&) -> Window& = delete;

    [[nodiscard]] auto initialize(int width, int height, std::string_view title) -> bool;
    auto pollEvents() -> void;
    [[nodiscard]] auto shouldClose() const -> bool;
    auto shutdown() -> void;

    auto setInputSystem(InputSystem* inputSystem) -> void {
        m_inputSystem = inputSystem;
    }
    [[nodiscard]] auto getInputSystem() const -> InputSystem* {
        return m_inputSystem;
    }
    [[nodiscard]] auto getNativeHandle() const -> GLFWwindow* {
        return m_handle;
    }
};
