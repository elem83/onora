#pragma once

#include <cstdint>

#include "runtime/ecs.hpp"

#include <blutmond.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <memory>
#include <string>
#include <vector>

namespace onora {

class Script;

enum class BodyMotion : uint8_t {
    None,
    Static,
    Dynamic,
    Kinematic,
};

enum class ColliderShape : uint8_t {
    Box,
    Sphere,
    Capsule,
    Cylinder,
    Mesh,
};

struct SpawnedInstance {
    blutmond::scene::InstanceHandle handle{};
    glm::mat4 localWorld{1.0F};
};

struct NameComponent {
    std::string name = "Entity";
};

struct TransformComponent {
    glm::vec3 position{0.0F, 0.0F, 0.0F};
    glm::vec3 rotationDeg{0.0F, 0.0F, 0.0F};
    glm::vec3 scale{1.0F, 1.0F, 1.0F};
    glm::mat4 worldMatrix{1.0F};

    [[nodiscard]] auto localMatrix() const -> glm::mat4 {
        glm::mat4 m{1.0F};
        m = glm::translate(m, position);
        m = glm::rotate(m, glm::radians(rotationDeg.y), glm::vec3{0.0F, 1.0F, 0.0F});
        m = glm::rotate(m, glm::radians(rotationDeg.x), glm::vec3{1.0F, 0.0F, 0.0F});
        m = glm::rotate(m, glm::radians(rotationDeg.z), glm::vec3{0.0F, 0.0F, 1.0F});
        m = glm::scale(m, scale);
        return m;
    }
};

struct HierarchyComponent {
    Entity parent = Entity::null();
    std::vector<Entity> children;
};

struct MeshComponent {
    std::string asset;
    bool visible = true;
    bool castShadows = true;
    std::vector<SpawnedInstance> instances;
};

struct BakedMeshComponent {
    std::string asset;
    bool visible = true;
    uint32_t sourceTriangles = 0;
    uint32_t bakedTriangles = 0;
};

enum class AnimationMode : uint8_t {
    Loop,
    Once,
    PingPong,
};

inline auto toBlutmondMode(const AnimationMode mode) -> blutmond::AnimMode {
    switch (mode) {
        case AnimationMode::Once:
            return blutmond::AnimMode::Once;
        case AnimationMode::PingPong:
            return blutmond::AnimMode::PingPong;
        case AnimationMode::Loop:
        default:
            return blutmond::AnimMode::Loop;
    }
}

enum class AnimationState : uint8_t {
    Playing,
    Paused,
    Stopped,
};

struct AnimationComponent {
    std::string clip;
    AnimationMode mode = AnimationMode::Loop;
    float speed = 1.0F;
    std::string blendClip;
    float blendWeight = 0.0F;
    float rootMotion = 0.0F;
    AnimationState state = AnimationState::Playing;
    bool dirty = true;
    float seekTime = -1.0F;
};

struct PointLightComponent {
    glm::vec3 color{1.0F, 0.95F, 0.9F};
    float intensity = 10.0F;
    float radius = 10.0F;
    blutmond::scene::LightHandle handle{};
};

enum class FogVolumeShape : uint8_t {
    Box = 0,
    Sphere = 1,
    Cylinder = 2,
};

struct FogVolumeComponent {
    glm::vec3 color{0.82F, 0.86F, 0.92F};
    float density = 0.05F;
    glm::vec3 emission{0.0F, 0.0F, 0.0F};
    float anisotropy = 0.65F;
    float edgeFalloff = 0.2F;
    float heightFalloff = 0.5F;
    float baseHeight = 0.0F;
    float noiseStrength = 0.0F;
    float noiseScale = 1.0F;
    glm::vec3 noiseSpeed{0.0F, 0.0F, 0.0F};
    float blend = 1.0F;
    FogVolumeShape shape = FogVolumeShape::Box;
    bool additive = true;
    bool useHeightFalloff = false;
    bool useNoise = false;
    uint32_t handle = UINT32_MAX;
};

struct RigidBodyComponent {
    BodyMotion motion = BodyMotion::None;
    float mass = 1.0F;
    float restitution = 0.25F;
    float friction = 0.6F;
    bool lockRotationX = false;
    bool lockRotationY = false;
    bool lockRotationZ = false;
};

struct ColliderComponent {
    ColliderShape shape = ColliderShape::Box;
    glm::vec3 halfExtents{0.5F, 0.5F, 0.5F};
    float radius = 0.5F;
    float halfHeight = 0.5F;
    glm::vec3 offset{0.0F, 0.0F, 0.0F};
    bool isTrigger = false;
};

struct CameraComponent {
    float fovDeg = 60.0F;
    bool active = true;
};

struct ScriptSlot {
    std::string typeName;
    bool enabled = true;
    bool started = false;
    std::shared_ptr<Script> instance;
};

struct ScriptComponent {
    std::vector<ScriptSlot> slots;
};

}  // namespace onora
