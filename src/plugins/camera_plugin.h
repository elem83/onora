#pragma once
#include "ecs/camera_system.h"
#include "ecs/components.h"
#include "ecs/plugin.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "ecs/systems.h"
#include "ecs/world.h"
#include "renderer/renderer.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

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
