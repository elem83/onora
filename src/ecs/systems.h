#pragma once
#include "ecs/components.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "input/input.h"
#include "input/keybinds.h"

#include <entt/entt.hpp>
#include <glm/gtc/matrix_transform.hpp>

inline void cameraControlSystem(entt::registry& reg) {
    auto* input = reg.ctx().find<InputSystem*>();
    auto* keys = reg.ctx().find<KeybindManager*>();
    auto* time = reg.ctx().find<Time>();
    auto* mouse = reg.ctx().find<MouseCaptured>();
    if (!input || !keys || !time || !mouse)
        return;
    float dt = (*time).dt;
    bool mouseCaptured = (*mouse).captured;
    auto view = reg.view<TransformComponent, CameraController, ActiveCameraTag>();
    for (auto e : view) {
        auto& tr = view.get<TransformComponent>(e);
        auto& ctrl = view.get<CameraController>(e);
        if (ctrl.mode == CameraController::Mode::Fixed)
            continue;
        if (ctrl.mode == CameraController::Mode::Orbit) {
            double mx, my;
            (*input)->getMouseDelta(mx, my);
            if (mouseCaptured && (mx != 0 || my != 0)) {
                ctrl.yaw += static_cast<float>(mx) * ctrl.sensitivity;
                ctrl.pitch += static_cast<float>(-my) * ctrl.sensitivity;
                if (ctrl.pitch > 89.0f)
                    ctrl.pitch = 89.0f;
                if (ctrl.pitch < -89.0f)
                    ctrl.pitch = -89.0f;
            }
            glm::vec3 front;
            front.x = cos(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch));
            front.y = sin(glm::radians(ctrl.pitch));
            front.z = sin(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch));
            front = glm::normalize(front);
            tr.position = -front * 8.0f;
            tr.rotation = glm::quat(glm::vec3(glm::radians(ctrl.pitch), glm::radians(ctrl.yaw), 0.0f));
            continue;
        }
        double mx, my;
        (*input)->getMouseDelta(mx, my);
        if (mouseCaptured && (mx != 0 || my != 0)) {
            ctrl.yaw += static_cast<float>(mx) * ctrl.sensitivity;
            ctrl.pitch += static_cast<float>(-my) * ctrl.sensitivity;
            if (ctrl.pitch > 89.0f)
                ctrl.pitch = 89.0f;
            if (ctrl.pitch < -89.0f)
                ctrl.pitch = -89.0f;
        }
        glm::vec3 front;
        front.x = cos(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch));
        front.y = sin(glm::radians(ctrl.pitch));
        front.z = sin(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch));
        front = glm::normalize(front);
        glm::vec3 right = glm::normalize(glm::cross(front, glm::vec3(0, 1, 0)));
        glm::vec3 up{0, 1, 0};
        int fwd = 0, rgt = 0, upv = 0;
        if ((*input)->isKeyDown((*keys)->moveForward()))
            fwd += 1;
        if ((*input)->isKeyDown((*keys)->moveBack()))
            fwd -= 1;
        if ((*input)->isKeyDown((*keys)->moveRight()))
            rgt += 1;
        if ((*input)->isKeyDown((*keys)->moveLeft()))
            rgt -= 1;
        if ((*input)->isKeyDown((*keys)->moveUp()))
            upv += 1;
        if ((*input)->isKeyDown((*keys)->moveDown()))
            upv -= 1;
        float vel = ctrl.speed * dt;
        tr.position += front * static_cast<float>(fwd) * vel;
        tr.position += right * static_cast<float>(rgt) * vel;
        tr.position += up * static_cast<float>(upv) * vel;
        if (tr.position.y < -20.0f)
            tr.position.y = -20.0f;
        tr.rotation = glm::quat(glm::vec3(glm::radians(ctrl.pitch), glm::radians(ctrl.yaw), 0.0f));
    }
}

inline void cameraShakeSystem(entt::registry& reg) {
    auto* time = reg.ctx().find<Time>();
    if (!time)
        return;
    float dt = (*time).dt;
    auto view = reg.view<TransformComponent, CameraShake, ActiveCameraTag>();
    for (auto e : view) {
        auto& tr = view.get<TransformComponent>(e);
        auto& shake = view.get<CameraShake>(e);
        if (shake.elapsed >= shake.duration) {
            reg.remove<CameraShake>(e);
            continue;
        }
        shake.elapsed += dt;
        float t = shake.elapsed / shake.duration;
        float damp = 1.0f - t;
        float offX = sinf(shake.elapsed * shake.frequency) * shake.intensity * damp * 0.5f;
        float offY = cosf(shake.elapsed * shake.frequency * 1.3f) * shake.intensity * damp * 0.5f;
        tr.position.x += offX * dt * 60.0f;
        tr.position.y += offY * dt * 60.0f;
    }
}
