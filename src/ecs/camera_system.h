#pragma once
#include "components.h"

#include "input/input.h"
#include "input/keybinds.h"

#include <entt/entt.hpp>
#include <glm/gtc/matrix_transform.hpp>

inline auto getCameraFront(const CameraController& c) -> glm::vec3 {
    glm::vec3 f;
    f.x = static_cast<float>(cos(glm::radians(c.yaw)) * cos(glm::radians(c.pitch)));
    f.y = static_cast<float>(sin(glm::radians(c.pitch)));
    f.z = static_cast<float>(sin(glm::radians(c.yaw)) * cos(glm::radians(c.pitch)));
    return glm::normalize(f);
}

inline auto getCameraView(const TransformComponent& tr, const CameraController& ctrl) -> glm::mat4 {
    glm::vec3 front = getCameraFront(ctrl);
    return glm::lookAt(tr.position, tr.position + front, glm::vec3(0, 1, 0));
}

inline auto getCameraProjection(const CameraComponent& cam, float aspect) -> glm::mat4 {
    auto proj = glm::perspective(glm::radians(cam.fov), aspect, cam.nearPlane, cam.farPlane);
    proj[1][1] *= -1.0f;
    return proj;
}

inline auto getActiveCamera(entt::registry& reg) -> entt::entity {
    auto view = reg.view<ActiveCameraTag>();
    for (auto e : view) {
        return e;
    }
    auto camView = reg.view<CameraComponent>();
    for (auto e : camView) {
        return e;
    }
    return entt::null;
}

inline auto ensureActiveCamera(entt::registry& reg, bool isPhysics) -> entt::entity {
    auto e = getActiveCamera(reg);
    if (e != entt::null) {
        if (!reg.all_of<CameraController>(e)) {
            reg.emplace<CameraController>(e);
        }
        if (!reg.all_of<ActiveCameraTag>(e)) {
            reg.emplace<ActiveCameraTag>(e);
        }
        return e;
    }
    e = reg.create();
    auto& tr = reg.emplace<TransformComponent>(e);
    tr.position = isPhysics ? glm::vec3(6, 6, 9) : glm::vec3(0, 0, 3);
    reg.emplace<CameraComponent>(e);
    auto& ctrl = reg.emplace<CameraController>(e);
    if (isPhysics) {
        ctrl.yaw = -125.0f;
        ctrl.pitch = -28.0f;
    }
    reg.emplace<ActiveCameraTag>(e);
    reg.emplace<NameComponent>(e, "MainCamera");
    reg.emplace<HierarchyComponent>(e);
    reg.emplace<SceneOwnedTag>(e);
    return e;
}

inline auto updateCameraControllers(entt::registry& reg, InputSystem& input, const KeybindManager& keys, float dt,
                                    bool mouseCaptured) -> void {
    auto view = reg.view<TransformComponent, CameraController, ActiveCameraTag>();
    for (auto e : view) {
        auto& tr = view.get<TransformComponent>(e);
        auto& ctrl = view.get<CameraController>(e);
        if (ctrl.mode == CameraController::Mode::Fixed) {
            continue;
        }
        if (ctrl.mode == CameraController::Mode::Orbit) {
            double mx, my;
            input.getMouseDelta(mx, my);
            if (mouseCaptured && (mx != 0 || my != 0)) {
                ctrl.yaw += static_cast<float>(mx) * ctrl.sensitivity;
                ctrl.pitch += static_cast<float>(-my) * ctrl.sensitivity;
                if (ctrl.pitch > 89.0f) {
                    ctrl.pitch = 89.0f;
                }
                if (ctrl.pitch < -89.0f) {
                    ctrl.pitch = -89.0f;
                }
            }
            float targetDist = 8.0f;
            glm::vec3 front = getCameraFront(ctrl);
            tr.position = -front * targetDist;
            tr.rotation = glm::quat(glm::vec3(glm::radians(ctrl.pitch), glm::radians(ctrl.yaw), 0.0f));
            continue;
        }
        double mx, my;
        input.getMouseDelta(mx, my);
        if (mouseCaptured && (mx != 0 || my != 0)) {
            ctrl.yaw += static_cast<float>(mx) * ctrl.sensitivity;
            ctrl.pitch += static_cast<float>(-my) * ctrl.sensitivity;
            if (ctrl.pitch > 89.0f) {
                ctrl.pitch = 89.0f;
            }
            if (ctrl.pitch < -89.0f) {
                ctrl.pitch = -89.0f;
            }
        }
        glm::vec3 front = getCameraFront(ctrl);
        glm::vec3 right = glm::normalize(glm::cross(front, glm::vec3(0, 1, 0)));
        glm::vec3 up{0, 1, 0};
        int fwd = 0, rgt = 0, upv = 0;
        if (input.isKeyDown(keys.moveForward())) {
            fwd += 1;
        }
        if (input.isKeyDown(keys.moveBack())) {
            fwd -= 1;
        }
        if (input.isKeyDown(keys.moveRight())) {
            rgt += 1;
        }
        if (input.isKeyDown(keys.moveLeft())) {
            rgt -= 1;
        }
        if (input.isKeyDown(keys.moveUp())) {
            upv += 1;
        }
        if (input.isKeyDown(keys.moveDown())) {
            upv -= 1;
        }
        float vel = ctrl.speed * dt;
        tr.position += front * static_cast<float>(fwd) * vel;
        tr.position += right * static_cast<float>(rgt) * vel;
        tr.position += up * static_cast<float>(upv) * vel;
        if (tr.position.y < -20.0f) {
            tr.position.y = -20.0f;
        }
        tr.rotation = glm::quat(glm::vec3(glm::radians(ctrl.pitch), glm::radians(ctrl.yaw), 0.0f));
    }
}
