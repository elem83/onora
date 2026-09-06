#include "primitive_mesh.h"

#include <glm/glm.hpp>
auto makeVertex(glm::vec3 pos, glm::vec3 n, glm::vec2 uv) -> Vertex {
    Vertex v{};
    v.position = pos;
    auto encN = Vertex::octEncode(n);
    v.normalOct[0] = encN[0];
    v.normalOct[1] = encN[1];
    auto encUv = Vertex::halfEncode(uv);
    v.uvHalf[0] = encUv[0];
    v.uvHalf[1] = encUv[1];
    glm::vec3 tan{1, 0, 0};
    if (std::abs(glm::dot(n, tan)) > 0.9f) {
        tan = {0, 0, 1};
    }
    tan = glm::normalize(tan - n * glm::dot(n, tan));
    auto encT = Vertex::octEncode(tan);
    v.tangentOct[0] = encT[0];
    v.tangentOct[1] = encT[1];
    return v;
}
auto buildCube(const glm::vec3& halfExtents) -> std::pair<std::vector<Vertex>, std::vector<uint32_t>> {
    std::vector<Vertex> verts;
    verts.reserve(48);
    std::vector<uint32_t> idx;
    idx.reserve(72);
    auto pushFace = [&](glm::vec3 n, glm::vec3 u, glm::vec3 v_) -> void {
        auto base = static_cast<uint32_t>(verts.size());
        glm::vec3 c0 = n * halfExtents + u * halfExtents + v_ * halfExtents;
        glm::vec3 c1 = n * halfExtents + u * halfExtents - v_ * halfExtents;
        glm::vec3 c2 = n * halfExtents - u * halfExtents - v_ * halfExtents;
        glm::vec3 c3 = n * halfExtents - u * halfExtents + v_ * halfExtents;
        verts.push_back(makeVertex({c0.x, c0.y, c0.z}, n, {0, 0}));
        verts.push_back(makeVertex({c1.x, c1.y, c1.z}, n, {1, 0}));
        verts.push_back(makeVertex({c2.x, c2.y, c2.z}, n, {1, 1}));
        verts.push_back(makeVertex({c3.x, c3.y, c3.z}, n, {0, 1}));
        idx.push_back(base + 0);
        idx.push_back(base + 1);
        idx.push_back(base + 2);
        idx.push_back(base + 0);
        idx.push_back(base + 2);
        idx.push_back(base + 3);
        verts.push_back(makeVertex({c0.x, c0.y, c0.z}, -n, {0, 0}));
        verts.push_back(makeVertex({c1.x, c1.y, c1.z}, -n, {1, 0}));
        verts.push_back(makeVertex({c2.x, c2.y, c2.z}, -n, {1, 1}));
        verts.push_back(makeVertex({c3.x, c3.y, c3.z}, -n, {0, 1}));
        idx.push_back(base + 4);
        idx.push_back(base + 6);
        idx.push_back(base + 5);
        idx.push_back(base + 4);
        idx.push_back(base + 7);
        idx.push_back(base + 6);
    };
    pushFace({1, 0, 0}, {0, 0, 1}, {0, 1, 0});
    pushFace({-1, 0, 0}, {0, 0, -1}, {0, 1, 0});
    pushFace({0, 1, 0}, {1, 0, 0}, {0, 0, -1});
    pushFace({0, -1, 0}, {1, 0, 0}, {0, 0, 1});
    pushFace({0, 0, 1}, {-1, 0, 0}, {0, 1, 0});
    pushFace({0, 0, -1}, {1, 0, 0}, {0, 1, 0});
    return {verts, idx};
}
auto buildPlane(const glm::vec2& halfExtents) -> std::pair<std::vector<Vertex>, std::vector<uint32_t>> {
    std::vector<Vertex> verts;
    verts.reserve(8);
    verts.push_back(makeVertex({-halfExtents.x, 0, -halfExtents.y}, {0, 1, 0}, {0, 0}));
    verts.push_back(makeVertex({halfExtents.x, 0, -halfExtents.y}, {0, 1, 0}, {1, 0}));
    verts.push_back(makeVertex({halfExtents.x, 0, halfExtents.y}, {0, 1, 0}, {1, 1}));
    verts.push_back(makeVertex({-halfExtents.x, 0, halfExtents.y}, {0, 1, 0}, {0, 1}));
    verts.push_back(makeVertex({-halfExtents.x, 0, -halfExtents.y}, {0, -1, 0}, {0, 0}));
    verts.push_back(makeVertex({halfExtents.x, 0, -halfExtents.y}, {0, -1, 0}, {1, 0}));
    verts.push_back(makeVertex({halfExtents.x, 0, halfExtents.y}, {0, -1, 0}, {1, 1}));
    verts.push_back(makeVertex({-halfExtents.x, 0, halfExtents.y}, {0, -1, 0}, {0, 1}));
    std::vector<uint32_t> idx = {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6};
    return {verts, idx};
}
