#pragma once
#include <glm/glm.hpp>
struct RigidbodyComponent {
    enum class Shape : uint8_t { BOX = 0, SPHERE = 1 };
    Shape shape{Shape::BOX};
    glm::vec3 halfExtents{0.5f};
    float radius{0.5f};
    bool isStatic{false};
    bool isKinematic{false};
    float restitution{0.3f};
    float friction{0.5f};
    float mass{1.0f};
};
struct PhysicsBodyComponent {
    uint32_t bodyId{0xFFFFFFFFu};
    bool isValid{false};
};
