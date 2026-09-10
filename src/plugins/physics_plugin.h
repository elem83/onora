#pragma once
#include "core/components/all.h"
#include "ecs/plugin.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "physics/physics.h"

#include <entt/entt.hpp>

class PhysicsPlugin : public Plugin {
   public:
    void build(World& world, Schedule& schedule) override {
        auto* physics = world.registry.ctx().get<PhysicsWorld*>();
        physics->init();
        schedule.addSystem(Stage::Startup, [](entt::registry& reg) -> void {
            auto* pp = reg.ctx().find<PhysicsWorld*>();
            if (!pp || !*pp) {
                return;
            }
            auto* physics = *pp;
            for (auto e : reg.view<RigidbodyComponent, TransformComponent>()) {
                bool hasPb = reg.all_of<PhysicsBodyComponent>(e);
                if (hasPb && reg.get<PhysicsBodyComponent>(e).isValid) {
                    continue;
                }
                if (!hasPb) {
                    reg.emplace<PhysicsBodyComponent>(e);
                }
                auto& rbc = reg.get<RigidbodyComponent>(e);
                auto& tr = reg.get<TransformComponent>(e);
                auto& pb = reg.get<PhysicsBodyComponent>(e);
                JPH::BodyID bid;
                if (rbc.shape == RigidbodyComponent::Shape::SPHERE) {
                    bid = physics->createSphere(rbc.radius, tr.position, rbc.isKinematic);
                } else {
                    bid = physics->createBox(rbc.halfExtents, tr.position, tr.rotation, rbc.isStatic, rbc.restitution,
                                             rbc.friction);
                }
                pb.bodyId = bid.GetIndexAndSequenceNumber();
                pb.isValid = true;
            }
            for (auto e : reg.view<ActiveCameraTag, TransformComponent>()) {
                if (reg.all_of<PhysicsBodyComponent>(e)) {
                    continue;
                }
                auto& tr = reg.get<TransformComponent>(e);
                auto& pb = reg.emplace<PhysicsBodyComponent>(e);
                RigidbodyComponent rb;
                rb.shape = RigidbodyComponent::Shape::SPHERE;
                rb.radius = 0.4f;
                rb.isKinematic = true;
                reg.emplace<RigidbodyComponent>(e, rb);
                auto bid = physics->createSphere(0.4f, tr.position, true);
                pb.bodyId = bid.GetIndexAndSequenceNumber();
                pb.isValid = true;
            }
        });
        schedule.addSystem(Stage::PreUpdate, [](entt::registry& reg) -> void {
            auto* physics = reg.ctx().find<PhysicsWorld*>();
            auto* time = reg.ctx().find<Time>();
            if (!physics) {
                return;
            }
            float dt = time ? glm::clamp(time->dt, 1.0f / 240.0f, 1.0f / 30.0f) : 1.0f / 60.0f;
            auto view = reg.view<TransformComponent, ActiveCameraTag>();
            for (auto e : view) {
                if (!reg.all_of<PhysicsBodyComponent>(e)) {
                    continue;
                }
                auto& pb = reg.get<PhysicsBodyComponent>(e);
                if (!pb.isValid) {
                    continue;
                }
                auto& tr = reg.get<TransformComponent>(e);
                JPH::BodyID bid(pb.bodyId);
                (*physics)->moveKinematic(bid, tr.position, tr.rotation, dt);
            }
        });
        schedule.addSystem(Stage::FixedUpdate, [](entt::registry& reg) -> void {
            auto* physics = reg.ctx().find<PhysicsWorld*>();
            auto* dt = reg.ctx().find<FixedTime>();
            if (!physics) {
                return;
            }
            float step = dt ? dt->dt : 1.0f / 60.0f;
            (*physics)->update(step);
            auto view = reg.view<TransformComponent, PhysicsBodyComponent, RigidbodyComponent>();
            for (auto [e, tr, pb, rb] : view.each()) {
                if (!pb.isValid || rb.isStatic) {
                    continue;
                }
                tr.world = (*physics)->getBodyTransform(JPH::BodyID(pb.bodyId));
                tr.position = glm::vec3(tr.world[3]);
                tr.rotation = glm::quat_cast(tr.world);
            }
        });
    }
};
