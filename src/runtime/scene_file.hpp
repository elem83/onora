#pragma once

#include <cstdint>

#include "runtime/components.hpp"

#include <blutmond.hpp>
#include <expected>
#include <filesystem>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace onora {

struct SceneEntity {
    std::string name = "Entity";
    std::string asset;
    glm::vec3 position{0.0F, 0.0F, 0.0F};
    glm::vec3 rotationDeg{0.0F, 0.0F, 0.0F};
    glm::vec3 scale{1.0F, 1.0F, 1.0F};
    bool visible = true;
    bool castShadows = true;

    BodyMotion motion = BodyMotion::None;
    ColliderShape colliderShape = ColliderShape::Box;
    glm::vec3 colliderHalfExtents{0.5F, 0.5F, 0.5F};
    float colliderRadius = 0.5F;
    float colliderHalfHeight = 0.5F;
    glm::vec3 colliderOffset{0.0F, 0.0F, 0.0F};
    float mass = 1.0F;
    float restitution = 0.25F;
    float friction = 0.6F;
    bool lockRotationX = false;
    bool lockRotationY = false;
    bool lockRotationZ = false;
    bool isTrigger = false;

    bool hasBakedMesh = false;
    std::string bakedAsset;
    bool bakedVisible = true;
    uint32_t bakedSourceTriangles = 0;
    uint32_t bakedTriangles = 0;

    bool hasAnimation = false;
    std::string animClip;
    AnimationMode animMode = AnimationMode::Loop;
    float animSpeed = 1.0F;
    std::string animBlendClip;
    float animBlendWeight = 0.0F;
    float animRootMotion = 0.0F;
    AnimationState animState = AnimationState::Playing;

    std::vector<std::string> scripts;
    std::vector<SpawnedInstance> instances;

    auto worldMatrix() const -> glm::mat4;
};

struct SceneLight {
    std::string name = "Point Light";
    glm::vec3 position{0.0F, 2.0F, 0.0F};
    glm::vec3 color{1.0F, 0.95F, 0.9F};
    float intensity = 10.0F;
    float radius = 10.0F;
    blutmond::scene::LightHandle handle{};
};

struct SceneCamera {
    glm::vec3 position{1.8F, 1.2F, 2.2F};
    float yawDeg = -129.0F;
    float pitchDeg = -20.0F;
    float fovDeg = 60.0F;
    std::vector<std::string> scripts;
};

struct SceneEnvironment {
    float sunElevationDeg = 35.0F;
    float sunAzimuthDeg = 45.0F;
    float exposureEv = 0.0F;
    float bloomStrength = 0.05F;
};

struct SceneShaderParam {
    std::string name;
    std::vector<float> values;
};

struct SceneShaderTexture {
    std::string uniform;
    std::string path;
};

struct SceneShaderPost {
    std::string path;
    std::string name;
    std::vector<SceneShaderParam> params;
    std::vector<SceneShaderTexture> textures;
};

struct SceneShaders {
    std::string vertex;
    std::string material;
    std::vector<SceneShaderParam> vertexParams;
    std::vector<SceneShaderParam> materialParams;
    std::vector<SceneShaderTexture> vertexTextures;
    std::vector<SceneShaderTexture> materialTextures;
    std::vector<SceneShaderPost> posts;

    auto empty() const -> bool {
        return vertex.empty() && material.empty() && posts.empty();
    }
};

struct SceneData {
    std::string name = "Untitled";
    std::string gameModule;
    SceneCamera camera;
    SceneEnvironment environment;
    SceneShaders shaders;
    std::vector<SceneEntity> entities;
    std::vector<SceneLight> lights;
};

auto loadSceneFile(const std::filesystem::path& path) -> std::expected<SceneData, std::string>;
auto saveSceneFile(const std::filesystem::path& path, const SceneData& scene) -> bool;

}  // namespace onora
