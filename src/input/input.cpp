#include "input.h"

InputSystem::InputSystem() {
    // reserve capacity upfront to prevent mid game memory allocations
    m_eventQueue.reserve(128);
}

auto InputSystem::beginFrame() -> void {
    // only mouse deltas need this treatment
    m_mouseDeltaX = 0.0;
    m_mouseDeltaY = 0.0;
}

auto InputSystem::pushKeyEvent(int key, int action) -> void {
    if (key < 0 || key >= 512) {
        return;
    }

    m_eventQueue.push_back({.code = key, .action = static_cast<KeyStateAction>(action)});
}

auto InputSystem::pushMousePositionEvent(double x, double y) -> void {
    if (m_firstMouseInput) {
        m_mouseX = x;
        m_mouseY = y;
        m_firstMouseInput = false;
    }

    m_mouseDeltaX = x - m_mouseX;
    m_mouseDeltaY = y - m_mouseY;
    m_mouseX = x;
    m_mouseY = y;
}

auto InputSystem::update() -> void {
    m_previousKeyStates = m_currentKeyStates;

    for (const auto& event : m_eventQueue) {
        if (event.action == KeyStateAction::PRESS) {
            m_currentKeyStates[static_cast<size_t>(event.code)] = true;
        } else if (event.action == KeyStateAction::RELEASE) {
            m_currentKeyStates[static_cast<size_t>(event.code)] = false;
        }
    }

    m_eventQueue.clear();
}
