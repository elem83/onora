#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

static constexpr uint32_t INVALID_TEXTURE_INDEX = UINT32_MAX;
static constexpr uint32_t MAX_BINDLESS_TEXTURES = 4096;

using MaterialHandle = uint32_t;

enum class AlphaMode : std::uint8_t { OPAQUE_ = 0, MASK = 1, BLEND = 2 };  // NOLINT(readability-identifier-naming)

struct PbrMaterial {
    uint32_t albedoTexture = INVALID_TEXTURE_INDEX;
    uint32_t metallicRoughnessTexture = INVALID_TEXTURE_INDEX;
    uint32_t normalTexture = INVALID_TEXTURE_INDEX;
    uint32_t occlusionTexture = INVALID_TEXTURE_INDEX;
    uint32_t emissiveTexture = INVALID_TEXTURE_INDEX;
    uint32_t transmissionTexture = INVALID_TEXTURE_INDEX;

    glm::vec4 albedoFactor = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    glm::vec3 emissiveFactor = {0.0f, 0.0f, 0.0f};
    float emissiveStrength = 1.0f;
    float transmissionFactor = 0.0f;
    AlphaMode alphaMode = AlphaMode::OPAQUE_;
    float alphaCutoff = 0.5f;
};

struct MaterialGpuData {
    glm::vec4 albedoFactor;         // offset 0
    glm::vec4 emissiveAndStrength;  // offset 16: xyz=emissiveFactor, w=emissiveStrength
    glm::vec4 pbrFactors;           // offset 32: x=metallic, y=roughness, z=normalScale, w=occlusion
    glm::uvec4 textureIndices;      // offset 48: x=albedo, y=metallicRoughness, z=normal, w=occlusion
    uint32_t emissiveTexture;       // offset 64
    float alphaMode;                // offset 68
    float alphaCutoff;              // offset 72
    float transmissionFactor;       // offset 76
    uint32_t transmissionTexture;   // offset 80
    float _pad0;                    // offset 84
    float _pad1;                    // offset 88
    float _pad2;                    // offset 92

    static auto fromPbrMaterial(const PbrMaterial& mat) -> MaterialGpuData {
        return {
            .albedoFactor = mat.albedoFactor,
            .emissiveAndStrength = {mat.emissiveFactor.x, mat.emissiveFactor.y, mat.emissiveFactor.z,
                                    mat.emissiveStrength},
            .pbrFactors = {mat.metallicFactor, mat.roughnessFactor, mat.normalScale, mat.occlusionStrength},
            .textureIndices = {mat.albedoTexture, mat.metallicRoughnessTexture, mat.normalTexture,
                               mat.occlusionTexture},
            .emissiveTexture = mat.emissiveTexture,
            .alphaMode = static_cast<float>(static_cast<uint32_t>(mat.alphaMode)),
            .alphaCutoff = mat.alphaCutoff,
            .transmissionFactor = mat.transmissionFactor,
            .transmissionTexture = mat.transmissionTexture,
        };
    }
};

static_assert(sizeof(MaterialGpuData) == 96, "MaterialGpuData must be 96 bytes for std430 SSBO alignment");
static_assert(offsetof(MaterialGpuData, albedoFactor) == 0);
static_assert(offsetof(MaterialGpuData, emissiveAndStrength) == 16);
static_assert(offsetof(MaterialGpuData, pbrFactors) == 32);
static_assert(offsetof(MaterialGpuData, textureIndices) == 48);
static_assert(offsetof(MaterialGpuData, emissiveTexture) == 64);
static_assert(offsetof(MaterialGpuData, transmissionFactor) == 76);
