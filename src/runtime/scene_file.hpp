#pragma once

#include <cstdint>

#include "runtime/components.hpp"

#include <blutmond.hpp>
#include "runtime/materials/graph.hpp"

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

struct SceneFogVolume {
    std::string name = "Fog Volume";
    glm::vec3 position{0.0F, 1.5F, 0.0F};
    glm::vec3 rotationDeg{0.0F, 0.0F, 0.0F};
    glm::vec3 scale{2.0F, 2.0F, 2.0F};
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
    float sunIntensity = 1.0F;
    float ambient = 1.0F;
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
    bool srgb = false;
};

struct SceneShaderPost {
    std::string path;
    std::string name;
    std::vector<SceneShaderParam> params;
    std::vector<SceneShaderTexture> textures;
};

struct SceneShaderFeature {
    std::string name;
    bool value = true;
};

struct SceneMaterialAsset {
    std::string name;
    std::string shader;
    std::vector<SceneShaderParam> params;
    std::vector<SceneShaderTexture> textures;
    std::vector<SceneShaderFeature> features;
    materials::MaterialGraph graph;
};

struct SceneMaterialInstance {
    std::string name;
    std::string parent;
    std::vector<SceneShaderParam> params;
    std::vector<SceneShaderTexture> textures;
    std::vector<SceneShaderFeature> features;
};

struct SceneShaderBinding {
    std::string shader;
    std::string materialAsset;
    std::vector<std::string> entities;
    std::vector<std::string> materials;
    std::vector<SceneShaderParam> params;
    std::vector<SceneShaderTexture> textures;
    std::vector<SceneShaderFeature> features;
};

struct SceneShaders {
    std::string vertex;
    std::string material;
    std::vector<SceneShaderParam> vertexParams;
    std::vector<SceneShaderParam> materialParams;
    std::vector<SceneShaderTexture> vertexTextures;
    std::vector<SceneShaderTexture> materialTextures;
    std::vector<SceneShaderPost> posts;
    std::vector<SceneMaterialAsset> materials;
    std::vector<SceneShaderBinding> bindings;

    auto empty() const -> bool {
        return vertex.empty() && material.empty() && posts.empty() && materials.empty() && bindings.empty();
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
    std::vector<SceneFogVolume> fogVolumes;
};

auto loadSceneFile(const std::filesystem::path& path) -> std::expected<SceneData, std::string>;
auto saveSceneFile(const std::filesystem::path& path, const SceneData& scene) -> bool;
auto loadMaterialAsset(const std::filesystem::path& path) -> std::expected<SceneMaterialAsset, std::string>;
auto saveMaterialAsset(const std::filesystem::path& path, const SceneMaterialAsset& asset) -> bool;
auto loadMaterialInstance(const std::filesystem::path& path) -> std::expected<SceneMaterialInstance, std::string>;
auto saveMaterialInstance(const std::filesystem::path& path, const SceneMaterialInstance& instance) -> bool;

}  // namespace onora
