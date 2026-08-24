#pragma once
#include <cstdint>

#include <array>
#include <vector>

enum class KeyStateAction : uint8_t { RELEASE = 0, PRESS = 1, REPEAT = 2 };

struct RawInputEvent {
    int code;
    KeyStateAction action;
};

struct InputSystem {
   private:
    // retains its heap capacity across frames
    std::vector<RawInputEvent> m_eventQueue;

    // bitwise arrays
    std::array<bool, 512> m_currentKeyStates{};
    std::array<bool, 512> m_previousKeyStates{};

    double m_mouseX = 0.0;
    double m_mouseY = 0.0;
    double m_mouseDeltaX = 0.0;
    double m_mouseDeltaY = 0.0;
    bool m_firstMouseInput = true;

   public:
    InputSystem();
    ~InputSystem() = default;

    InputSystem(const InputSystem&) = delete;
    auto operator=(const InputSystem&) -> InputSystem& = delete;

    auto pushKeyEvent(int key, int action) -> void;
    auto pushMousePositionEvent(double x, double y) -> void;

    auto update() -> void;
    auto beginFrame() -> void;

    [[nodiscard]] inline auto isKeyDown(int key) const -> bool {
        return m_currentKeyStates[static_cast<size_t>(key)];
    }

    [[nodiscard]] inline auto isJustPressed(int key) const -> bool {
        return m_currentKeyStates[static_cast<size_t>(key)] && !m_previousKeyStates[static_cast<size_t>(key)];
    }

    [[nodiscard]] inline auto isJustReleased(int key) const -> bool {
        return !m_currentKeyStates[static_cast<size_t>(key)] && m_previousKeyStates[static_cast<size_t>(key)];
    }

    auto getMousePosition(double& x, double& y) const -> void {
        x = m_mouseX;
        y = m_mouseY;
    }
    auto getMouseDelta(double& dx, double& dy) const -> void {
        dx = m_mouseDeltaX;
        dy = m_mouseDeltaY;
    }
};
