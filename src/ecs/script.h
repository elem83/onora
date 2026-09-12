#pragma once
#include "ecs/plugin.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "ecs/world.h"

struct Script : public Plugin {
    void build(World& world, Schedule& schedule) override {
        m_world = &world;
        schedule.addSystem(Stage::Startup, [this](entt::registry&) -> void { onStart(*m_world); });
        schedule.addSystem(Stage::Update, [this](entt::registry&) -> void {
            float dt = 0.0f;
            if (auto* time = m_world->tryResource<Time>()) {
                dt = time->dt;
            }
            onUpdate(*m_world, dt);
        });
        schedule.addSystem(Stage::FixedUpdate, [this](entt::registry&) -> void {
            float dt = 1.0f / 60.0f;
            if (auto* fixed = m_world->tryResource<FixedTime>()) {
                dt = fixed->dt;
            }
            onFixedUpdate(*m_world, dt);
        });
    }

    virtual auto onStart(World& world) -> void {
        (void)world;
    }
    virtual auto onUpdate(World& world, float dt) -> void {
        (void)world;
        (void)dt;
    }
    virtual auto onFixedUpdate(World& world, float dt) -> void {
        (void)world;
        (void)dt;
    }

   protected:
    World* m_world{nullptr};
};
