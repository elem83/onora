#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <numbers>
struct RigidbodyComponent {
    enum class Shape : uint8_t { BOX = 0, SPHERE = 1, CAPSULE = 2, CYLINDER = 3 };
    Shape shape{Shape::BOX};
    glm::vec3 halfExtents{0.5f};
    float radius{0.5f};
    float height{1.0f};
    bool isStatic{false};
    bool isKinematic{false};
    bool isSensor{false};
    float restitution{0.3f};
    float friction{0.5f};
    float mass{1.0f};
    float linearDamping{0.08f};
    float angularDamping{0.45f};
    float gravityFactor{1.0f};
    bool allowSleeping{false};
};
struct PhysicsBodyComponent {
    uint32_t bodyId{0xFFFFFFFFu};
    bool isValid{false};
};
struct PhysicsConstraintComponent {
    enum class Type : uint8_t { FIXED = 0, POINT = 1, HINGE = 2, DISTANCE = 3, SLIDER = 4, CONE = 5 };
    Type type{Type::FIXED};
    entt::entity connected{entt::null};
    glm::vec3 point1{0.0f};
    glm::vec3 point2{0.0f};
    glm::vec3 axis1{0.0f, 1.0f, 0.0f};
    glm::vec3 axis2{0.0f, 1.0f, 0.0f};
    glm::vec3 normal1{1.0f, 0.0f, 0.0f};
    glm::vec3 normal2{1.0f, 0.0f, 0.0f};
    float limitsMin{-std::numbers::pi_v<float>};
    float limitsMax{std::numbers::pi_v<float>};
    float distanceMin{0.0f};
    float distanceMax{0.0f};
    bool enableLimits{false};
};
struct PhysicsConstraintHandle {
    uint32_t id{0xFFFFFFFFu};
    bool isValid{false};
};
