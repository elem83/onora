#pragma once
#include <entt/entt.hpp>
struct ActiveCameraTag {};
struct CameraComponent {
    float fov{60.0f};
    float nearPlane{0.1f};
    float farPlane{100.0f};
};
struct CameraController {
    enum class Mode : uint8_t { FPS = 0, ORBIT = 1, FIXED = 2 };
    float yaw{-90.0f};
    float pitch{0.0f};
    float speed{3.0f};
    float sensitivity{0.1f};
    Mode mode{Mode::FPS};
};
struct CameraShake {
    float intensity{0.0f};
    float duration{0.0f};
    float elapsed{0.0f};
    float frequency{25.0f};
};
