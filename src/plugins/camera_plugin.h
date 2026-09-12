#pragma once
#include "core/components/all.h"
#include "ecs/plugin.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "renderer/renderer.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

struct ChasePlayerTag {};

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
inline void cameraControlSystem(entt::registry& reg) {
    auto* input = reg.ctx().find<InputSystem*>();
    auto* keys = reg.ctx().find<KeybindManager*>();
    auto* time = reg.ctx().find<Time>();
    auto* mouse = reg.ctx().find<MouseCaptured>();
    if (!input || !keys || !time || !mouse) {
        return;
    }
    if (auto* paused = reg.ctx().find<SimPaused>(); paused != nullptr && paused->paused) {
        return;
    }
    float dt = (*time).dt;
    bool mouseCaptured = (*mouse).captured;
    auto view = reg.view<TransformComponent, CameraController, ActiveCameraTag>();
    for (auto e : view) {
        if (reg.all_of<ChasePlayerTag>(e)) {
            continue;
        }
        auto& tr = view.get<TransformComponent>(e);
        auto& ctrl = view.get<CameraController>(e);
        if (ctrl.mode == CameraController::Mode::FIXED) {
            continue;
        }
        if (ctrl.mode == CameraController::Mode::ORBIT) {
            double mx, my;
            (*input)->getMouseDelta(mx, my);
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
            glm::vec3 front;
            front.x = static_cast<float>(cos(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch)));
            front.y = static_cast<float>(sin(glm::radians(ctrl.pitch)));
            front.z = static_cast<float>(sin(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch)));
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
            if (ctrl.pitch > 89.0f) {
                ctrl.pitch = 89.0f;
            }
            if (ctrl.pitch < -89.0f) {
                ctrl.pitch = -89.0f;
            }
        }
        glm::vec3 front;
        front.x = static_cast<float>(cos(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch)));
        front.y = static_cast<float>(sin(glm::radians(ctrl.pitch)));
        front.z = static_cast<float>(sin(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch)));
        front = glm::normalize(front);
        glm::vec3 right = glm::normalize(glm::cross(front, glm::vec3(0, 1, 0)));
        glm::vec3 up{0, 1, 0};
        int fwd = 0, rgt = 0, upv = 0;
        if ((*input)->isKeyDown((*keys)->moveForward())) {
            fwd += 1;
        }
        if ((*input)->isKeyDown((*keys)->moveBack())) {
            fwd -= 1;
        }
        if ((*input)->isKeyDown((*keys)->moveRight())) {
            rgt += 1;
        }
        if ((*input)->isKeyDown((*keys)->moveLeft())) {
            rgt -= 1;
        }
        if ((*input)->isKeyDown((*keys)->moveUp())) {
            upv += 1;
        }
        if ((*input)->isKeyDown((*keys)->moveDown())) {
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
inline void cameraShakeSystem(entt::registry& reg) {
    auto* time = reg.ctx().find<Time>();
    if (!time) {
        return;
    }
    if (auto* paused = reg.ctx().find<SimPaused>(); paused != nullptr && paused->paused) {
        return;
    }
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
inline void updateCameraUBO(entt::registry& reg) {
    auto* rendererPtr = reg.ctx().find<Renderer*>();
    auto* cameraUboPtr = reg.ctx().find<CameraData>();
    if (!rendererPtr || !cameraUboPtr) {
        return;
    }
    auto* renderer = *rendererPtr;
    float aspect = static_cast<float>(renderer->getSwapchainExtent().width) /
                   static_cast<float>(renderer->getSwapchainExtent().height);
    CameraData& cameraUBO = *cameraUboPtr;
    entt::entity active = getActiveCamera(reg);
    if (active != entt::null && reg.valid(active) && reg.all_of<TransformComponent>(active)) {
        auto& tr = reg.get<TransformComponent>(active);
        auto* ctrl = reg.all_of<CameraController>(active) ? &reg.get<CameraController>(active) : nullptr;
        auto* cam = reg.all_of<CameraComponent>(active) ? &reg.get<CameraComponent>(active) : nullptr;
        if (ctrl) {
            cameraUBO.view = getCameraView(tr, *ctrl);
        } else {
            cameraUBO.view = glm::lookAt(tr.position, tr.position + glm::vec3(0, 0, -1), glm::vec3(0, 1, 0));
        }
        if (cam) {
            cameraUBO.projection = getCameraProjection(*cam, aspect);
        } else {
            auto proj = glm::perspective(glm::radians(60.0f), aspect, 0.1f, 100.0f);
            proj[1][1] *= -1.0f;
            cameraUBO.projection = proj;
        }
        cameraUBO.position = glm::vec4(tr.position, 1.0f);
    } else {
        cameraUBO.view = glm::mat4(1.0f);
        cameraUBO.projection = glm::perspective(glm::radians(60.0f), aspect, 0.1f, 100.0f);
        cameraUBO.projection[1][1] *= -1.0f;
        cameraUBO.position = glm::vec4(0, 0, 3, 1);
    }
}
class CameraPlugin : public Plugin {
   public:
    void build(World& world, Schedule& schedule) override {
        (void)world;
        schedule.addSystem(Stage::PreUpdate, cameraControlSystem);
        schedule.addSystem(Stage::PreUpdate, cameraShakeSystem);
        schedule.addSystem(Stage::PostUpdate, updateCameraUBO);
    }
};
