#pragma once
#include "renderer/buffer_manager.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <utility>
#include <vector>
auto makeVertex(glm::vec3 pos, glm::vec3 n, glm::vec2 uv) -> Vertex;
auto buildCube(const glm::vec3& halfExtents) -> std::pair<std::vector<Vertex>, std::vector<uint32_t>>;
auto buildPlane(const glm::vec2& halfExtents) -> std::pair<std::vector<Vertex>, std::vector<uint32_t>>;
