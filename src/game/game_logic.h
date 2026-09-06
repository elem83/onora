#pragma once
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"

#include <entt/entt.hpp>

class Schedule;

class IGameLogic {
   public:
    virtual ~IGameLogic() = default;
    virtual void onInit(SceneManager& scene, Renderer& renderer, PhysicsWorld& physics, entt::entity camEntity) = 0;
    virtual void onUpdate(float dt, InputSystem& input, const KeybindManager& keys, SceneManager& scene,
                          PhysicsWorld& physics, entt::entity camEntity, bool mouseCaptured) = 0;
    virtual void onShutdown(SceneManager& scene, PhysicsWorld& physics) {
        (void)scene;
        (void)physics;
    }
    virtual void registerSystems(Schedule& schedule) {
        (void)schedule;
    }
};
