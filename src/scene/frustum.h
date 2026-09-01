#pragma once
#include <cfloat>

#include <array>
#include <glm/glm.hpp>

struct FrustumPlane {
    glm::vec3 normal{};
    float d = 0.0f;
};

struct Frustum {
    std::array<FrustumPlane, 6> planes{};
};

inline auto extractFrustum(const glm::mat4& vp) -> Frustum {
    glm::vec4 row0{vp[0][0], vp[1][0], vp[2][0], vp[3][0]};
    glm::vec4 row1{vp[0][1], vp[1][1], vp[2][1], vp[3][1]};
    glm::vec4 row2{vp[0][2], vp[1][2], vp[2][2], vp[3][2]};
    glm::vec4 row3{vp[0][3], vp[1][3], vp[2][3], vp[3][3]};

    Frustum f{};

    auto setPlane = [&](int idx, glm::vec4 p) -> void {
        float len = glm::length(glm::vec3(p));
        if (len > 1e-6f) {
            p /= len;
        }
        f.planes[idx].normal = glm::vec3(p);
        f.planes[idx].d = p.w;
    };

    setPlane(0, row3 + row0);
    setPlane(1, row3 - row0);
    setPlane(2, row3 + row1);
    setPlane(3, row3 - row1);
    setPlane(4, row2);
    setPlane(5, row3 - row2);
    return f;
}

inline auto isVisibleAABB(const Frustum& f, const glm::vec3& bmin, const glm::vec3& bmax) -> bool {
    for (auto& p : f.planes) {
        glm::vec3 pv{
            p.normal.x >= 0 ? bmax.x : bmin.x,
            p.normal.y >= 0 ? bmax.y : bmin.y,
            p.normal.z >= 0 ? bmax.z : bmin.z,
        };
        if (glm::dot(p.normal, pv) + p.d < 0.0f) {
            return false;
        }
    }
    return true;
}

inline auto worldAABB(const glm::vec3& lmin, const glm::vec3& lmax, const glm::mat4& m, glm::vec3& outMin,
                      glm::vec3& outMax) -> void {
    glm::vec3 center = (lmin + lmax) * 0.5f;
    glm::vec3 ext = (lmax - lmin) * 0.5f;
    glm::vec3 wCenter = glm::vec3(m * glm::vec4(center, 1.0f));
    glm::vec3 xAxis = glm::vec3(m[0]);
    glm::vec3 yAxis = glm::vec3(m[1]);
    glm::vec3 zAxis = glm::vec3(m[2]);
    glm::vec3 wExt = glm::abs(xAxis) * ext.x + glm::abs(yAxis) * ext.y + glm::abs(zAxis) * ext.z;
    outMin = wCenter - wExt;
    outMax = wCenter + wExt;
}
