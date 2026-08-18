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

    auto initialize(int width, int height, std::string_view title) -> void;
    auto pollEvents() -> void;
    [[nodiscard]] auto shouldClose() const -> bool;
    auto shutdown() -> void;
    auto setInputSystem(InputSystem* inputSystem) -> void {
        m_inputSystem = inputSystem;
    }

    [[nodiscard]] auto getNativeHandle() const -> GLFWwindow* {
        return m_handle;
    }
};
