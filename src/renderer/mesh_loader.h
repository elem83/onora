#pragma once

#include "buffer_manager.h"

#include <cfloat>

#include "resources/material.h"

#include <optional>
#include <string>
#include <vector>

struct MeshPrimitive {
    GpuBuffer vertexBuffer;
    GpuBuffer indexBuffer;
    uint32_t indexCount = 0;
    uint32_t firstIndex = 0;
    int32_t vertexOffset = 0;
    MaterialHandle materialIndex = 0;
    glm::vec3 aabbMin{FLT_MAX, FLT_MAX, FLT_MAX};
    glm::vec3 aabbMax{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    bool hasBounds = false;
};

struct MeshData {
    std::vector<MeshPrimitive> primitives;
};

class MeshLoader {
   public:
    auto init(BufferManager& buffers) -> void;
    auto loadGLB(const std::string& path) -> std::optional<MeshData>;
    auto destroyMesh(MeshData& mesh) -> void;
    auto destroy() -> void;

   private:
    BufferManager* m_buffers = nullptr;
};
