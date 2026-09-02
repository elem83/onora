#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <numbers>

static constexpr uint32_t MAX_LIGHTS = 64;

enum class LightType : std::uint8_t { DIRECTIONAL = 0, POINT = 1 };

struct alignas(16) LightGpu {
    glm::vec4 positionAndType;    // xyz = position (point) or direction (dir), w = type
    glm::vec4 colorAndIntensity;  // rgb = color, a = intensity
    glm::vec4 directionAndRange;  // xyz = direction (for point: from pos to target), w = range
};

struct LightData {
    glm::vec4 ambientAndIntensity;  // rgb = ambient color, a = ambient intensity
    uint32_t lightCount;
    float _pad[3];
    LightGpu lights[MAX_LIGHTS];
};

struct DirectionalLight {
    glm::vec3 direction = {std::numbers::inv_sqrt3_v<float>, std::numbers::inv_sqrt3_v<float>,
                           std::numbers::inv_sqrt3_v<float>};
    glm::vec3 color = {1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;
};

struct PointLight {
    glm::vec3 position = {0.0f, 0.0f, 0.0f};
    glm::vec3 color = {1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
};
