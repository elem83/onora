#pragma once

#include "Jolt/Jolt.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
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

class PhysicsWorld {
   public:
    PhysicsWorld();
    ~PhysicsWorld();
    auto init() -> bool;
    auto shutdown() -> void;
    auto update(float dt) -> void;

    auto createBox(const glm::vec3& halfExtents, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                   float restitution = 0.6f, float friction = 0.5f) -> JPH::BodyID;
    auto createSphere(float radius, const glm::vec3& pos, bool kinematic = false) -> JPH::BodyID;
    auto moveKinematic(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot, float dt = 1.0f / 60.0f) -> void;
    auto applyImpulse(JPH::BodyID id, const glm::vec3& impulse) -> void;
    auto rayCast(const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> JPH::BodyID;
    [[nodiscard]] auto getBodyTransform(JPH::BodyID id) const -> glm::mat4;
    [[nodiscard]] auto isActive(JPH::BodyID id) const -> bool;
    auto setBodyTransform(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot) -> void;
    auto setLinearVelocity(JPH::BodyID id, const glm::vec3& vel) -> void;
    [[nodiscard]] auto getLinearVelocity(JPH::BodyID id) const -> glm::vec3;
    [[nodiscard]] auto getBodyPosition(JPH::BodyID id) const -> glm::vec3;
    auto removeBody(JPH::BodyID id) -> void;

    auto clearBodies() -> void;

   private:
    BPLayerInterface m_broadPhaseInterface{};
    ObjectVsBroadPhaseLayerFilter m_objectVsBroadPhaseFilter{};
    ObjectLayerPairFilter m_objectLayerPairFilter{};
    std::unique_ptr<JPH::TempAllocatorImpl> m_tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> m_jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> m_system;
    std::vector<JPH::BodyID> m_allBodies;
    bool m_inited = false;
};
