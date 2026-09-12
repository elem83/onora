#pragma once
#include <glm/glm.hpp>
#include <string>
struct MeshRendererComponent {
    int meshIndex{-1};
    uint32_t materialIndex{0};
    glm::vec3 aabbMin{0.0f};
    glm::vec3 aabbMax{0.0f};
    bool hasBounds{false};
};
struct MeshModelRef {
    std::string path;
};
struct MeshPrimitiveRef {
    std::string primitive{"cube"};
    glm::vec3 halfExtents{0.5f};
    glm::vec2 halfExtents2{0.5f, 0.5f};
};
struct LightComponent {
    enum class Type : uint8_t { DIRECTIONAL = 0, POINT = 1, SPOT = 2 };
    Type type{Type::POINT};
    glm::vec3 color{1.0f};
    float intensity{1.0f};
    glm::vec3 direction{0.0f, -1.0f, 0.0f};
    float range{20.0f};
};
