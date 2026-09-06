#pragma once
#include <cstdint>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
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

struct MeshRendererComponent {
    int meshIndex{-1};
    uint32_t materialIndex{0};
    glm::vec3 aabbMin{0.0f};
    glm::vec3 aabbMax{0.0f};
    bool hasBounds{false};
};

struct LightComponent {
    enum class Type : uint8_t { Directional = 0, Point = 1, Spot = 2 };  // NOLINT(readability-identifier-naming)
    Type type{Type::Point};                                              // NOLINT(readability-identifier-naming)
    glm::vec3 color{1.0f};
    float intensity{1.0f};
    glm::vec3 direction{0.0f, -1.0f, 0.0f};
    float range{20.0f};
};

struct CameraComponent {
    float fov{60.0f};
    float nearPlane{0.1f};
    float farPlane{100.0f};
};

struct RigidbodyComponent {
    enum class Shape : uint8_t { Box = 0, Sphere = 1 };  // NOLINT(readability-identifier-naming)
    Shape shape{Shape::Box};                             // NOLINT(readability-identifier-naming)
    glm::vec3 halfExtents{0.5f};
    float radius{0.5f};
    bool isStatic{false};
    bool isKinematic{false};
    float restitution{0.3f};
    float friction{0.5f};
    float mass{1.0f};
};

struct TagComponent {
    std::string tag;
};

struct PhysicsBodyComponent {
    uint32_t bodyId{0xFFFFFFFFu};
    bool isValid{false};
};

struct SceneOwnedTag {};
struct ActiveCameraTag {};
struct CameraController {
    enum class Mode : uint8_t { FPS = 0, Orbit = 1, Fixed = 2 };  // NOLINT(readability-identifier-naming)
    float yaw{-90.0f};
    float pitch{0.0f};
    float speed{3.0f};
    float sensitivity{0.1f};
    Mode mode{Mode::FPS};
};

struct CameraShake {
    float intensity{0.0f};
    float duration{0.0f};
    float elapsed{0.0f};
    float frequency{25.0f};
};
