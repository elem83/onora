#pragma once
#include <glm/glm.hpp>

struct Velocity {
    glm::vec3 v{0.0f};
};
struct Lifetime {
    float remaining{5.0f};
};
struct PlayerTag {};
