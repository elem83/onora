#pragma once
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <string_view>

struct NameComponent {
    std::string_view name;
};

struct TransformComponent {
    glm::mat4 local{1.0f};
    glm::mat4 world{1.0f};
};

struct MeshComponent {
    int meshIndex{-1};
    int materialIndex{-1};
};

struct TagComponent {
    uint32_t tag{0};
};
