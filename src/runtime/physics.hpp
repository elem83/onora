#pragma once

#include <cstddef>
#include <cstdint>

#include "runtime/components.hpp"
#include "runtime/ecs.hpp"

#include <blutmond.hpp>
#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace onora {

struct RaycastHit {
    bool hit = false;
    Entity entity = Entity::null();
    glm::vec3 point{0.0F};
    glm::vec3 normal{0.0F};
    float distance = 0.0F;
};

struct TriggerEvent {
    Entity trigger = Entity::null();
    Entity other = Entity::null();
    bool entered = true;
};

struct CollisionEvent {
    Entity a = Entity::null();
    Entity b = Entity::null();
    glm::vec3 point{0.0F};
    glm::vec3 normal{0.0F};
};

class PhysicsWorld {
   public:
    static constexpr float kFixedStep = 1.0F / 60.0F;

    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    auto operator=(const PhysicsWorld&) -> PhysicsWorld& = delete;
    PhysicsWorld(PhysicsWorld&&) = delete;
    auto operator=(PhysicsWorld&&) -> PhysicsWorld& = delete;

    void rebuild(const World& world, const blutmond::Scene* scene = nullptr);
    void swap(PhysicsWorld& other) noexcept;
    void addBody(Entity entity, const World& world, const blutmond::Scene* scene = nullptr);
    void removeBody(Entity entity);
    void clear();

    void stepFixed(float fixedDt);
    auto syncInterpolated(float alpha, World& world) -> const std::vector<Entity>&;

    void addImpulse(Entity entity, const glm::vec3& impulse);
    void addImpulseAtPosition(Entity entity, const glm::vec3& impulse, const glm::vec3& worldPoint);
    void addForce(Entity entity, const glm::vec3& force);
    void addTorque(Entity entity, const glm::vec3& torque);
    void setLinearVelocity(Entity entity, const glm::vec3& velocity);
    [[nodiscard]] auto getLinearVelocity(Entity entity) const -> glm::vec3;
    void setAngularVelocity(Entity entity, const glm::vec3& angularVelocity);
    [[nodiscard]] auto getAngularVelocity(Entity entity) const -> glm::vec3;
    void setGravityFactor(Entity entity, float factor);
    void setBodyActive(Entity entity, bool active);
    void setBodyPose(Entity entity, const glm::vec3& position, const glm::vec3& rotationDeg);
    void moveKinematic(Entity entity, const glm::vec3& position, const glm::vec3& rotationDeg, float dt);

    [[nodiscard]] auto raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
                               Entity ignoreEntity = Entity::null()) const -> RaycastHit;
    [[nodiscard]] auto sphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction,
                                  float maxDistance, Entity ignoreEntity = Entity::null()) const -> RaycastHit;
    [[nodiscard]] auto overlapSphere(const glm::vec3& center, float radius,
                                     Entity ignoreEntity = Entity::null()) const -> std::vector<Entity>;

    auto drainTriggerEvents() -> std::vector<TriggerEvent>;
    auto drainCollisionEvents() -> std::vector<CollisionEvent>;

   private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace onora
