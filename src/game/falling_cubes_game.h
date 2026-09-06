#pragma once
#include "game/game_logic.h"

class FallingCubesGame final : public IGameLogic {
   public:
    void onInit(SceneManager& scene, Renderer& renderer, PhysicsWorld& physics, entt::entity camEntity) override;
    void onUpdate(float dt, InputSystem& input, const KeybindManager& keys, SceneManager& scene, PhysicsWorld& physics,
                  entt::entity camEntity, bool mouseCaptured) override;
    void registerSystems(Schedule& schedule) override;
    void onShutdown(SceneManager& scene, PhysicsWorld& physics) override {
        (void)scene;
        (void)physics;
    }
    static void triggerShake(entt::registry& reg, float intensity, float duration);

   private:
    void spawnCubes(SceneManager& scene, Renderer& renderer, PhysicsWorld& physics, uint32_t count);
    uint32_t m_sharedMesh{UINT32_MAX};
    uint32_t m_sharedMat{UINT32_MAX};
    uint32_t m_cubeCount{10000};
};
