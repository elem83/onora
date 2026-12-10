#pragma once

#include <cstdint>

#include "runtime/components.hpp"
#include "runtime/ecs.hpp"

#include <blutmond.hpp>
#include <glm/glm.hpp>
#include <imgui.h>

namespace onora::editor {

enum class SelectionKind : uint8_t {
    Entity,
    Light,
    SunLight,
    Camera,
};

struct PickResult {
    bool hit = false;
    SelectionKind kind = SelectionKind::Entity;
    Entity entity = Entity::null();
    float distance = 0.0F;
};

void screenPointToWorldRay(ImVec2 screenPos, ImVec2 viewportOrigin, ImVec2 viewportSize, const blutmond::Camera& camera,
                           glm::vec3& outOrigin, glm::vec3& outDir);

[[nodiscard]] auto pickSceneEntity(const World& world, const glm::vec3& rayOrigin, const glm::vec3& rayDir)
    -> PickResult;

void drawViewportWireframes(ImDrawList* dl, ImVec2 viewportOrigin, ImVec2 viewportSize, const blutmond::Camera& camera,
                            const World& world, Entity selectedEntity, SelectionKind selectionKind,
                            bool drawAllColliders);

}  // namespace onora::editor
