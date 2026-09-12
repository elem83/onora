#pragma once
#include "Jolt/Jolt.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Constraints/Constraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace Layers {  // NOLINT(readability-identifier-naming)
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr uint32_t NUM_LAYERS = 2;
}  // namespace Layers
namespace BroadPhaseLayers {  // NOLINT(readability-identifier-naming)
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr uint32_t NUM_LAYERS = 2;
}  // namespace BroadPhaseLayers
class BPLayerInterface final : public JPH::BroadPhaseLayerInterface {
   public:
    [[nodiscard]] auto GetNumBroadPhaseLayers() const -> uint32_t override {
        return BroadPhaseLayers::NUM_LAYERS;  // NOLINT(readability-identifier-naming)
    }
    [[nodiscard]] auto GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const -> JPH::BroadPhaseLayer override {
        return inLayer == Layers::NON_MOVING ? BroadPhaseLayers::NON_MOVING
                                             : BroadPhaseLayers::MOVING;  // NOLINT(readability-identifier-naming)
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    [[nodiscard]] auto GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const -> const char* override {
        return inLayer == BroadPhaseLayers::NON_MOVING ? "NON_MOVING"
                                                       : "MOVING";  // NOLINT(readability-identifier-naming)
    }
#endif
};
class ObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
   public:
    [[nodiscard]] auto ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const -> bool override {
        switch (inLayer1) {
            case Layers::NON_MOVING:                          // NOLINT(readability-identifier-naming)
                return inLayer2 == BroadPhaseLayers::MOVING;  // NOLINT(readability-identifier-naming)
            case Layers::MOVING:                              // NOLINT(readability-identifier-naming)
                return true;
            default:
                return false;
        }
    }
};
class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
   public:
    [[nodiscard]] auto ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const -> bool override {
        switch (inObject1) {
            case Layers::NON_MOVING:                 // NOLINT(readability-identifier-naming)
                return inObject2 == Layers::MOVING;  // NOLINT(readability-identifier-naming)
            case Layers::MOVING:                     // NOLINT(readability-identifier-naming)
                return true;
            default:
                return false;
        }
    }
};

struct ConstraintHandle {
    uint32_t id{0xFFFFFFFFu};
};

struct RawContact {
    enum class Kind : uint8_t { Added = 0, Persisted = 1, Removed = 2 };
    Kind kind{Kind::Added};
    JPH::BodyID bodyA;
    JPH::BodyID bodyB;
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    bool sensor{false};
};

class ContactRecorder final : public JPH::ContactListener {
   public:
    auto OnContactValidate(const JPH::Body&, const JPH::Body&, JPH::RVec3Arg, const JPH::CollideShapeResult&)
        -> JPH::ValidateResult override {
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }
    void OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold,
                        JPH::ContactSettings&) override {
        record(RawContact::Kind::Added, inBody1, inBody2, inManifold);
    }
    void OnContactPersisted(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold,
                            JPH::ContactSettings&) override {
        record(RawContact::Kind::Persisted, inBody1, inBody2, inManifold);
    }
    void OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair) override;
    auto takeContacts() -> std::vector<RawContact> {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<RawContact> out;
        out.swap(m_pending);
        return out;
    }
    auto clearContacts() -> void {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_pending.clear();
    }

   private:
    auto record(RawContact::Kind kind, const JPH::Body& inBody1, const JPH::Body& inBody2,
                const JPH::ContactManifold& inManifold) -> void;
    std::mutex m_mutex;
    std::vector<RawContact> m_pending;
};

class PhysicsWorld {
   public:
    PhysicsWorld();
    ~PhysicsWorld();
    auto init() -> bool;
    auto shutdown() -> void;
    auto update(float dt) -> void;

    auto createBox(const glm::vec3& halfExtents, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                   float restitution = 0.6f, float friction = 0.5f) -> JPH::BodyID;
    auto createBoxEx(const glm::vec3& halfExtents, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                     bool isSensor, float mass, float restitution, float friction, float linearDamping,
                     float angularDamping, float gravityFactor, bool allowSleeping) -> JPH::BodyID;
    auto createSphere(float radius, const glm::vec3& pos, bool kinematic = false) -> JPH::BodyID;
    auto createSphereEx(float radius, const glm::vec3& pos, const glm::quat& rot, bool isStatic, bool isKinematic,
                        bool isSensor, float restitution, float friction, float gravityFactor) -> JPH::BodyID;
    auto createCapsule(float radius, float halfHeight, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                       bool isSensor, float restitution, float friction) -> JPH::BodyID;
    auto createCylinder(float radius, float halfHeight, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                        bool isSensor, float restitution, float friction) -> JPH::BodyID;
    auto moveKinematic(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot, float dt = 1.0f / 60.0f) -> void;
    auto applyImpulse(JPH::BodyID id, const glm::vec3& impulse) -> void;
    auto addForce(JPH::BodyID id, const glm::vec3& force) -> void;
    auto addTorque(JPH::BodyID id, const glm::vec3& torque) -> void;
    auto rayCast(const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> JPH::BodyID;
    struct RayHit {
        JPH::BodyID body{JPH::BodyID::cInvalidBodyID};
        glm::vec3 position{0};
        glm::vec3 normal{0};
        float fraction{0};
        bool hit{false};
    };
    auto rayCastDetailed(const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> RayHit;
    auto overlapSphere(const glm::vec3& pos, float radius) -> std::vector<JPH::BodyID>;
    [[nodiscard]] auto getBodyTransform(JPH::BodyID id) const -> glm::mat4;
    [[nodiscard]] auto isActive(JPH::BodyID id) const -> bool;
    auto setBodyTransform(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot) -> void;
    auto setLinearVelocity(JPH::BodyID id, const glm::vec3& vel) -> void;
    [[nodiscard]] auto getLinearVelocity(JPH::BodyID id) const -> glm::vec3;
    [[nodiscard]] auto getBodyPosition(JPH::BodyID id) const -> glm::vec3;
    auto getBodyRotation(JPH::BodyID id) const -> glm::quat;
    auto setGravity(const glm::vec3& g) -> void;
    auto getGravity() const -> glm::vec3;
    auto setFriction(JPH::BodyID id, float friction) -> void;
    auto setRestitution(JPH::BodyID id, float restitution) -> void;
    auto setSensor(JPH::BodyID id, bool sensor) -> void;
    auto isSensor(JPH::BodyID id) const -> bool;
    auto setMass(JPH::BodyID id, float mass) -> void;

    auto createFixedConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& posA, const glm::quat& rotA,
                               const glm::vec3& posB, const glm::quat& rotB) -> ConstraintHandle;
    auto createPointConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& pointA, const glm::vec3& pointB)
        -> ConstraintHandle;
    auto createHingeConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& pointA, const glm::vec3& hingeAxisA,
                               const glm::vec3& pointB, const glm::vec3& hingeAxisB, float limitsMin, float limitsMax)
        -> ConstraintHandle;
    auto createDistanceConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& pointA, const glm::vec3& pointB,
                                  float minDist, float maxDist) -> ConstraintHandle;
    auto removeConstraint(ConstraintHandle h) -> void;

    auto removeBody(JPH::BodyID id) -> void;
    auto clearBodies() -> void;
    auto clearConstraints() -> void;
    auto setBodyEntity(JPH::BodyID id, entt::entity e) -> void;
    [[nodiscard]] auto getBodyEntity(JPH::BodyID id) const -> entt::entity;
    auto drainContacts() -> std::vector<RawContact> {
        return m_contactRecorder.takeContacts();
    }
    auto debugCheckNaN(const char* stage) -> bool;

    [[nodiscard]] auto bodyCount() const -> size_t {
        return m_allBodies.size();
    }
    [[nodiscard]] auto constraintCount() const -> size_t {
        return m_constraints.size();
    }

   private:
    auto createBodyInternal(JPH::Shape* shape, const glm::vec3& pos, const glm::quat& rot, JPH::EMotionType motion,
                            JPH::ObjectLayer layer, bool isSensor, float restitution, float friction, float mass,
                            float linearDamping, float angularDamping, float gravityFactor, bool allowSleeping)
        -> JPH::BodyID;
    BPLayerInterface m_broadPhaseInterface{};
    ObjectVsBroadPhaseLayerFilter m_objectVsBroadPhaseFilter{};
    ObjectLayerPairFilter m_objectLayerPairFilter{};
    std::unique_ptr<JPH::TempAllocatorImpl> m_tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> m_jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> m_system;
    std::vector<JPH::BodyID> m_allBodies;
    std::unordered_map<uint32_t, JPH::Constraint*> m_constraints;
    uint32_t m_nextConstraintId{0};
    ContactRecorder m_contactRecorder;
    bool m_inited = false;
};
