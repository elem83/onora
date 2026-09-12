#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
struct NameComponent {
    std::string name;
};
struct TransformComponent {
    glm::vec3 position{0.0f};
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 scale{1.0f};
    glm::mat4 world{1.0f};
    entt::entity parent{entt::null};
    [[nodiscard]] auto localMatrix() const -> glm::mat4 {
        glm::mat4 t = glm::translate(glm::mat4(1.0f), position);
        glm::mat4 r = glm::mat4_cast(rotation);
        glm::mat4 s = glm::scale(glm::mat4(1.0f), scale);
        return t * r * s;
    }
};
struct HierarchyComponent {
    entt::entity parent{entt::null};
    std::vector<entt::entity> children;
};
struct SceneOwnedTag {};
struct DontDestroyOnLoadTag {};
struct IdComponent {
    uint64_t id{0};
};
struct TagComponent {
    std::string tag;
};
