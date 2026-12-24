#include "runtime/mesh_primitives.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace onora {

namespace {

struct PrimitiveGeometry {
    std::vector<float3> positions;
    std::vector<float3> normals;
    std::vector<float2> uvs;
    std::vector<uint32_t> indices;
};

auto makeBoxGeometry() -> PrimitiveGeometry {
    PrimitiveGeometry g;
    auto addFace = [&](const float3 n, const float3 u, const float3 center) {
        const float3 v = glm::cross(n, u);
        const uint32_t base = static_cast<uint32_t>(g.positions.size());
        const float3 p0 = center - (u * 0.5F) - (v * 0.5F);
        const float3 p1 = center + (u * 0.5F) - (v * 0.5F);
        const float3 p2 = center + (u * 0.5F) + (v * 0.5F);
        const float3 p3 = center - (u * 0.5F) + (v * 0.5F);
        g.positions.insert(g.positions.end(), {p0, p1, p2, p3});
        g.normals.insert(g.normals.end(), {n, n, n, n});
        g.uvs.insert(g.uvs.end(), {float2{0.0F, 1.0F}, float2{1.0F, 1.0F}, float2{1.0F, 0.0F}, float2{0.0F, 0.0F}});
        g.indices.insert(g.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    addFace(float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, -1.0F}, float3{0.5F, 0.5F, 0.0F});
    addFace(float3{-1.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 1.0F}, float3{-0.5F, 0.5F, 0.0F});
    addFace(float3{0.0F, 1.0F, 0.0F}, float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F});
    addFace(float3{0.0F, -1.0F, 0.0F}, float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 0.0F});
    addFace(float3{0.0F, 0.0F, 1.0F}, float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 0.5F, 0.5F});
    addFace(float3{0.0F, 0.0F, -1.0F}, float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 0.5F, -0.5F});
    return g;
}

auto makeRampGeometry() -> PrimitiveGeometry {
    PrimitiveGeometry g;
    auto addTri = [&](float3 a, float3 b, float3 c, float3 normal) {
        const float3 cross = glm::cross(b - a, c - a);
        if (glm::dot(cross, normal) < 0.0F) {
            std::swap(b, c);
        }
        const uint32_t base = static_cast<uint32_t>(g.positions.size());
        g.positions.insert(g.positions.end(), {a, b, c});
        g.normals.insert(g.normals.end(), {normal, normal, normal});
        g.uvs.insert(g.uvs.end(), {float2{0.0F, 0.0F}, float2{1.0F, 0.0F}, float2{0.0F, 1.0F}});
        g.indices.insert(g.indices.end(), {base, base + 1, base + 2});
    };
    const float3 l0{-0.5F, 0.0F, -0.5F};
    const float3 l1{-0.5F, 0.0F, 0.5F};
    const float3 l2{-0.5F, 1.0F, 0.5F};
    const float3 r0{0.5F, 0.0F, -0.5F};
    const float3 r1{0.5F, 0.0F, 0.5F};
    const float3 r2{0.5F, 1.0F, 0.5F};
    addTri(l0, l2, l1, float3{-1.0F, 0.0F, 0.0F});
    addTri(r0, r1, r2, float3{1.0F, 0.0F, 0.0F});
    addTri(l0, r0, r1, float3{0.0F, -1.0F, 0.0F});
    addTri(l0, r1, l1, float3{0.0F, -1.0F, 0.0F});
    addTri(l1, r1, r2, float3{0.0F, 0.0F, 1.0F});
    addTri(l1, r2, l2, float3{0.0F, 0.0F, 1.0F});
    constexpr float slopeInv = 0.70710678F;
    const float3 slopeNormal{0.0F, slopeInv, -slopeInv};
    addTri(l0, r0, r2, slopeNormal);
    addTri(l0, r2, l2, slopeNormal);
    return g;
}

auto buildPrimitiveScene(std::string_view name) -> std::optional<CpuScene> {
    PrimitiveGeometry geometry;
    std::string groupName;
    if (name == kGreyboxBoxAsset) {
        geometry = makeBoxGeometry();
        groupName = "greybox_box";
    } else if (name == kGreyboxRampAsset) {
        geometry = makeRampGeometry();
        groupName = "greybox_ramp";
    } else {
        return std::nullopt;
    }
    CpuScene scene;
    scene.textures.push_back(CpuTexture{.valid = true});
    scene.materials.push_back(CpuMaterial{.name = "default"});
    CpuMaterial greybox;
    greybox.name = "greybox";
    greybox.baseColor = glm::vec4{0.52F, 0.52F, 0.54F, 1.0F};
    greybox.roughness = 0.88F;
    greybox.metalness = 0.0F;
    scene.materials.push_back(greybox);
    CpuMeshGroup group;
    group.name = groupName;
    group.materialIndex = 1U;
    group.mesh.positions = std::move(geometry.positions);
    group.mesh.normals = std::move(geometry.normals);
    group.mesh.uvs = std::move(geometry.uvs);
    group.mesh.indices = std::move(geometry.indices);
    scene.meshGroups.push_back(std::move(group));
    CpuEntity entity;
    entity.meshGroupIndex = 0U;
    scene.entities.push_back(entity);
    return scene;
}

}  // namespace

auto isBuiltinMeshAsset(const std::string_view path) -> bool {
    return path == kGreyboxBoxAsset || path == kGreyboxRampAsset;
}

auto loadBuiltinCpuScene(const std::filesystem::path& path, std::string& error) -> std::optional<CpuScene> {
    const std::string raw = path.string();
    if (raw.starts_with("builtin://")) {
        if (auto scene = buildPrimitiveScene(raw)) {
            return scene;
        }
        error = "unknown builtin mesh '" + raw + "'";
        return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace onora
