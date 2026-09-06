#include "keybinds.h"

#include <cctype>

#include <GLFW/glfw3.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <glaze/glaze.hpp>
#include <print>
#include <sstream>
#include <unordered_map>

template <>
struct glz::meta<KeybindFile> {
    using T = KeybindFile;
    static constexpr auto value = glz::object(  // NOLINT(readability-identifier-naming)
        "move_forward", &T::move_forward, "move_back", &T::move_back, "move_left", &T::move_left, "move_right",
        &T::move_right, "move_up", &T::move_up, "move_down", &T::move_down, "toggle_mouse", &T::toggle_mouse, "exit",
        &T::exit, "reset", &T::reset, "reload", &T::reload, "primary", &T::primary, "secondary", &T::secondary);
};

static auto lowerStr(std::string s) -> std::string {
    for (auto& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

auto KeybindManager::nameToCode(const std::string& name) -> int {
    static const std::unordered_map<std::string, int> map = {
        // NOLINT(readability-identifier-naming)
        {"a", GLFW_KEY_A},
        {"b", GLFW_KEY_B},
        {"c", GLFW_KEY_C},
        {"d", GLFW_KEY_D},
        {"e", GLFW_KEY_E},
        {"f", GLFW_KEY_F},
        {"g", GLFW_KEY_G},
        {"h", GLFW_KEY_H},
        {"i", GLFW_KEY_I},
        {"j", GLFW_KEY_J},
        {"k", GLFW_KEY_K},
        {"l", GLFW_KEY_L},
        {"m", GLFW_KEY_M},
        {"n", GLFW_KEY_N},
        {"o", GLFW_KEY_O},
        {"p", GLFW_KEY_P},
        {"q", GLFW_KEY_Q},
        {"r", GLFW_KEY_R},
        {"s", GLFW_KEY_S},
        {"t", GLFW_KEY_T},
        {"u", GLFW_KEY_U},
        {"v", GLFW_KEY_V},
        {"w", GLFW_KEY_W},
        {"x", GLFW_KEY_X},
        {"y", GLFW_KEY_Y},
        {"z", GLFW_KEY_Z},
        {"0", GLFW_KEY_0},
        {"1", GLFW_KEY_1},
        {"2", GLFW_KEY_2},
        {"3", GLFW_KEY_3},
        {"4", GLFW_KEY_4},
        {"5", GLFW_KEY_5},
        {"6", GLFW_KEY_6},
        {"7", GLFW_KEY_7},
        {"8", GLFW_KEY_8},
        {"9", GLFW_KEY_9},
        {"space", GLFW_KEY_SPACE},
        {"escape", GLFW_KEY_ESCAPE},
        {"esc", GLFW_KEY_ESCAPE},
        {"enter", GLFW_KEY_ENTER},
        {"tab", GLFW_KEY_TAB},
        {"backspace", GLFW_KEY_BACKSPACE},
        {"leftshift", GLFW_KEY_LEFT_SHIFT},
        {"rightshift", GLFW_KEY_RIGHT_SHIFT},
        {"left_shift", GLFW_KEY_LEFT_SHIFT},
        {"right_shift", GLFW_KEY_RIGHT_SHIFT},
        {"shift", GLFW_KEY_LEFT_SHIFT},
        {"leftctrl", GLFW_KEY_LEFT_CONTROL},
        {"rightctrl", GLFW_KEY_RIGHT_CONTROL},
        {"left_control", GLFW_KEY_LEFT_CONTROL},
        {"right_control", GLFW_KEY_RIGHT_CONTROL},
        {"ctrl", GLFW_KEY_LEFT_CONTROL},
        {"control", GLFW_KEY_LEFT_CONTROL},
        {"leftalt", GLFW_KEY_LEFT_ALT},
        {"rightalt", GLFW_KEY_RIGHT_ALT},
        {"left_alt", GLFW_KEY_LEFT_ALT},
        {"right_alt", GLFW_KEY_RIGHT_ALT},
        {"alt", GLFW_KEY_LEFT_ALT},
        {"f1", GLFW_KEY_F1},
        {"f2", GLFW_KEY_F2},
        {"f3", GLFW_KEY_F3},
        {"f4", GLFW_KEY_F4},
        {"f5", GLFW_KEY_F5},
        {"f6", GLFW_KEY_F6},
        {"f7", GLFW_KEY_F7},
        {"f8", GLFW_KEY_F8},
        {"f9", GLFW_KEY_F9},
        {"f10", GLFW_KEY_F10},
        {"f11", GLFW_KEY_F11},
        {"f12", GLFW_KEY_F12},
        {"mouseleft", 0},
        {"mouse_left", 0},
        {"leftmouse", 0},
        {"m1", 0},
        {"primary", 0},
        {"mouseright", 1},
        {"mouse_right", 1},
        {"rightmouse", 1},
        {"m2", 1},
        {"secondary", 1},
        {"mousemiddle", 2},
        {"mouse_middle", 2},
        {"middle", 2},
        {"m3", 2},
        {"mouse4", 3},
        {"mouse5", 4},
    };
    auto it = map.find(lowerStr(name));
    if (it != map.end()) {
        return it->second;
    }
    if (name.size() == 1) {
        char c = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        if (c >= 'A' && c <= 'Z') {
            return GLFW_KEY_A + (c - 'A');
        }
        if (c >= '0' && c <= '9') {
            return GLFW_KEY_0 + (c - '0');
        }
    }
    return GLFW_KEY_UNKNOWN;
}

auto KeybindManager::rebuild() -> void {
    m_moveForward = nameToCode(m_file.move_forward);
    m_moveBack = nameToCode(m_file.move_back);
    m_moveLeft = nameToCode(m_file.move_left);
    m_moveRight = nameToCode(m_file.move_right);
    m_moveUp = nameToCode(m_file.move_up);
    m_moveDown = nameToCode(m_file.move_down);
    m_toggleMouse = nameToCode(m_file.toggle_mouse);
    m_exit = nameToCode(m_file.exit);
    m_reset = nameToCode(m_file.reset);
    m_reload = nameToCode(m_file.reload);
    m_primary = nameToCode(m_file.primary);
    m_secondary = nameToCode(m_file.secondary);
}

auto KeybindManager::load(const std::string& path) -> bool {
    m_path = path;
    std::ifstream f(path);
    if (!f) {
        KeybindFile def;
        m_file = def;
        rebuild();
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        (void)save(path);
        try {
            m_lastWrite = std::filesystem::last_write_time(path);
        } catch (...) {  // NOLINT(bugprone-empty-catch)
        }
        m_lastCheck = std::chrono::steady_clock::now();
        std::println("Keybinds: created default {}", path);
        return true;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string json = ss.str();
    KeybindFile parsed;
    auto ec = glz::read_json(parsed, json);
    if (ec) {
        std::println(stderr, "Keybinds: parse failed {}: {}", path, glz::format_error(ec, json));
        m_file = KeybindFile{};
        rebuild();
        try {
            m_lastWrite = std::filesystem::last_write_time(path);
        } catch (...) {  // NOLINT(bugprone-empty-catch)
        }
        m_lastCheck = std::chrono::steady_clock::now();
        return false;
    }
    m_file = parsed;
    rebuild();
    try {
        m_lastWrite = std::filesystem::last_write_time(path);
    } catch (...) {  // NOLINT(bugprone-empty-catch)
    }
    m_lastCheck = std::chrono::steady_clock::now();
    std::println("Keybinds: loaded {}", path);
    return true;
}

auto KeybindManager::save(const std::string& path) const -> bool {
    auto json = glz::write_json(m_file);
    if (!json) {
        return false;
    }
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream f(path);
    if (!f) {
        return false;
    }
    f << json.value();
    return true;
}

auto KeybindManager::checkHotReload() -> void {
    if (m_path.empty()) {
        return;
    }
    auto now = std::chrono::steady_clock::now();
    if (now - m_lastCheck < std::chrono::milliseconds(500)) {
        return;
    }
    m_lastCheck = now;
    try {
        auto t = std::filesystem::last_write_time(m_path);
        if (t != m_lastWrite) {
            m_lastWrite = t;
            std::ifstream f(m_path);
            if (!f) {
                return;
            }
            std::stringstream ss;
            ss << f.rdbuf();
            std::string json = ss.str();
            KeybindFile parsed;
            auto ec = glz::read_json(parsed, json);
            if (ec) {
                std::println(stderr, "Keybinds: hot reload parse failed: {}", glz::format_error(ec, json));
                return;
            }
            m_file = parsed;
            rebuild();
            std::println("Keybinds: hot reloaded {}", m_path);
        }
    } catch (...) {  // NOLINT(bugprone-empty-catch)
    }
}
