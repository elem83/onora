#include "editor/viewport_overlay.hpp"

#include <cmath>

#include <algorithm>
#include <array>
#include <limits>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/matrix_transform.hpp>

namespace onora::editor {

namespace {

auto intersectRayAABB(const glm::vec3& ro, const glm::vec3& rd, const glm::vec3& boxMin, const glm::vec3& boxMax,
                      float& outT) -> bool {
    float tMin = 0.0F;
    float tMax = std::numeric_limits<float>::max();

    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(rd[axis]) < 1e-7F) {
            if (ro[axis] < boxMin[axis] || ro[axis] > boxMax[axis]) {
                return false;
            }
            continue;
        }
        const float invD = 1.0F / rd[axis];
        float t0 = (boxMin[axis] - ro[axis]) * invD;
        float t1 = (boxMax[axis] - ro[axis]) * invD;
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        if (tMax < tMin) {
            return false;
        }
    }
    outT = tMin;
    return true;
}

auto intersectRaySphere(const glm::vec3& ro, const glm::vec3& rd, const glm::vec3& center, const float radius,
                        float& outT) -> bool {
    const glm::vec3 oc = ro - center;
    const float b = glm::dot(oc, rd);
    const float c = glm::dot(oc, oc) - (radius * radius);
    const float disc = (b * b) - c;
    if (disc < 0.0F) {
        return false;
    }
    const float sqrtDisc = std::sqrt(disc);
    float t = -b - sqrtDisc;
    if (t < 0.0F) {
        t = -b + sqrtDisc;
    }
    if (t < 0.0F) {
        return false;
    }
    outT = t;
    return true;
}

auto standardViewProj(const blutmond::Camera& camera, const float aspect) -> glm::mat4 {
    const CameraInfo info = camera.info(aspect);
    glm::mat4 proj = info.proj;
    proj[1][1] = -proj[1][1];
    return proj * info.view;
}

auto projectPoint(const glm::vec3& worldPos, const glm::mat4& viewProj, const ImVec2 origin, const ImVec2 size,
                  ImVec2& outScreen) -> bool {
    const glm::vec4 clip = viewProj * glm::vec4{worldPos, 1.0F};
    if (clip.w <= 1e-4F) {
        return false;
    }
    const glm::vec3 ndc = glm::vec3{clip} / clip.w;
    outScreen.x = origin.x + ((ndc.x * 0.5F + 0.5F) * size.x);
    outScreen.y = origin.y + ((0.5F - (ndc.y * 0.5F)) * size.y);
    return true;
}

void drawLine3D(ImDrawList* dl, const glm::mat4& viewProj, const ImVec2 origin, const ImVec2 size, const glm::vec3& a,
                const glm::vec3& b, const ImU32 color, const float thickness = 1.5F) {
    const glm::vec4 ca = viewProj * glm::vec4{a, 1.0F};
    const glm::vec4 cb = viewProj * glm::vec4{b, 1.0F};
    if (ca.w <= 1e-3F && cb.w <= 1e-3F) {
        return;
    }
    glm::vec4 pa = ca;
    glm::vec4 pb = cb;
    if (pa.w <= 1e-3F) {
        const float t = (1e-3F - pa.w) / (pb.w - pa.w);
        pa = glm::mix(pa, pb, t);
    } else if (pb.w <= 1e-3F) {
        const float t = (1e-3F - pb.w) / (pa.w - pb.w);
        pb = glm::mix(pb, pa, t);
    }
    const glm::vec3 ndca = glm::vec3{pa} / pa.w;
    const glm::vec3 ndcb = glm::vec3{pb} / pb.w;
    const ImVec2 sa{origin.x + ((ndca.x * 0.5F + 0.5F) * size.x), origin.y + ((0.5F - (ndca.y * 0.5F)) * size.y)};
    const ImVec2 sb{origin.x + ((ndcb.x * 0.5F + 0.5F) * size.x), origin.y + ((0.5F - (ndcb.y * 0.5F)) * size.y)};
    dl->AddLine(sa, sb, color, thickness);
}

void drawBoxWireframe(ImDrawList* dl, const glm::mat4& viewProj, const ImVec2 origin, const ImVec2 size,
                      const glm::mat4& worldMat, const glm::vec3& center, const glm::vec3& halfExtents,
                      const ImU32 color, const float thickness) {
    static constexpr std::array<glm::vec3, 8> kSigns{{
        {-1.0F, -1.0F, -1.0F},
        {1.0F, -1.0F, -1.0F},
        {1.0F, 1.0F, -1.0F},
        {-1.0F, 1.0F, -1.0F},
        {-1.0F, -1.0F, 1.0F},
        {1.0F, -1.0F, 1.0F},
        {1.0F, 1.0F, 1.0F},
        {-1.0F, 1.0F, 1.0F},
    }};
    static constexpr std::array<std::pair<int, int>, 12> kEdges{{
        {0, 1},
        {1, 2},
        {2, 3},
        {3, 0},
        {4, 5},
        {5, 6},
        {6, 7},
        {7, 4},
        {0, 4},
        {1, 5},
        {2, 6},
        {3, 7},
    }};

    std::array<glm::vec3, 8> corners{};
    for (size_t i = 0; i < 8; ++i) {
        const glm::vec3 local = center + (kSigns[i] * halfExtents);
        corners[i] = glm::vec3{worldMat * glm::vec4{local, 1.0F}};
    }
    for (const auto& [a, b] : kEdges) {
        drawLine3D(dl, viewProj, origin, size, corners[static_cast<size_t>(a)], corners[static_cast<size_t>(b)], color,
                   thickness);
    }
}

void drawCircle3D(ImDrawList* dl, const glm::mat4& viewProj, const ImVec2 origin, const ImVec2 size,
                  const glm::vec3& center, const glm::vec3& axisA, const glm::vec3& axisB, const float radius,
                  const ImU32 color, const float thickness, const int segments = 24) {
    constexpr float kTwoPi = 6.28318530718F;
    glm::vec3 prev = center + (axisA * radius);
    for (int i = 1; i <= segments; ++i) {
        const float angle = (kTwoPi * static_cast<float>(i)) / static_cast<float>(segments);
        const glm::vec3 curr = center + (axisA * (std::cos(angle) * radius)) + (axisB * (std::sin(angle) * radius));
        drawLine3D(dl, viewProj, origin, size, prev, curr, color, thickness);
        prev = curr;
    }
}

}  // namespace

void screenPointToWorldRay(const ImVec2 screenPos, const ImVec2 viewportOrigin, const ImVec2 viewportSize,
                           const blutmond::Camera& camera, glm::vec3& outOrigin, glm::vec3& outDir) {
    const float w = std::max(viewportSize.x, 1.0F);
    const float h = std::max(viewportSize.y, 1.0F);
    const float aspect = w / h;

    const float ndcX = ((2.0F * (screenPos.x - viewportOrigin.x)) / w) - 1.0F;
    const float ndcY = 1.0F - ((2.0F * (screenPos.y - viewportOrigin.y)) / h);

    const glm::mat4 invViewProj = glm::inverse(standardViewProj(camera, aspect));
    glm::vec4 nearClip = invViewProj * glm::vec4{ndcX, ndcY, 0.99F, 1.0F};
    glm::vec4 farClip = invViewProj * glm::vec4{ndcX, ndcY, 0.25F, 1.0F};
    if (std::abs(nearClip.w) > 1e-6F) {
        nearClip /= nearClip.w;
    }
    if (std::abs(farClip.w) > 1e-6F) {
        farClip /= farClip.w;
    }

    outOrigin = camera.position;
    glm::vec3 dir = glm::vec3{farClip} - glm::vec3{nearClip};
    const float len = glm::length(dir);
    if (len > 1e-6F) {
        dir /= len;
    } else {
        dir = camera.forward();
    }
    if (glm::dot(dir, camera.forward()) < 0.0F) {
        dir = -dir;
    }
    outDir = dir;
}

auto pickSceneEntity(const World& world, const glm::vec3& rayOrigin, const glm::vec3& rayDir) -> PickResult {
    PickResult best;
    float closestT = std::numeric_limits<float>::max();

    for (const auto& [e, xf] : world.query<const TransformComponent, Without<CameraComponent>>()) {
        if (world.has<PointLightComponent>(e) && !world.has<MeshComponent>(e)) {
            float lightT = 0.0F;
            if (intersectRaySphere(rayOrigin, rayDir, xf.position, 0.35F, lightT) && lightT < closestT) {
                closestT = lightT;
                best = PickResult{
                    .hit = true,
                    .kind = SelectionKind::Light,
                    .entity = e,
                    .distance = lightT,
                };
            }
            continue;
        }

        const bool hasMesh = world.has<MeshComponent>(e);
        const auto* col = world.tryGet<ColliderComponent>(e);
        if (!hasMesh && col == nullptr) {
            float emptyT = 0.0F;
            if (intersectRaySphere(rayOrigin, rayDir, xf.position, 0.35F, emptyT) && emptyT < closestT) {
                closestT = emptyT;
                best = PickResult{
                    .hit = true,
                    .kind = SelectionKind::Entity,
                    .entity = e,
                    .distance = emptyT,
                };
            }
            continue;
        }

        const glm::mat4 worldMat = xf.localMatrix();
        const glm::mat4 invMat = glm::inverse(worldMat);
        const glm::vec3 localRo = glm::vec3{invMat * glm::vec4{rayOrigin, 1.0F}};
        const glm::vec3 localRd = glm::vec3{invMat * glm::vec4{rayDir, 0.0F}};

        glm::vec3 localHalf{0.5F, 0.5F, 0.5F};
        glm::vec3 localCenter{0.0F};
        if (!hasMesh && col != nullptr) {
            localCenter = col->offset;
            if (col->shape == ColliderShape::Sphere) {
                localHalf = glm::vec3{col->radius};
            } else if (col->shape == ColliderShape::Capsule || col->shape == ColliderShape::Cylinder) {
                localHalf = glm::vec3{col->radius, col->halfHeight + col->radius, col->radius};
            } else {
                localHalf = col->halfExtents;
            }
        }

        float localT = 0.0F;
        if (intersectRayAABB(localRo, localRd, localCenter - localHalf, localCenter + localHalf, localT)) {
            const glm::vec3 worldHit = glm::vec3{worldMat * glm::vec4{localRo + (localRd * localT), 1.0F}};
            const float worldDist = glm::length(worldHit - rayOrigin);
            if (worldDist < closestT) {
                closestT = worldDist;
                best = PickResult{
                    .hit = true,
                    .kind = SelectionKind::Entity,
                    .entity = e,
                    .distance = worldDist,
                };
            }
        }
    }

    return best;
}

void drawViewportWireframes(ImDrawList* dl, const ImVec2 viewportOrigin, const ImVec2 viewportSize,
                            const blutmond::Camera& camera, const World& world, const Entity selectedEntity,
                            const SelectionKind selectionKind, const bool drawAllColliders) {
    if (dl == nullptr || viewportSize.x < 16.0F || viewportSize.y < 16.0F) {
        return;
    }

    const float aspect = viewportSize.x / viewportSize.y;
    const glm::mat4 viewProj = standardViewProj(camera, aspect);
    const glm::vec3 camRight = glm::normalize(glm::cross(camera.forward(), glm::vec3{0.0F, 1.0F, 0.0F}));
    const glm::vec3 camUp = glm::normalize(glm::cross(camRight, camera.forward()));

    dl->PushClipRect(viewportOrigin, ImVec2{viewportOrigin.x + viewportSize.x, viewportOrigin.y + viewportSize.y},
                     true);

    for (const auto& [e, xf] : world.query<const TransformComponent, Without<CameraComponent>>()) {
        const bool isSelected = (e == selectedEntity);

        if (const auto* light = world.tryGet<PointLightComponent>(e);
            light != nullptr && !world.has<MeshComponent>(e)) {
            ImVec2 pt;
            if (projectPoint(xf.position, viewProj, viewportOrigin, viewportSize, pt)) {
                const ImU32 iconCol = (isSelected && selectionKind == SelectionKind::Light)
                                          ? IM_COL32(255, 220, 90, 255)
                                          : IM_COL32(255, 195, 70, 180);
                dl->AddCircle(pt, isSelected ? 7.0F : 5.0F, iconCol, 12, 1.6F);
                dl->AddCircleFilled(pt, 2.5F, iconCol);
            }
            if (isSelected && selectionKind == SelectionKind::Light) {
                drawCircle3D(dl, viewProj, viewportOrigin, viewportSize, xf.position, camRight, camUp, light->radius,
                             IM_COL32(255, 210, 80, 110), 1.2F, 36);
            }
            continue;
        }

        const auto* col = world.tryGet<ColliderComponent>(e);
        const auto* rb = world.tryGet<RigidBodyComponent>(e);
        const bool isTrigger = (col != nullptr && col->isTrigger);

        if (!isSelected && !drawAllColliders && !isTrigger) {
            continue;
        }

        const glm::mat4 worldMat = xf.localMatrix();
        if (col != nullptr && rb != nullptr && rb->motion != BodyMotion::None) {
            ImU32 wireCol = IM_COL32(90, 210, 255, isSelected ? 230 : 120);
            if (isTrigger) {
                wireCol = IM_COL32(80, 240, 130, isSelected ? 240 : 140);
            } else if (rb->motion == BodyMotion::Dynamic) {
                wireCol = IM_COL32(255, 170, 70, isSelected ? 235 : 120);
            } else if (rb->motion == BodyMotion::Kinematic) {
                wireCol = IM_COL32(210, 120, 255, isSelected ? 235 : 120);
            }
            const float thick = isSelected ? 2.0F : 1.1F;

            const glm::vec3 absScale = glm::max(glm::abs(xf.scale), glm::vec3{0.01F});
            const glm::mat4 noScaleMat =
                glm::translate(glm::mat4{1.0F}, xf.position) *
                glm::rotate(glm::mat4{1.0F}, glm::radians(xf.rotationDeg.y), glm::vec3{0.0F, 1.0F, 0.0F}) *
                glm::rotate(glm::mat4{1.0F}, glm::radians(xf.rotationDeg.x), glm::vec3{1.0F, 0.0F, 0.0F}) *
                glm::rotate(glm::mat4{1.0F}, glm::radians(xf.rotationDeg.z), glm::vec3{0.0F, 0.0F, 1.0F});
            const glm::vec3 offset = col->offset * absScale;
            const glm::vec3 worldCenter = glm::vec3{noScaleMat * glm::vec4{offset, 1.0F}};

            const glm::vec3 axisX = glm::normalize(glm::vec3{noScaleMat[0]});
            const glm::vec3 axisY = glm::normalize(glm::vec3{noScaleMat[1]});
            const glm::vec3 axisZ = glm::normalize(glm::vec3{noScaleMat[2]});

            if (col->shape == ColliderShape::Sphere) {
                const float r = std::max(col->radius * std::max({absScale.x, absScale.y, absScale.z}), 0.05F);
                drawCircle3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter, axisX, axisY, r, wireCol, thick);
                drawCircle3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter, axisX, axisZ, r, wireCol, thick);
                drawCircle3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter, axisY, axisZ, r, wireCol, thick);
            } else if (col->shape == ColliderShape::Capsule || col->shape == ColliderShape::Cylinder) {
                const float r = std::max(col->radius * std::max(absScale.x, absScale.z), 0.05F);
                const float hh = std::max(col->halfHeight * absScale.y, 0.05F);
                const glm::vec3 topCenter = worldCenter + (axisY * hh);
                const glm::vec3 botCenter = worldCenter - (axisY * hh);
                drawCircle3D(dl, viewProj, viewportOrigin, viewportSize, topCenter, axisX, axisZ, r, wireCol, thick);
                drawCircle3D(dl, viewProj, viewportOrigin, viewportSize, botCenter, axisX, axisZ, r, wireCol, thick);
                drawLine3D(dl, viewProj, viewportOrigin, viewportSize, topCenter + (axisX * r), botCenter + (axisX * r),
                           wireCol, thick);
                drawLine3D(dl, viewProj, viewportOrigin, viewportSize, topCenter - (axisX * r), botCenter - (axisX * r),
                           wireCol, thick);
                drawLine3D(dl, viewProj, viewportOrigin, viewportSize, topCenter + (axisZ * r), botCenter + (axisZ * r),
                           wireCol, thick);
                drawLine3D(dl, viewProj, viewportOrigin, viewportSize, topCenter - (axisZ * r), botCenter - (axisZ * r),
                           wireCol, thick);
                if (col->shape == ColliderShape::Capsule) {
                    const float totalHh = hh + r;
                    drawLine3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter + (axisY * totalHh),
                               topCenter + (axisX * r), wireCol, thick);
                    drawLine3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter + (axisY * totalHh),
                               topCenter - (axisX * r), wireCol, thick);
                    drawLine3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter - (axisY * totalHh),
                               botCenter + (axisX * r), wireCol, thick);
                    drawLine3D(dl, viewProj, viewportOrigin, viewportSize, worldCenter - (axisY * totalHh),
                               botCenter - (axisX * r), wireCol, thick);
                }
            } else {
                const glm::vec3 he = glm::max(col->halfExtents * absScale, glm::vec3{0.05F});
                drawBoxWireframe(dl, viewProj, viewportOrigin, viewportSize, noScaleMat, offset, he, wireCol, thick);
            }
        } else if (isSelected) {
            drawBoxWireframe(dl, viewProj, viewportOrigin, viewportSize, worldMat, glm::vec3{0.0F}, glm::vec3{0.5F},
                             IM_COL32(255, 255, 255, 190), 1.5F);
        }
    }

    dl->PopClipRect();
}

}  // namespace onora::editor
