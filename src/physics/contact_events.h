#pragma once
#include "core/components/physics.h"
#include "ecs/events.h"
#include "physics/physics.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

struct CollisionEnter {
    entt::entity a{entt::null};
    entt::entity b{entt::null};
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
};
struct CollisionStay {
    entt::entity a{entt::null};
    entt::entity b{entt::null};
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
};
struct CollisionExit {
    entt::entity a{entt::null};
    entt::entity b{entt::null};
};
struct TriggerEnter {
    entt::entity trigger{entt::null};
    entt::entity other{entt::null};
};
struct TriggerStay {
    entt::entity trigger{entt::null};
    entt::entity other{entt::null};
};
struct TriggerExit {
    entt::entity trigger{entt::null};
    entt::entity other{entt::null};
};

inline auto emitContactEvents(entt::registry& reg, PhysicsWorld& physics) -> void {
    auto contacts = physics.drainContacts();
    if (contacts.empty()) {
        return;
    }
    auto resolve = [&](JPH::BodyID id) -> entt::entity {
        entt::entity e = physics.getBodyEntity(id);
        if (e == entt::null || !reg.valid(e)) {
            return entt::null;
        }
        return e;
    };
    auto isTrigger = [&](entt::entity e) -> bool {
        return reg.all_of<RigidbodyComponent>(e) && reg.get<RigidbodyComponent>(e).isSensor;
    };
    auto ensureQueue = [&]<typename T>() -> Events<T>& {
        if (!reg.ctx().contains<Events<T>>()) {
            reg.ctx().emplace<Events<T>>();
        }
        return reg.ctx().get<Events<T>>();
    };
    for (auto& contact : contacts) {
        entt::entity a = resolve(contact.bodyA);
        entt::entity b = resolve(contact.bodyB);
        if (a == entt::null || b == entt::null) {
            continue;
        }
        bool aTrigger = isTrigger(a);
        bool bTrigger = isTrigger(b);
        if (aTrigger || bTrigger) {
            entt::entity trigger = aTrigger ? a : b;
            entt::entity other = aTrigger ? b : a;
            switch (contact.kind) {
                case RawContact::Kind::Added:
                    ensureQueue.operator()<TriggerEnter>().emplace(trigger, other);
                    break;
                case RawContact::Kind::Persisted:
                    ensureQueue.operator()<TriggerStay>().emplace(trigger, other);
                    break;
                case RawContact::Kind::Removed:
                    ensureQueue.operator()<TriggerExit>().emplace(trigger, other);
                    break;
            }
        } else {
            switch (contact.kind) {
                case RawContact::Kind::Added:
                    ensureQueue.operator()<CollisionEnter>().emplace(a, b, contact.point, contact.normal);
                    break;
                case RawContact::Kind::Persisted:
                    ensureQueue.operator()<CollisionStay>().emplace(a, b, contact.point, contact.normal);
                    break;
                case RawContact::Kind::Removed:
                    ensureQueue.operator()<CollisionExit>().emplace(a, b);
                    break;
            }
        }
    }
}
