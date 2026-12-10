#include "runtime/input.hpp"

#include <cctype>

#include <GLFW/glfw3.h>
#include <algorithm>
#include <format>
#include <fstream>
#include <simdjson.h>
#include <unordered_map>
#include <utility>

namespace onora {

namespace {

auto scrollRegistry() -> std::unordered_map<GLFWwindow*, std::pair<Input*, GLFWscrollfun>>& {
    static std::unordered_map<GLFWwindow*, std::pair<Input*, GLFWscrollfun>> reg;
    return reg;
}

void onoraScrollCallback(GLFWwindow* window, const double xOffset, const double yOffset) {
    auto& reg = scrollRegistry();
    if (const auto it = reg.find(window); it != reg.end()) {
        if (it->second.first != nullptr) {
            it->second.first->onScrollEvent(static_cast<float>(xOffset), static_cast<float>(yOffset));
        }
        if (it->second.second != nullptr) {
            it->second.second(window, xOffset, yOffset);
        }
    }
}

struct KeyNameEntry {
    int code;
    std::string_view name;
};

constexpr std::array<KeyNameEntry, 58> kNamedKeys{{
    {GLFW_KEY_SPACE, "Space"},
    {GLFW_KEY_APOSTROPHE, "Apostrophe"},
    {GLFW_KEY_COMMA, "Comma"},
    {GLFW_KEY_MINUS, "Minus"},
    {GLFW_KEY_PERIOD, "Period"},
    {GLFW_KEY_SLASH, "Slash"},
    {GLFW_KEY_SEMICOLON, "Semicolon"},
    {GLFW_KEY_EQUAL, "Equal"},
    {GLFW_KEY_LEFT_BRACKET, "LeftBracket"},
    {GLFW_KEY_BACKSLASH, "Backslash"},
    {GLFW_KEY_RIGHT_BRACKET, "RightBracket"},
    {GLFW_KEY_GRAVE_ACCENT, "Grave"},
    {GLFW_KEY_ESCAPE, "Escape"},
    {GLFW_KEY_ENTER, "Enter"},
    {GLFW_KEY_TAB, "Tab"},
    {GLFW_KEY_BACKSPACE, "Backspace"},
    {GLFW_KEY_INSERT, "Insert"},
    {GLFW_KEY_DELETE, "Delete"},
    {GLFW_KEY_RIGHT, "Right"},
    {GLFW_KEY_LEFT, "Left"},
    {GLFW_KEY_DOWN, "Down"},
    {GLFW_KEY_UP, "Up"},
    {GLFW_KEY_PAGE_UP, "PageUp"},
    {GLFW_KEY_PAGE_DOWN, "PageDown"},
    {GLFW_KEY_HOME, "Home"},
    {GLFW_KEY_END, "End"},
    {GLFW_KEY_CAPS_LOCK, "CapsLock"},
    {GLFW_KEY_F1, "F1"},
    {GLFW_KEY_F2, "F2"},
    {GLFW_KEY_F3, "F3"},
    {GLFW_KEY_F4, "F4"},
    {GLFW_KEY_F5, "F5"},
    {GLFW_KEY_F6, "F6"},
    {GLFW_KEY_F7, "F7"},
    {GLFW_KEY_F8, "F8"},
    {GLFW_KEY_F9, "F9"},
    {GLFW_KEY_F10, "F10"},
    {GLFW_KEY_F11, "F11"},
    {GLFW_KEY_F12, "F12"},
    {GLFW_KEY_LEFT_SHIFT, "LeftShift"},
    {GLFW_KEY_LEFT_CONTROL, "LeftCtrl"},
    {GLFW_KEY_LEFT_ALT, "LeftAlt"},
    {GLFW_KEY_LEFT_SUPER, "LeftSuper"},
    {GLFW_KEY_RIGHT_SHIFT, "RightShift"},
    {GLFW_KEY_RIGHT_CONTROL, "RightCtrl"},
    {GLFW_KEY_RIGHT_ALT, "RightAlt"},
    {GLFW_KEY_RIGHT_SUPER, "RightSuper"},
    {GLFW_KEY_0, "0"},
    {GLFW_KEY_1, "1"},
    {GLFW_KEY_2, "2"},
    {GLFW_KEY_3, "3"},
    {GLFW_KEY_4, "4"},
    {GLFW_KEY_5, "5"},
    {GLFW_KEY_6, "6"},
    {GLFW_KEY_7, "7"},
    {GLFW_KEY_8, "8"},
    {GLFW_KEY_9, "9"},
    {GLFW_KEY_KP_ENTER, "KeypadEnter"},
}};

auto iequals(const std::string_view a, const std::string_view b) -> bool {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

auto readString(simdjson::simdjson_result<simdjson::dom::element> res, std::string fallback) -> std::string {
    std::string_view sv;
    if (res.get(sv) == simdjson::SUCCESS) {
        return std::string{sv};
    }
    return fallback;
}

auto readBool(simdjson::simdjson_result<simdjson::dom::element> res, const bool fallback) -> bool {
    bool b = false;
    if (res.get(b) == simdjson::SUCCESS) {
        return b;
    }
    return fallback;
}

auto readInt(simdjson::simdjson_result<simdjson::dom::element> res, const int fallback) -> int {
    int64_t v = 0;
    if (res.get(v) == simdjson::SUCCESS) {
        return static_cast<int>(v);
    }
    return fallback;
}

auto readFloat(simdjson::simdjson_result<simdjson::dom::element> res, const float fallback) -> float {
    double d = 0.0;
    if (res.get(d) == simdjson::SUCCESS) {
        return static_cast<float>(d);
    }
    return fallback;
}

auto escapeJson(const std::string_view s) -> std::string {
    std::string out;
    out.reserve(s.size());
    for (const char ch : s) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

auto isModifierKey(const int key) -> bool {
    return key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT || key == GLFW_KEY_LEFT_CONTROL ||
           key == GLFW_KEY_RIGHT_CONTROL || key == GLFW_KEY_LEFT_ALT || key == GLFW_KEY_RIGHT_ALT;
}

}  // namespace

void Input::setCursorLocked(const bool locked) {
    if (cursorLocked_ == locked) {
        return;
    }
    cursorLocked_ = locked;
    firstMouse_ = true;
    if (attachedWindow_ != nullptr) {
        glfwSetInputMode(attachedWindow_, GLFW_CURSOR, cursorLocked_ ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    }
}

void Input::attachWindow(GLFWwindow* window) {
    if (window == nullptr || attachedWindow_ == window) {
        return;
    }
    attachedWindow_ = window;
    glfwSetInputMode(attachedWindow_, GLFW_CURSOR, cursorLocked_ ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    auto& reg = scrollRegistry();
    GLFWscrollfun prev = glfwSetScrollCallback(window, onoraScrollCallback);
    if (prev == onoraScrollCallback) {
        prev = nullptr;
    }
    reg[window] = {this, prev};
}

void Input::onScrollEvent(const float xOffset, const float yOffset) {
    pendingScroll_.x += xOffset;
    pendingScroll_.y += yOffset;
}

void Input::beginFrame(GLFWwindow* window, float dt) {
    if (window != nullptr && attachedWindow_ != window) {
        attachWindow(window);
    }

    if (dt < 0.0F) {
        const double now = glfwGetTime();
        if (lastFrameTime_ < 0.0) {
            dt = 1.0F / 60.0F;
        } else {
            dt = std::clamp(static_cast<float>(now - lastFrameTime_), 0.0F, 0.25F);
        }
        lastFrameTime_ = now;
    }

    prevKeys_ = currKeys_;
    prevMouse_ = currMouse_;
    prevMousePos_ = mousePos_;
    scrollDelta_ = enabled_ ? pendingScroll_ : glm::vec2{0.0F, 0.0F};
    pendingScroll_ = {0.0F, 0.0F};

    if (window == nullptr || !enabled_) {
        currKeys_.fill(0);
        currMouse_.fill(0);
        mouseDelta_ = {0.0F, 0.0F};
        firstMouse_ = true;
    } else {
        for (size_t k = 0; k < kMaxKeys; ++k) {
            currKeys_[k] = glfwGetKey(window, static_cast<int>(k)) == GLFW_PRESS ? 1U : 0U;
        }
        for (size_t b = 0; b < kMaxMouseButtons; ++b) {
            currMouse_[b] = glfwGetMouseButton(window, static_cast<int>(b)) == GLFW_PRESS ? 1U : 0U;
        }

        double mx = 0.0;
        double my = 0.0;
        glfwGetCursorPos(window, &mx, &my);
        mousePos_ = {static_cast<float>(mx), static_cast<float>(my)};
        if (firstMouse_) {
            prevMousePos_ = mousePos_;
            firstMouse_ = false;
        }
        mouseDelta_ = mousePos_ - prevMousePos_;
    }

    for (auto& [name, state] : actionStates_) {
        state.prevDown = state.down;
        state.down = false;
        state.timeSinceLastPress = std::min(state.timeSinceLastPress + dt, 1000.0F);
        state.timeSinceBufferedPress = std::min(state.timeSinceBufferedPress + dt, 1000.0F);
    }
    for (auto& [name, val] : axisValues_) {
        val = 0.0F;
    }

    if (!enabled_) {
        for (auto& [name, state] : actionStates_) {
            state.holdTime = 0.0F;
        }
        return;
    }

    std::array<uint8_t, kMaxKeys> consumedKeys{};
    std::array<uint8_t, kMaxMouseButtons> consumedMouse{};
    std::unordered_map<std::string, bool> resolvedActions;
    std::unordered_map<std::string, bool> resolvedAxes;

    for (const size_t ctxIdx : sortedContextIndices()) {
        const InputContext& ctx = contexts_[ctxIdx];
        if (!ctx.enabled) {
            continue;
        }

        for (const auto& [actionName, binding] : ctx.actions) {
            if (resolvedActions.contains(actionName)) {
                continue;
            }
            bool active = false;
            for (const KeyChord& chord : binding.chords) {
                if (isChordDown(chord, consumedKeys, consumedMouse)) {
                    active = true;
                    break;
                }
            }
            actionStates_[actionName].down = active;
            resolvedActions[actionName] = true;
        }

        for (const auto& [axisName, bindings] : ctx.axes) {
            if (resolvedAxes.contains(axisName)) {
                continue;
            }
            float total = 0.0F;
            for (const AxisBinding& b : bindings) {
                const bool posFree = b.positiveKey >= 0 && static_cast<size_t>(b.positiveKey) < kMaxKeys &&
                                     consumedKeys[static_cast<size_t>(b.positiveKey)] == 0;
                const bool negFree = b.negativeKey >= 0 && static_cast<size_t>(b.negativeKey) < kMaxKeys &&
                                     consumedKeys[static_cast<size_t>(b.negativeKey)] == 0;
                if (posFree && isKeyDown(b.positiveKey)) {
                    total += b.scale;
                }
                if (negFree && isKeyDown(b.negativeKey)) {
                    total -= b.scale;
                }
            }
            axisValues_[axisName] = std::clamp(total, -1.0F, 1.0F);
            resolvedAxes[axisName] = true;
        }

        if (ctx.consumeInputs) {
            for (const auto& [actionName, binding] : ctx.actions) {
                for (const KeyChord& chord : binding.chords) {
                    if (chord.device == InputDevice::Keyboard && chord.code >= 0 &&
                        static_cast<size_t>(chord.code) < kMaxKeys) {
                        consumedKeys[static_cast<size_t>(chord.code)] = 1U;
                    } else if (chord.device == InputDevice::MouseButton && chord.code >= 0 &&
                               static_cast<size_t>(chord.code) < kMaxMouseButtons) {
                        consumedMouse[static_cast<size_t>(chord.code)] = 1U;
                    }
                }
            }
            for (const auto& [axisName, bindings] : ctx.axes) {
                for (const AxisBinding& b : bindings) {
                    if (b.positiveKey >= 0 && static_cast<size_t>(b.positiveKey) < kMaxKeys) {
                        consumedKeys[static_cast<size_t>(b.positiveKey)] = 1U;
                    }
                    if (b.negativeKey >= 0 && static_cast<size_t>(b.negativeKey) < kMaxKeys) {
                        consumedKeys[static_cast<size_t>(b.negativeKey)] = 1U;
                    }
                }
            }
        }
    }

    for (auto& [name, state] : actionStates_) {
        if (state.down) {
            state.holdTime += dt;
            if (!state.prevDown) {
                state.lastPressInterval = state.timeSinceLastPress;
                state.timeSinceLastPress = 0.0F;
                state.timeSinceBufferedPress = 0.0F;
            }
        } else {
            state.holdTime = 0.0F;
        }
    }
}

void Input::setEnabled(const bool enabled) {
    if (enabled_ == enabled) {
        return;
    }
    enabled_ = enabled;
    if (!enabled_) {
        currKeys_.fill(0);
        prevKeys_.fill(0);
        currMouse_.fill(0);
        prevMouse_.fill(0);
        mouseDelta_ = {0.0F, 0.0F};
        scrollDelta_ = {0.0F, 0.0F};
        pendingScroll_ = {0.0F, 0.0F};
        firstMouse_ = true;
        for (auto& [name, state] : actionStates_) {
            state = {};
        }
        for (auto& [name, val] : axisValues_) {
            val = 0.0F;
        }
    }
}

auto Input::isKeyDown(const int key) const -> bool {
    if (!enabled_ || key < 0 || static_cast<size_t>(key) >= kMaxKeys) {
        return false;
    }
    return currKeys_[static_cast<size_t>(key)] != 0;
}

auto Input::isKeyPressed(const int key) const -> bool {
    if (!enabled_ || key < 0 || static_cast<size_t>(key) >= kMaxKeys) {
        return false;
    }
    const size_t idx = static_cast<size_t>(key);
    return currKeys_[idx] != 0 && prevKeys_[idx] == 0;
}

auto Input::isKeyReleased(const int key) const -> bool {
    if (!enabled_ || key < 0 || static_cast<size_t>(key) >= kMaxKeys) {
        return false;
    }
    const size_t idx = static_cast<size_t>(key);
    return currKeys_[idx] == 0 && prevKeys_[idx] != 0;
}

auto Input::isMouseDown(const int button) const -> bool {
    if (!enabled_ || button < 0 || static_cast<size_t>(button) >= kMaxMouseButtons) {
        return false;
    }
    return currMouse_[static_cast<size_t>(button)] != 0;
}

auto Input::isMousePressed(const int button) const -> bool {
    if (!enabled_ || button < 0 || static_cast<size_t>(button) >= kMaxMouseButtons) {
        return false;
    }
    const size_t idx = static_cast<size_t>(button);
    return currMouse_[idx] != 0 && prevMouse_[idx] == 0;
}

auto Input::isMouseReleased(const int button) const -> bool {
    if (!enabled_ || button < 0 || static_cast<size_t>(button) >= kMaxMouseButtons) {
        return false;
    }
    const size_t idx = static_cast<size_t>(button);
    return currMouse_[idx] == 0 && prevMouse_[idx] != 0;
}

auto Input::currentModifiers() const -> uint8_t {
    uint8_t mods = 0;
    if (isKeyDown(GLFW_KEY_LEFT_SHIFT) || isKeyDown(GLFW_KEY_RIGHT_SHIFT)) {
        mods |= static_cast<uint8_t>(KeyModifier::Shift);
    }
    if (isKeyDown(GLFW_KEY_LEFT_CONTROL) || isKeyDown(GLFW_KEY_RIGHT_CONTROL)) {
        mods |= static_cast<uint8_t>(KeyModifier::Ctrl);
    }
    if (isKeyDown(GLFW_KEY_LEFT_ALT) || isKeyDown(GLFW_KEY_RIGHT_ALT)) {
        mods |= static_cast<uint8_t>(KeyModifier::Alt);
    }
    return mods;
}

auto Input::findAnyPressedKey() const -> int {
    for (int k = GLFW_KEY_SPACE; k < static_cast<int>(kMaxKeys); ++k) {
        if (!isModifierKey(k) && isKeyPressed(k)) {
            return k;
        }
    }
    return -1;
}

auto Input::findAnyPressedMouseButton() const -> int {
    for (int b = 0; b < static_cast<int>(kMaxMouseButtons); ++b) {
        if (isMousePressed(b)) {
            return b;
        }
    }
    return -1;
}

auto Input::ensureContext(const std::string_view name) -> InputContext& {
    for (InputContext& ctx : contexts_) {
        if (ctx.name == name) {
            return ctx;
        }
    }
    contexts_.push_back(InputContext{.name = std::string{name}});
    return contexts_.back();
}

auto Input::findContext(const std::string_view name) const -> const InputContext* {
    for (const InputContext& ctx : contexts_) {
        if (ctx.name == name) {
            return &ctx;
        }
    }
    return nullptr;
}

auto Input::sortedContextIndices() const -> std::vector<size_t> {
    std::vector<size_t> indices(contexts_.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        indices[i] = i;
    }
    std::ranges::stable_sort(
        indices, [this](const size_t a, const size_t b) { return contexts_[a].priority > contexts_[b].priority; });
    return indices;
}

auto Input::isChordDown(const KeyChord& chord, const std::array<uint8_t, kMaxKeys>& consumedKeys,
                        const std::array<uint8_t, kMaxMouseButtons>& consumedMouse) const -> bool {
    if (chord.modifiers != 0) {
        const uint8_t activeMods = currentModifiers();
        if ((activeMods & chord.modifiers) != chord.modifiers) {
            return false;
        }
    }
    if (chord.device == InputDevice::Keyboard) {
        if (chord.code < 0 || static_cast<size_t>(chord.code) >= kMaxKeys) {
            return false;
        }
        if (consumedKeys[static_cast<size_t>(chord.code)] != 0) {
            return false;
        }
        return isKeyDown(chord.code);
    }
    if (chord.code < 0 || static_cast<size_t>(chord.code) >= kMaxMouseButtons) {
        return false;
    }
    if (consumedMouse[static_cast<size_t>(chord.code)] != 0) {
        return false;
    }
    return isMouseDown(chord.code);
}

void Input::setContextEnabled(const std::string_view context, const bool enabled) {
    ensureContext(context).enabled = enabled;
}

auto Input::isContextEnabled(const std::string_view context) const -> bool {
    if (const InputContext* ctx = findContext(context); ctx != nullptr) {
        return ctx->enabled;
    }
    return false;
}

void Input::setContextPriority(const std::string_view context, const int priority) {
    ensureContext(context).priority = priority;
}

void Input::setContextConsumesInput(const std::string_view context, const bool consume) {
    ensureContext(context).consumeInputs = consume;
}

void Input::bindAction(std::string name, const int key, const uint8_t modifiers, const std::string_view context) {
    InputContext& ctx = ensureContext(context);
    actionStates_.try_emplace(name);
    ctx.actions[std::move(name)].chords.push_back(
        KeyChord{.device = InputDevice::Keyboard, .code = key, .modifiers = modifiers});
}

void Input::bindMouseAction(std::string name, const int button, const uint8_t modifiers,
                            const std::string_view context) {
    InputContext& ctx = ensureContext(context);
    actionStates_.try_emplace(name);
    ctx.actions[std::move(name)].chords.push_back(
        KeyChord{.device = InputDevice::MouseButton, .code = button, .modifiers = modifiers});
}

void Input::bindAxis(std::string name, const int negativeKey, const int positiveKey, const float scale,
                     const std::string_view context) {
    InputContext& ctx = ensureContext(context);
    axisValues_.try_emplace(name, 0.0F);
    ctx.axes[std::move(name)].push_back(
        AxisBinding{.negativeKey = negativeKey, .positiveKey = positiveKey, .scale = scale});
}

void Input::unbindAction(const std::string_view name, const std::string_view context) {
    for (InputContext& ctx : contexts_) {
        if (ctx.name == context) {
            ctx.actions.erase(std::string{name});
            return;
        }
    }
}

void Input::rebindAction(const std::string_view name, const size_t slot, const KeyChord chord,
                         const std::string_view context) {
    InputContext& ctx = ensureContext(context);
    std::string key{name};
    actionStates_.try_emplace(key);
    auto& chords = ctx.actions[std::move(key)].chords;
    if (slot < chords.size()) {
        chords[slot] = chord;
    } else {
        chords.push_back(chord);
    }
}

auto Input::findActionConflict(const KeyChord& chord, const std::string_view excludeAction,
                               const std::string_view context) const -> std::string {
    const InputContext* ctx = findContext(context);
    if (ctx == nullptr) {
        return {};
    }
    for (const auto& [actionName, binding] : ctx->actions) {
        if (actionName == excludeAction) {
            continue;
        }
        for (const KeyChord& existing : binding.chords) {
            if (existing == chord) {
                return actionName;
            }
        }
    }
    return {};
}

void Input::clearBindings() {
    contexts_.clear();
    actionStates_.clear();
    axisValues_.clear();
}

auto Input::isActionDown(const std::string_view name) const -> bool {
    if (!enabled_) {
        return false;
    }
    const auto it = actionStates_.find(std::string{name});
    return it != actionStates_.end() && it->second.down;
}

auto Input::isActionPressed(const std::string_view name) const -> bool {
    if (!enabled_) {
        return false;
    }
    const auto it = actionStates_.find(std::string{name});
    return it != actionStates_.end() && it->second.down && !it->second.prevDown;
}

auto Input::isActionReleased(const std::string_view name) const -> bool {
    if (!enabled_) {
        return false;
    }
    const auto it = actionStates_.find(std::string{name});
    return it != actionStates_.end() && !it->second.down && it->second.prevDown;
}

auto Input::isActionHeld(const std::string_view name, const float holdDuration) const -> bool {
    if (!enabled_) {
        return false;
    }
    const auto it = actionStates_.find(std::string{name});
    return it != actionStates_.end() && it->second.down && it->second.holdTime >= holdDuration;
}

auto Input::actionHoldProgress(const std::string_view name, const float holdDuration) const -> float {
    if (!enabled_ || holdDuration <= 0.0F) {
        return 0.0F;
    }
    const auto it = actionStates_.find(std::string{name});
    if (it == actionStates_.end() || !it->second.down) {
        return 0.0F;
    }
    return std::clamp(it->second.holdTime / holdDuration, 0.0F, 1.0F);
}

auto Input::isActionDoubleTapped(const std::string_view name, const float windowSeconds) const -> bool {
    if (!enabled_) {
        return false;
    }
    const auto it = actionStates_.find(std::string{name});
    return it != actionStates_.end() && it->second.down && !it->second.prevDown &&
           it->second.lastPressInterval <= windowSeconds;
}

auto Input::isActionBuffered(const std::string_view name, const float bufferSeconds) const -> bool {
    if (!enabled_) {
        return false;
    }
    const auto it = actionStates_.find(std::string{name});
    return it != actionStates_.end() && it->second.timeSinceBufferedPress <= bufferSeconds;
}

void Input::consumeBufferedAction(const std::string_view name) {
    if (const auto it = actionStates_.find(std::string{name}); it != actionStates_.end()) {
        it->second.timeSinceBufferedPress = 1000.0F;
    }
}

auto Input::axis(const std::string_view name) const -> float {
    if (!enabled_) {
        return 0.0F;
    }
    const auto it = axisValues_.find(std::string{name});
    return it != axisValues_.end() ? it->second : 0.0F;
}

auto Input::axis2D(const std::string_view xName, const std::string_view yName, const bool normalize) const
    -> glm::vec2 {
    glm::vec2 v{axis(xName), axis(yName)};
    if (normalize) {
        const float len = glm::length(v);
        if (len > 1.0F) {
            v /= len;
        }
    }
    return v;
}

auto Input::keyName(const int key) -> std::string {
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
        return std::string{static_cast<char>('A' + (key - GLFW_KEY_A))};
    }
    for (const KeyNameEntry& entry : kNamedKeys) {
        if (entry.code == key) {
            return std::string{entry.name};
        }
    }
    return std::format("Key{}", key);
}

auto Input::keyFromName(const std::string_view name) -> int {
    if (name.size() == 1) {
        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        if (ch >= 'A' && ch <= 'Z') {
            return GLFW_KEY_A + (ch - 'A');
        }
    }
    for (const KeyNameEntry& entry : kNamedKeys) {
        if (iequals(name, entry.name)) {
            return entry.code;
        }
    }
    if (name.starts_with("Key") && name.size() > 3) {
        int code = 0;
        for (const char ch : name.substr(3)) {
            if (ch < '0' || ch > '9') {
                return GLFW_KEY_UNKNOWN;
            }
            code = (code * 10) + (ch - '0');
        }
        return code;
    }
    return GLFW_KEY_UNKNOWN;
}

auto Input::mouseButtonName(const int button) -> std::string {
    switch (button) {
        case GLFW_MOUSE_BUTTON_LEFT:
            return "MouseLeft";
        case GLFW_MOUSE_BUTTON_RIGHT:
            return "MouseRight";
        case GLFW_MOUSE_BUTTON_MIDDLE:
            return "MouseMiddle";
        default:
            return std::format("Mouse{}", button);
    }
}

auto Input::mouseButtonFromName(const std::string_view name) -> int {
    if (iequals(name, "MouseLeft")) {
        return GLFW_MOUSE_BUTTON_LEFT;
    }
    if (iequals(name, "MouseRight")) {
        return GLFW_MOUSE_BUTTON_RIGHT;
    }
    if (iequals(name, "MouseMiddle")) {
        return GLFW_MOUSE_BUTTON_MIDDLE;
    }
    if (name.starts_with("Mouse") && name.size() > 5) {
        int code = 0;
        for (const char ch : name.substr(5)) {
            if (ch < '0' || ch > '9') {
                return -1;
            }
            code = (code * 10) + (ch - '0');
        }
        return code;
    }
    return -1;
}

auto Input::loadConfig(const std::filesystem::path& path) -> std::expected<void, std::string> {
    simdjson::padded_string json;
    if (const auto err = simdjson::padded_string::load(path.string()).get(json); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("cannot read '{}': {}", path.string(), simdjson::error_message(err)));
    }

    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (const auto err = parser.parse(json).get(root); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("invalid JSON in '{}': {}", path.string(), simdjson::error_message(err)));
    }

    clearBindings();

    simdjson::dom::array contextsArr;
    if (root["contexts"].get(contextsArr) != simdjson::SUCCESS) {
        return {};
    }

    for (simdjson::dom::element ctxElem : contextsArr) {
        const std::string ctxName = readString(ctxElem["name"], std::string{kDefaultContext});
        InputContext& ctx = ensureContext(ctxName);
        ctx.priority = readInt(ctxElem["priority"], 0);
        ctx.enabled = readBool(ctxElem["enabled"], true);
        ctx.consumeInputs = readBool(ctxElem["consumeInputs"], true);

        simdjson::dom::object actionsObj;
        if (ctxElem["actions"].get(actionsObj) == simdjson::SUCCESS) {
            for (const auto [actionKey, actionVal] : actionsObj) {
                const std::string actionName{actionKey};
                simdjson::dom::array chordsArr;
                if (actionVal.get(chordsArr) != simdjson::SUCCESS) {
                    continue;
                }
                for (simdjson::dom::element chordElem : chordsArr) {
                    const std::string dev = readString(chordElem["device"], "keyboard");
                    uint8_t mods = 0;
                    simdjson::dom::array modsArr;
                    if (chordElem["modifiers"].get(modsArr) == simdjson::SUCCESS) {
                        for (simdjson::dom::element m : modsArr) {
                            std::string_view mStr;
                            if (m.get(mStr) != simdjson::SUCCESS) {
                                continue;
                            }
                            if (iequals(mStr, "Shift")) {
                                mods |= static_cast<uint8_t>(KeyModifier::Shift);
                            } else if (iequals(mStr, "Ctrl")) {
                                mods |= static_cast<uint8_t>(KeyModifier::Ctrl);
                            } else if (iequals(mStr, "Alt")) {
                                mods |= static_cast<uint8_t>(KeyModifier::Alt);
                            }
                        }
                    }
                    if (iequals(dev, "mouse")) {
                        const int btn = mouseButtonFromName(readString(chordElem["button"], ""));
                        if (btn >= 0) {
                            bindMouseAction(actionName, btn, mods, ctxName);
                        }
                    } else {
                        const int key = keyFromName(readString(chordElem["key"], ""));
                        if (key != GLFW_KEY_UNKNOWN) {
                            bindAction(actionName, key, mods, ctxName);
                        }
                    }
                }
            }
        }

        simdjson::dom::object axesObj;
        if (ctxElem["axes"].get(axesObj) == simdjson::SUCCESS) {
            for (const auto [axisKey, axisVal] : axesObj) {
                const std::string axisName{axisKey};
                simdjson::dom::array axisArr;
                if (axisVal.get(axisArr) != simdjson::SUCCESS) {
                    continue;
                }
                for (simdjson::dom::element bElem : axisArr) {
                    const int negKey = keyFromName(readString(bElem["negative"], ""));
                    const int posKey = keyFromName(readString(bElem["positive"], ""));
                    const float scale = readFloat(bElem["scale"], 1.0F);
                    if (negKey != GLFW_KEY_UNKNOWN || posKey != GLFW_KEY_UNKNOWN) {
                        bindAxis(axisName, negKey, posKey, scale, ctxName);
                    }
                }
            }
        }
    }

    return {};
}

auto Input::saveConfig(const std::filesystem::path& path) const -> bool {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path);
    if (!out) {
        return false;
    }

    out << "{\n  \"contexts\": [\n";
    for (size_t ci = 0; ci < contexts_.size(); ++ci) {
        const InputContext& ctx = contexts_[ci];
        out << "    {\n";
        out << std::format("      \"name\": \"{}\",\n", escapeJson(ctx.name));
        out << std::format("      \"priority\": {},\n", ctx.priority);
        out << std::format("      \"enabled\": {},\n", ctx.enabled ? "true" : "false");
        out << std::format("      \"consumeInputs\": {},\n", ctx.consumeInputs ? "true" : "false");

        out << "      \"actions\": {\n";
        size_t ai = 0;
        for (const auto& [actionName, binding] : ctx.actions) {
            out << std::format("        \"{}\": [", escapeJson(actionName));
            for (size_t ki = 0; ki < binding.chords.size(); ++ki) {
                const KeyChord& c = binding.chords[ki];
                if (c.device == InputDevice::MouseButton) {
                    out << std::format("{{ \"device\": \"mouse\", \"button\": \"{}\"",
                                       escapeJson(mouseButtonName(c.code)));
                } else {
                    out << std::format("{{ \"device\": \"keyboard\", \"key\": \"{}\"", escapeJson(keyName(c.code)));
                }
                if (c.modifiers != 0) {
                    out << ", \"modifiers\": [";
                    bool firstMod = true;
                    auto writeMod = [&](const KeyModifier mod, const std::string_view label) {
                        if ((c.modifiers & static_cast<uint8_t>(mod)) != 0) {
                            if (!firstMod) {
                                out << ", ";
                            }
                            out << std::format("\"{}\"", label);
                            firstMod = false;
                        }
                    };
                    writeMod(KeyModifier::Shift, "Shift");
                    writeMod(KeyModifier::Ctrl, "Ctrl");
                    writeMod(KeyModifier::Alt, "Alt");
                    out << "]";
                }
                out << " }";
                if (ki + 1 < binding.chords.size()) {
                    out << ", ";
                }
            }
            out << "]";
            if (++ai < ctx.actions.size()) {
                out << ",";
            }
            out << "\n";
        }
        out << "      },\n";

        out << "      \"axes\": {\n";
        size_t xi = 0;
        for (const auto& [axisName, bindings] : ctx.axes) {
            out << std::format("        \"{}\": [", escapeJson(axisName));
            for (size_t bi = 0; bi < bindings.size(); ++bi) {
                const AxisBinding& b = bindings[bi];
                out << std::format("{{ \"negative\": \"{}\", \"positive\": \"{}\", \"scale\": {:.3f} }}",
                                   escapeJson(keyName(b.negativeKey)), escapeJson(keyName(b.positiveKey)), b.scale);
                if (bi + 1 < bindings.size()) {
                    out << ", ";
                }
            }
            out << "]";
            if (++xi < ctx.axes.size()) {
                out << ",";
            }
            out << "\n";
        }
        out << "      }\n";

        out << "    }";
        if (ci + 1 < contexts_.size()) {
            out << ",";
        }
        out << "\n";
    }
    out << "  ]\n}\n";

    return out.good();
}

void Input::setCursorLocked(GLFWwindow* window, const bool locked) {
    if (window != nullptr) {
        attachedWindow_ = window;
    }
    cursorLocked_ = !locked;
    setCursorLocked(locked);
}

}  // namespace onora
