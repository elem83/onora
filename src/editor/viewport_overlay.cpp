#include "editor/viewport_overlay.hpp"
#include "runtime/mesh_primitives.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <simdjson.h>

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

struct PreviewMesh {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;
    std::vector<std::pair<uint32_t, uint32_t>> edges;
    bool valid = false;
};

auto previewMeshCache() -> std::unordered_map<std::string, PreviewMesh>& {
    static std::unordered_map<std::string, PreviewMesh> cache;
    return cache;
}

struct BakedScanState {
    float progress = 0.0F;
};

auto bakedScanStates() -> std::unordered_map<uint64_t, BakedScanState>& {
    static std::unordered_map<uint64_t, BakedScanState> states;
    return states;
}

auto loadPreviewMesh(const std::string& gltfPath) -> const PreviewMesh* {
    auto& cache = previewMeshCache();
    if (const auto it = cache.find(gltfPath); it != cache.end()) {
        return &it->second;
    }
    PreviewMesh& mesh = cache[gltfPath];

    simdjson::padded_string json;
    if (simdjson::padded_string::load(gltfPath).get(json) != simdjson::SUCCESS) {
        return &mesh;
    }
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(json).get(root) != simdjson::SUCCESS) {
        return &mesh;
    }
    std::string_view uriView;
    int64_t vertexCount = 0;
    int64_t indexCount = 0;
    simdjson::dom::array buffers;
    simdjson::dom::array accessors;
    if (root["buffers"].get(buffers) != simdjson::SUCCESS || root["accessors"].get(accessors) != simdjson::SUCCESS) {
        return &mesh;
    }
    size_t bufferIndex = 0;
    for (simdjson::dom::element buffer : buffers) {
        if (bufferIndex == 0) {
            (void)buffer["uri"].get(uriView);
        }
        ++bufferIndex;
    }
    size_t accessorIndex = 0;
    for (simdjson::dom::element accessor : accessors) {
        if (accessorIndex == 0) {
            (void)accessor["count"].get(vertexCount);
        } else if (accessorIndex == 1) {
            (void)accessor["count"].get(indexCount);
        }
        ++accessorIndex;
    }
    if (uriView.empty() || vertexCount <= 0 || indexCount <= 0) {
        return &mesh;
    }
    const std::filesystem::path binPath = std::filesystem::path{gltfPath}.parent_path() / std::string{uriView};
    std::ifstream bin(binPath, std::ios::binary);
    if (!bin) {
        return &mesh;
    }
    std::vector<char> bytes{std::istreambuf_iterator<char>{bin}, std::istreambuf_iterator<char>{}};
    const size_t positionsBytes = static_cast<size_t>(vertexCount) * sizeof(glm::vec3);
    if (bytes.size() < positionsBytes + static_cast<size_t>(indexCount) * sizeof(uint32_t)) {
        return &mesh;
    }
    mesh.positions.resize(static_cast<size_t>(vertexCount));
    mesh.indices.resize(static_cast<size_t>(indexCount));
    std::memcpy(mesh.positions.data(), bytes.data(), positionsBytes);
    std::memcpy(mesh.indices.data(), bytes.data() + positionsBytes,
                static_cast<size_t>(indexCount) * sizeof(uint32_t));
    mesh.edges.reserve(mesh.indices.size());
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const uint32_t a = mesh.indices[i];
        const uint32_t b = mesh.indices[i + 1];
        const uint32_t c = mesh.indices[i + 2];
        mesh.edges.emplace_back(std::min(a, b), std::max(a, b));
        mesh.edges.emplace_back(std::min(b, c), std::max(b, c));
        mesh.edges.emplace_back(std::min(c, a), std::max(c, a));
    }
    std::sort(mesh.edges.begin(), mesh.edges.end());
    mesh.edges.erase(std::unique(mesh.edges.begin(), mesh.edges.end()), mesh.edges.end());
    mesh.valid = true;
    return &mesh;
}

void drawBakedMeshWireframe(ImDrawList* dl, const glm::mat4& viewProj, const ImVec2 origin, const ImVec2 size,
                            const glm::mat4& worldMat, const PreviewMesh& mesh, const uint64_t entityRaw,
                            const bool isSelected, const bool visible) {
    auto& states = bakedScanStates();
    BakedScanState& scan = states[entityRaw];
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0F, 0.05F);
    const float target = visible ? 1.0F : 0.0F;
    const float step = dt / 1.4F;
    scan.progress =
        target > scan.progress ? std::min(target, scan.progress + step) : std::max(target, scan.progress - step);
    if (scan.progress <= 0.0F) {
        states.erase(entityRaw);
        return;
    }
    thread_local std::vector<ImVec2> screen;
    thread_local std::vector<char> screenValid;
    thread_local std::vector<float> vertexDist;
    thread_local std::vector<float> vertexGlow;
    thread_local std::vector<ImU32> vertexColors;
    const size_t vertexCount = mesh.positions.size();
    screen.assign(vertexCount, ImVec2{});
    screenValid.assign(vertexCount, 0);
    vertexDist.assign(vertexCount, 0.0F);
    vertexGlow.assign(vertexCount, 0.0F);
    vertexColors.assign(vertexCount, 0);
    const glm::vec3 center{worldMat[3]};
    float maxDist = 0.0F;
    for (size_t i = 0; i < vertexCount; ++i) {
        const glm::vec3 worldPos = glm::vec3{worldMat * glm::vec4{mesh.positions[i], 1.0F}};
        const float dist = glm::length(worldPos - center);
        vertexDist[i] = dist;
        maxDist = std::max(maxDist, dist);
        screenValid[i] = projectPoint(worldPos, viewProj, origin, size, screen[i]) ? 1 : 0;
    }
    const float scanRadius = scan.progress * maxDist;
    const float scanTime = static_cast<float>(ImGui::GetTime());
    const float settledAlpha = isSelected ? 200.0F : 150.0F;
    const bool settled = scan.progress >= 1.0F;
    for (size_t i = 0; i < vertexCount; ++i) {
        const float dist = vertexDist[i];
        const float behind = scanRadius - dist;
        const float frontGlow = std::exp(-std::abs(behind) / 2.5F);
        const float trail = behind > 0.0F ? std::exp(-behind / 6.0F) : 0.0F;
        const float glow = std::min(1.0F, frontGlow + 0.55F * trail);
        const float wave = settled ? 0.5F + 0.5F * std::sin(scanTime * 2.6F - dist * 0.35F) : 0.0F;
        const float flicker = 0.92F + 0.08F * std::sin(scanTime * 43.0F + dist * 17.3F);
        const float settledA = settledAlpha * (0.82F + 0.18F * wave) * flicker;
        vertexGlow[i] = frontGlow;
        vertexColors[i] = IM_COL32(static_cast<int>(80.0F + (120.0F * glow)), 255,
                                   static_cast<int>(170.0F + (85.0F * glow)),
                                   static_cast<int>(settledA + ((255.0F - settledA) * glow)));
    }
    const auto lerpColor = [](const ImU32 ca, const ImU32 cb) -> ImU32 {
        const int r = static_cast<int>(((ca & 0xFFU) + (cb & 0xFFU)) * 0.5F);
        const int g = static_cast<int>((((ca >> 8U) & 0xFFU) + ((cb >> 8U) & 0xFFU)) * 0.5F);
        const int b = static_cast<int>((((ca >> 16U) & 0xFFU) + ((cb >> 16U) & 0xFFU)) * 0.5F);
        const int a = static_cast<int>((((ca >> 24U) & 0xFFU) + ((cb >> 24U) & 0xFFU)) * 0.5F);
        return IM_COL32(r, g, b, a);
    };
    for (const auto& [u, v] : mesh.edges) {
        if (u >= vertexCount || v >= vertexCount || !screenValid[u] || !screenValid[v]) {
            continue;
        }
        if ((vertexDist[u] + vertexDist[v]) * 0.5F > scanRadius + 2.5F) {
            continue;
        }
        const float thickness = 1.0F + 1.1F * (vertexGlow[u] + vertexGlow[v]) * 0.5F;
        dl->AddLine(screen[u], screen[v], lerpColor(vertexColors[u], vertexColors[v]), thickness);
    }
    if (scan.progress < 1.0F && scanRadius > 0.1F) {
        drawCircle3D(dl, viewProj, origin, size, center, glm::vec3{1.0F, 0.0F, 0.0F}, glm::vec3{0.0F, 0.0F, 1.0F},
                     scanRadius, IM_COL32(140, 255, 205, 170), 2.0F, 72);
        if (visible) {
            drawCircle3D(dl, viewProj, origin, size, center, glm::vec3{1.0F, 0.0F, 0.0F},
                         glm::vec3{0.0F, 0.0F, 1.0F}, scanRadius * 0.78F, IM_COL32(90, 230, 180, 90), 1.4F, 72);
        }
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
                    .point = rayOrigin + (rayDir * lightT),
                    .normal = -rayDir,
                };
            }
            continue;
        }

        const bool hasMesh = world.has<MeshComponent>(e);
        const auto* meshComp = world.tryGet<MeshComponent>(e);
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
                    .point = rayOrigin + (rayDir * emptyT),
                    .normal = -rayDir,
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
        if (hasMesh && meshComp != nullptr &&
            (meshComp->asset == kGreyboxBoxAsset || meshComp->asset == kGreyboxRampAsset)) {
            localCenter = glm::vec3{0.0F, 0.5F, 0.0F};
        } else if (!hasMesh && col != nullptr) {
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
            const glm::vec3 localHit = localRo + (localRd * localT);
            const glm::vec3 fromCenter = (localHit - localCenter) / glm::max(localHalf, glm::vec3{1e-5F});
            glm::vec3 localNormal{0.0F};
            const float ax = std::abs(fromCenter.x);
            const float ay = std::abs(fromCenter.y);
            const float az = std::abs(fromCenter.z);
            if (ax >= ay && ax >= az) {
                localNormal.x = fromCenter.x >= 0.0F ? 1.0F : -1.0F;
            } else if (ay >= ax && ay >= az) {
                localNormal.y = fromCenter.y >= 0.0F ? 1.0F : -1.0F;
            } else {
                localNormal.z = fromCenter.z >= 0.0F ? 1.0F : -1.0F;
            }
            const glm::vec3 worldHit = glm::vec3{worldMat * glm::vec4{localHit, 1.0F}};
            const glm::mat3 normalMat = glm::transpose(glm::inverse(glm::mat3{worldMat}));
            glm::vec3 worldNormal = normalMat * localNormal;
            const float normalLen = glm::length(worldNormal);
            if (normalLen > 1e-6F) {
                worldNormal /= normalLen;
            }
            const float worldDist = glm::length(worldHit - rayOrigin);
            if (worldDist < closestT) {
                closestT = worldDist;
                best = PickResult{
                    .hit = true,
                    .kind = SelectionKind::Entity,
                    .entity = e,
                    .distance = worldDist,
                    .point = worldHit,
                    .normal = worldNormal,
                };
            }
        }
    }

    return best;
}

void drawViewportWireframes(ImDrawList* dl, const ImVec2 viewportOrigin, const ImVec2 viewportSize,
                            const blutmond::Camera& camera, const World& world, const Entity selectedEntity,
                            const SelectionKind selectionKind, const bool drawAllColliders,
                            const Entity* selectedEntities, const size_t selectedEntityCount,
                            const bool drawGrid) {
    if (dl == nullptr || viewportSize.x < 16.0F || viewportSize.y < 16.0F) {
        return;
    }

    const float aspect = viewportSize.x / viewportSize.y;
    const glm::mat4 viewProj = standardViewProj(camera, aspect);
    const glm::vec3 camRight = glm::normalize(glm::cross(camera.forward(), glm::vec3{0.0F, 1.0F, 0.0F}));
    const glm::vec3 camUp = glm::normalize(glm::cross(camRight, camera.forward()));

    dl->PushClipRect(viewportOrigin, ImVec2{viewportOrigin.x + viewportSize.x, viewportOrigin.y + viewportSize.y},
                     true);

    if (drawGrid) {
        const int gridCenterX = static_cast<int>(std::floor(camera.position.x / 10.0F)) * 10;
        const int gridCenterZ = static_cast<int>(std::floor(camera.position.z / 10.0F)) * 10;
        constexpr int kGridRadius = 50;
        for (int offset = -kGridRadius; offset <= kGridRadius; ++offset) {
            const int gx = gridCenterX + offset;
            const int gz = gridCenterZ + offset;
            const bool majorX = (gx % 10) == 0;
            const bool majorZ = (gz % 10) == 0;
            const ImU32 colX = gx == 0 ? IM_COL32(204, 68, 72, 70)
                                       : (majorX ? IM_COL32(255, 255, 255, 34) : IM_COL32(255, 255, 255, 14));
            const ImU32 colZ = gz == 0 ? IM_COL32(68, 128, 214, 70)
                                       : (majorZ ? IM_COL32(255, 255, 255, 34) : IM_COL32(255, 255, 255, 14));
            drawLine3D(dl, viewProj, viewportOrigin, viewportSize,
                       glm::vec3{static_cast<float>(gx), 0.0F, static_cast<float>(gridCenterZ - kGridRadius)},
                       glm::vec3{static_cast<float>(gx), 0.0F, static_cast<float>(gridCenterZ + kGridRadius)}, colX,
                       majorX ? 1.2F : 1.0F);
            drawLine3D(dl, viewProj, viewportOrigin, viewportSize,
                       glm::vec3{static_cast<float>(gridCenterX - kGridRadius), 0.0F, static_cast<float>(gz)},
                       glm::vec3{static_cast<float>(gridCenterX + kGridRadius), 0.0F, static_cast<float>(gz)}, colZ,
                       majorZ ? 1.2F : 1.0F);
        }
    }

    for (const auto& [e, xf] : world.query<const TransformComponent, Without<CameraComponent>>()) {
        bool isSelected = (e == selectedEntity);
        if (!isSelected && selectedEntities != nullptr) {
            for (size_t si = 0; si < selectedEntityCount; ++si) {
                if (selectedEntities[si] == e) {
                    isSelected = true;
                    break;
                }
            }
        }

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

        if (const auto* baked = world.tryGet<BakedMeshComponent>(e);
            baked != nullptr && !baked->asset.empty()) {
            if (const PreviewMesh* preview = loadPreviewMesh(baked->asset);
                preview != nullptr && preview->valid) {
                drawBakedMeshWireframe(dl, viewProj, viewportOrigin, viewportSize, xf.localMatrix(), *preview, e.raw,
                                       isSelected, baked->visible);
            }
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
            } else if (col->shape == ColliderShape::Mesh) {
                const auto* meshComp = world.tryGet<MeshComponent>(e);
                if (meshComp != nullptr && meshComp->asset == kGreyboxRampAsset) {
                    const auto worldFromLocal = [&](const glm::vec3& p) {
                        return glm::vec3{noScaleMat * glm::vec4{p * absScale, 1.0F}};
                    };
                    const glm::vec3 l0 = worldFromLocal(glm::vec3{-0.5F, 0.0F, -0.5F});
                    const glm::vec3 l1 = worldFromLocal(glm::vec3{-0.5F, 0.0F, 0.5F});
                    const glm::vec3 l2 = worldFromLocal(glm::vec3{-0.5F, 1.0F, 0.5F});
                    const glm::vec3 r0 = worldFromLocal(glm::vec3{0.5F, 0.0F, -0.5F});
                    const glm::vec3 r1 = worldFromLocal(glm::vec3{0.5F, 0.0F, 0.5F});
                    const glm::vec3 r2 = worldFromLocal(glm::vec3{0.5F, 1.0F, 0.5F});
                    const std::array<std::array<glm::vec3, 2>, 9> rampEdges{{
                        {l0, l1}, {l1, l2}, {l2, l0}, {r0, r1}, {r1, r2}, {r2, r0},
                        {l0, r0}, {l1, r1}, {l2, r2},
                    }};
                    for (const auto& edge : rampEdges) {
                        drawLine3D(dl, viewProj, viewportOrigin, viewportSize, edge[0], edge[1], wireCol, thick);
                    }
                } else {
                    const glm::vec3 he = glm::max(col->halfExtents * absScale, glm::vec3{0.05F});
                    drawBoxWireframe(dl, viewProj, viewportOrigin, viewportSize, noScaleMat, offset, he, wireCol,
                                     thick);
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
