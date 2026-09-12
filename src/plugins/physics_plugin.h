#pragma once
#include <cstdlib>

#include "core/components/all.h"
#include "ecs/plugin.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "physics/contact_events.h"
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
            auto* phys = *pp;
            if (auto* g = reg.ctx().find<glm::vec3>(); g) {
                phys->setGravity(*g);
            }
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
                switch (rbc.shape) {
                    case RigidbodyComponent::Shape::SPHERE:
                        bid = phys->createSphereEx(rbc.radius, tr.position, tr.rotation, rbc.isStatic, rbc.isKinematic,
                                                   rbc.isSensor, rbc.restitution, rbc.friction, rbc.gravityFactor);
                        break;
                    case RigidbodyComponent::Shape::CAPSULE:
                        bid = phys->createCapsule(rbc.radius, rbc.height * 0.5f, tr.position, tr.rotation, rbc.isStatic,
                                                  rbc.isSensor, rbc.restitution, rbc.friction);
                        break;
                    case RigidbodyComponent::Shape::CYLINDER:
                        bid = phys->createCylinder(rbc.radius, rbc.height * 0.5f, tr.position, tr.rotation,
                                                   rbc.isStatic, rbc.isSensor, rbc.restitution, rbc.friction);
                        break;
                    case RigidbodyComponent::Shape::BOX:
                    default:
                        bid = phys->createBoxEx(rbc.halfExtents, tr.position, tr.rotation, rbc.isStatic, rbc.isSensor,
                                                rbc.mass, rbc.restitution, rbc.friction, rbc.linearDamping,
                                                rbc.angularDamping, rbc.gravityFactor, rbc.allowSleeping);
                        break;
                }
                pb.bodyId = bid.GetIndexAndSequenceNumber();
                pb.isValid = true;
                phys->setBodyEntity(bid, e);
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
                auto bid = phys->createSphere(0.4f, tr.position, true);
                pb.bodyId = bid.GetIndexAndSequenceNumber();
                pb.isValid = true;
                phys->setBodyEntity(bid, e);
            }
            for (auto e : reg.view<PhysicsConstraintComponent, PhysicsBodyComponent>()) {
                auto& cc = reg.get<PhysicsConstraintComponent>(e);
                if (cc.connected == entt::null || !reg.all_of<PhysicsBodyComponent>(cc.connected)) {
                    continue;
                }
                auto& pbA = reg.get<PhysicsBodyComponent>(e);
                auto& pbB = reg.get<PhysicsBodyComponent>(cc.connected);
                if (!pbA.isValid || !pbB.isValid) {
                    continue;
                }
                JPH::BodyID a(pbA.bodyId), b(pbB.bodyId);
                ConstraintHandle h;
                switch (cc.type) {
                    case PhysicsConstraintComponent::Type::POINT:
                        h = phys->createPointConstraint(a, b, cc.point1, cc.point2);
                        break;
                    case PhysicsConstraintComponent::Type::HINGE:
                        h = phys->createHingeConstraint(a, b, cc.point1, cc.axis1, cc.point2, cc.axis2,
                                                        cc.enableLimits ? cc.limitsMin : -3.15f,
                                                        cc.enableLimits ? cc.limitsMax : 3.15f);
                        break;
                    case PhysicsConstraintComponent::Type::DISTANCE:
                        h = phys->createDistanceConstraint(a, b, cc.point1, cc.point2, cc.distanceMin, cc.distanceMax);
                        break;
                    case PhysicsConstraintComponent::Type::FIXED:
                    default:
                        h = phys->createFixedConstraint(a, b, cc.point1, glm::quat(1, 0, 0, 0), cc.point2,
                                                        glm::quat(1, 0, 0, 0));
                        break;
                }
                if (reg.all_of<PhysicsConstraintHandle>(e)) {
                    reg.get<PhysicsConstraintHandle>(e).id = h.id;
                    reg.get<PhysicsConstraintHandle>(e).isValid = h.id != 0xFFFFFFFFu;
                } else {
                    reg.emplace<PhysicsConstraintHandle>(e, h.id, h.id != 0xFFFFFFFFu);
                }
            }
        });
        schedule.addSystem(Stage::PreUpdate, [](entt::registry& reg) -> void {
            auto* physics = reg.ctx().find<PhysicsWorld*>();
            auto* time = reg.ctx().find<Time>();
            if (!physics) {
                return;
            }
            float dt = time ? glm::clamp(time->dt, 1.0f / 240.0f, 1.0f / 30.0f) : 1.0f / 60.0f;
            for (auto e : reg.view<TransformComponent, ActiveCameraTag>()) {
                if (!reg.all_of<PhysicsBodyComponent>(e)) {
                    continue;
                }
                auto& pb = reg.get<PhysicsBodyComponent>(e);
                if (!pb.isValid) {
                    continue;
                }
                auto& tr = reg.get<TransformComponent>(e);
                (*physics)->moveKinematic(JPH::BodyID(pb.bodyId), tr.position, tr.rotation, dt);
            }
        });
        schedule.addSystem(Stage::FixedUpdate, [](entt::registry& reg) -> void {
            auto* physics = reg.ctx().find<PhysicsWorld*>();
            auto* dt = reg.ctx().find<FixedTime>();
            if (!physics) {
                return;
            }
            float step = dt ? dt->dt : 1.0f / 60.0f;
            if (!(*physics)->debugCheckNaN("pre")) {
                std::abort();
            }
            (*physics)->update(step);
            if (!(*physics)->debugCheckNaN("post")) {
                std::abort();
            }
            emitContactEvents(reg, **physics);
            for (auto [e, tr, pb, rb] :
                 reg.view<TransformComponent, PhysicsBodyComponent, RigidbodyComponent>().each()) {
                if (!pb.isValid || rb.isStatic || rb.isKinematic) {
                    continue;
                }
                tr.world = (*physics)->getBodyTransform(JPH::BodyID(pb.bodyId));
                tr.position = glm::vec3(tr.world[3]);
                tr.rotation = glm::quat_cast(tr.world);
            }
        });
    }
};
