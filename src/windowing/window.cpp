#include "window.h"

#include "input/input.h"

#include <GLFW/glfw3.h>
#include <print>
#include <string>

namespace {

void glfwErrorCallback(int error, const char* description) {
    std::println(stderr, "[GLFW Error] ({}): {}", error, description);
}

void keyCallback(GLFWwindow* handle, int key, [[maybe_unused]] int scancode, int action, [[maybe_unused]] int mods) {
    if (key == GLFW_KEY_UNKNOWN) {
        return;
    }
    auto* window = static_cast<Window*>(glfwGetWindowUserPointer(handle));
    if (!window) {
        return;
    }
    if (auto* input = window->getInputSystem()) {
        input->pushKeyEvent(key, action);
    }
}

void cursorPosCallback(GLFWwindow* handle, double x, double y) {
    auto* window = static_cast<Window*>(glfwGetWindowUserPointer(handle));
    if (!window) {
        return;
    }
    if (auto* input = window->getInputSystem()) {
        input->pushMousePositionEvent(x, y);
    }
}

void mouseButtonCallback(GLFWwindow* handle, int button, int action, int mods) {
    auto* window = static_cast<Window*>(glfwGetWindowUserPointer(handle));
    if (!window) {
        return;
    }
    if (auto* input = window->getInputSystem()) {
        input->pushKeyEvent(button, action);
    }
}

}  // namespace

Window::~Window() {
    shutdown();
}

auto Window::initialize(int width, int height, std::string_view title) -> bool {
    static bool glfwInitialized = false;
    if (!glfwInitialized) {
        glfwSetErrorCallback(glfwErrorCallback);
        if (!glfwInit()) {
            std::println(stderr, "Onora: GLFW initialization failed");
            return false;
        }
        glfwInitialized = true;
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

    const std::string TITLE_STR{title};
    m_handle = glfwCreateWindow(width, height, TITLE_STR.c_str(), nullptr, nullptr);
    if (!m_handle) {
        std::println(stderr, "Onora: window creation failed");
        return false;
    }

    glfwSetWindowUserPointer(m_handle, this);
    glfwSetKeyCallback(m_handle, keyCallback);
    glfwSetCursorPosCallback(m_handle, cursorPosCallback);
    glfwSetMouseButtonCallback(m_handle, mouseButtonCallback);

    return true;
}

auto Window::pollEvents() -> void {
    if (m_inputSystem) {
        m_inputSystem->beginFrame();
    }
    glfwPollEvents();
}

auto Window::shouldClose() const -> bool {
    return glfwWindowShouldClose(m_handle);
}

auto Window::shutdown() -> void {
    if (m_handle) {
        glfwDestroyWindow(m_handle);
        m_handle = nullptr;
    }
    static bool sTerminated = false;
    if (!sTerminated) {
        sTerminated = true;
        glfwTerminate();
    }
}
