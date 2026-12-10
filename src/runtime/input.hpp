#pragma once

#include <cstdint>

#include <array>
#include <expected>
#include <filesystem>
#include <glm/glm.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct GLFWwindow;

namespace onora {

enum class InputDevice : uint8_t {
    Keyboard,
    MouseButton,
};

enum class KeyModifier : uint8_t {
    None = 0,
    Shift = 1U << 0U,
    Ctrl = 1U << 1U,
    Alt = 1U << 2U,
};

struct KeyChord {
    InputDevice device = InputDevice::Keyboard;
    int code = 0;
    uint8_t modifiers = 0;

    auto operator==(const KeyChord& other) const -> bool = default;
};

struct AxisBinding {
    int negativeKey = 0;
    int positiveKey = 0;
    float scale = 1.0F;
};

struct ActionBinding {
    std::vector<KeyChord> chords;
};

struct InputContext {
    std::string name;
    int priority = 0;
    bool enabled = true;
    bool consumeInputs = true;
    std::unordered_map<std::string, ActionBinding> actions;
    std::unordered_map<std::string, std::vector<AxisBinding>> axes;
};

class Input {
   public:
    static constexpr size_t kMaxKeys = 512;
    static constexpr size_t kMaxMouseButtons = 8;
    static constexpr std::string_view kDefaultContext = "Gameplay";

    void attachWindow(GLFWwindow* window);
    void beginFrame(GLFWwindow* window, float dt = -1.0F);
    void setEnabled(bool enabled);
    auto isEnabled() const -> bool {
        return enabled_;
    }
    void setCursorLocked(bool locked);
    auto isCursorLocked() const -> bool {
        return cursorLocked_;
    }

    auto isKeyDown(int key) const -> bool;
    auto isKeyPressed(int key) const -> bool;
    auto isKeyReleased(int key) const -> bool;

    auto isMouseDown(int button) const -> bool;
    auto isMousePressed(int button) const -> bool;
    auto isMouseReleased(int button) const -> bool;

    auto currentModifiers() const -> uint8_t;
    auto findAnyPressedKey() const -> int;
    auto findAnyPressedMouseButton() const -> int;

    void setContextEnabled(std::string_view context, bool enabled);
    auto isContextEnabled(std::string_view context) const -> bool;
    void setContextPriority(std::string_view context, int priority);
    void setContextConsumesInput(std::string_view context, bool consume);

    void bindAction(std::string name, int key, uint8_t modifiers = 0, std::string_view context = kDefaultContext);
    void bindMouseAction(std::string name, int button, uint8_t modifiers = 0,
                         std::string_view context = kDefaultContext);
    void bindAxis(std::string name, int negativeKey, int positiveKey, float scale = 1.0F,
                  std::string_view context = kDefaultContext);
    void unbindAction(std::string_view name, std::string_view context = kDefaultContext);
    void rebindAction(std::string_view name, size_t slot, KeyChord chord, std::string_view context = kDefaultContext);
    auto findActionConflict(const KeyChord& chord, std::string_view excludeAction = "",
                            std::string_view context = kDefaultContext) const -> std::string;
    void clearBindings();

    auto isActionDown(std::string_view name) const -> bool;
    auto isActionPressed(std::string_view name) const -> bool;
    auto isActionReleased(std::string_view name) const -> bool;
    auto isActionHeld(std::string_view name, float holdDuration = 0.4F) const -> bool;
    auto actionHoldProgress(std::string_view name, float holdDuration = 0.4F) const -> float;
    auto isActionDoubleTapped(std::string_view name, float windowSeconds = 0.25F) const -> bool;
    auto isActionBuffered(std::string_view name, float bufferSeconds = 0.15F) const -> bool;
    void consumeBufferedAction(std::string_view name);

    auto axis(std::string_view name) const -> float;
    auto axis2D(std::string_view xName, std::string_view yName, bool normalize = true) const -> glm::vec2;

    auto loadConfig(const std::filesystem::path& path) -> std::expected<void, std::string>;
    auto saveConfig(const std::filesystem::path& path) const -> bool;

    static auto keyName(int key) -> std::string;
    static auto keyFromName(std::string_view name) -> int;
    static auto mouseButtonName(int button) -> std::string;
    static auto mouseButtonFromName(std::string_view name) -> int;

    auto mousePosition() const -> glm::vec2 {
        return mousePos_;
    }
    auto mouseDelta() const -> glm::vec2 {
        return mouseDelta_;
    }
    auto scrollDelta() const -> glm::vec2 {
        return scrollDelta_;
    }

    void setCursorLocked(GLFWwindow* window, bool locked);

    void onScrollEvent(float xOffset, float yOffset);

   private:
    struct ActionRuntimeState {
        bool down = false;
        bool prevDown = false;
        float holdTime = 0.0F;
        float timeSinceLastPress = 1000.0F;
        float lastPressInterval = 1000.0F;
        float timeSinceBufferedPress = 1000.0F;
    };

    auto ensureContext(std::string_view name) -> InputContext&;
    auto findContext(std::string_view name) const -> const InputContext*;
    auto sortedContextIndices() const -> std::vector<size_t>;
    auto isChordDown(const KeyChord& chord, const std::array<uint8_t, kMaxKeys>& consumedKeys,
                     const std::array<uint8_t, kMaxMouseButtons>& consumedMouse) const -> bool;

    std::array<uint8_t, kMaxKeys> currKeys_{};
    std::array<uint8_t, kMaxKeys> prevKeys_{};
    std::array<uint8_t, kMaxMouseButtons> currMouse_{};
    std::array<uint8_t, kMaxMouseButtons> prevMouse_{};
    glm::vec2 mousePos_{0.0F, 0.0F};
    glm::vec2 prevMousePos_{0.0F, 0.0F};
    glm::vec2 mouseDelta_{0.0F, 0.0F};
    glm::vec2 pendingScroll_{0.0F, 0.0F};
    glm::vec2 scrollDelta_{0.0F, 0.0F};
    double lastFrameTime_ = -1.0;
    bool firstMouse_ = true;
    bool enabled_ = true;
    bool cursorLocked_ = false;
    GLFWwindow* attachedWindow_ = nullptr;

    std::vector<InputContext> contexts_;
    std::unordered_map<std::string, ActionRuntimeState> actionStates_;
    std::unordered_map<std::string, float> axisValues_;
};

}  // namespace onora
