#pragma once
#include <chrono>

#include "input/input.h"

#include <filesystem>
#include <string>

struct KeybindFile {
    std::string move_forward = "W";
    std::string move_back = "S";
    std::string move_left = "A";
    std::string move_right = "D";
    std::string move_up = "Space";
    std::string move_down = "LeftShift";
    std::string toggle_mouse = "Tab";
    std::string exit = "Escape";
    std::string reset = "R";
    std::string reload = "F5";
    std::string primary = "MouseLeft";
    std::string secondary = "MouseRight";
};

class KeybindManager {
   public:
    auto load(const std::string& path) -> bool;
    [[nodiscard]] auto save(const std::string& path) const -> bool;
    auto checkHotReload() -> void;
    auto setPath(const std::string& p) -> void {
        m_path = p;
    }

    [[nodiscard]] auto isDown(const InputSystem& in, int code) const -> bool {
        return in.isKeyDown(code);
    }
    [[nodiscard]] auto isJustPressed(const InputSystem& in, int code) const -> bool {
        return in.isJustPressed(code);
    }

    [[nodiscard]] auto moveForward() const -> int {
        return m_moveForward;
    }
    [[nodiscard]] auto moveBack() const -> int {
        return m_moveBack;
    }
    [[nodiscard]] auto moveLeft() const -> int {
        return m_moveLeft;
    }
    [[nodiscard]] auto moveRight() const -> int {
        return m_moveRight;
    }
    [[nodiscard]] auto moveUp() const -> int {
        return m_moveUp;
    }
    [[nodiscard]] auto moveDown() const -> int {
        return m_moveDown;
    }
    [[nodiscard]] auto toggleMouse() const -> int {
        return m_toggleMouse;
    }
    [[nodiscard]] auto exitKey() const -> int {
        return m_exit;
    }
    [[nodiscard]] auto resetKey() const -> int {
        return m_reset;
    }
    [[nodiscard]] auto reloadKey() const -> int {
        return m_reload;
    }
    [[nodiscard]] auto primaryKey() const -> int {
        return m_primary;
    }
    [[nodiscard]] auto secondaryKey() const -> int {
        return m_secondary;
    }

    [[nodiscard]] auto moveForward(const InputSystem& i) const -> bool {
        return i.isKeyDown(m_moveForward);
    }
    [[nodiscard]] auto moveBack(const InputSystem& i) const -> bool {
        return i.isKeyDown(m_moveBack);
    }
    [[nodiscard]] auto moveLeft(const InputSystem& i) const -> bool {
        return i.isKeyDown(m_moveLeft);
    }
    [[nodiscard]] auto moveRight(const InputSystem& i) const -> bool {
        return i.isKeyDown(m_moveRight);
    }
    [[nodiscard]] auto moveUp(const InputSystem& i) const -> bool {
        return i.isKeyDown(m_moveUp);
    }
    [[nodiscard]] auto moveDown(const InputSystem& i) const -> bool {
        return i.isKeyDown(m_moveDown);
    }
    [[nodiscard]] auto toggleMouseJust(const InputSystem& i) const -> bool {
        return i.isJustPressed(m_toggleMouse);
    }
    [[nodiscard]] auto exitJust(const InputSystem& i) const -> bool {
        return i.isJustPressed(m_exit);
    }
    [[nodiscard]] auto resetJust(const InputSystem& i) const -> bool {
        return i.isJustPressed(m_reset);
    }
    [[nodiscard]] auto reloadJust(const InputSystem& i) const -> bool {
        return i.isJustPressed(m_reload);
    }
    [[nodiscard]] auto primaryJust(const InputSystem& i) const -> bool {
        return i.isJustPressed(m_primary);
    }
    [[nodiscard]] auto secondaryJust(const InputSystem& i) const -> bool {
        return i.isJustPressed(m_secondary);
    }

   private:
    auto rebuild() -> void;
    static auto nameToCode(const std::string& name) -> int;
    static auto codeToName(int code) -> std::string;
    KeybindFile m_file;
    std::string m_path;
    std::filesystem::file_time_type m_lastWrite{};
    std::chrono::steady_clock::time_point m_lastCheck{};
    int m_moveForward{87};
    int m_moveBack{83};
    int m_moveLeft{65};
    int m_moveRight{68};
    int m_moveUp{32};
    int m_moveDown{340};
    int m_toggleMouse{258};
    int m_exit{256};
    int m_reset{82};
    int m_reload{296};
    int m_primary{0};
    int m_secondary{1};
};
