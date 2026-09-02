#pragma once

#include "renderer/buffer_manager.h"
#include "renderer/material_manager.h"
#include "renderer/mesh_loader.h"
#include "renderer/texture_manager.h"
#include "resources/material.h"

#include <glm/mat4x4.hpp>
#include <string>
#include <vector>

struct cgltf_data;

struct SceneNode {
    std::string name;
    glm::mat4 localTransform = glm::mat4(1.0f);
    glm::mat4 worldTransform = glm::mat4(1.0f);
    int meshIndex = -1;
    int materialIndex = -1;
    std::vector<uint32_t> children;
    uint32_t parent = UINT32_MAX;
};

struct RenderObject {
    MeshPrimitive* mesh = nullptr;
    glm::mat4 transform = glm::mat4(1.0f);
    MaterialHandle material = 0;
    uint64_t sortKey = 0;
};

class Scene {
   public:
    auto loadGLB(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                 MaterialManager& matManager, VkCommandBuffer cmd) -> bool;
    auto computeWorldTransforms() -> void;

    auto addCube(BufferManager& bufferManager, MaterialManager& matManager, uint32_t textureIndex,
                 const glm::vec4& albedo, float metallic, float roughness, const glm::mat4& transform,
                 const glm::vec3& halfExtents = glm::vec3(0.5f), bool updateRender = true) -> uint32_t;
    auto createSharedMaterial(MaterialManager& matManager, uint32_t textureIndex, const glm::vec4& albedo,
                              float metallic, float roughness) -> MaterialHandle;
    auto createSharedCubeMesh(BufferManager& bufferManager, MaterialHandle material,
                              const glm::vec3& halfExtents = glm::vec3(0.5f)) -> uint32_t;
    auto addCubeInstance(uint32_t meshIdx, const glm::mat4& transform) -> uint32_t;
    auto addPlane(BufferManager& bufferManager, MaterialManager& matManager, uint32_t textureIndex,
                  const glm::vec4& albedo, float metallic, float roughness, const glm::mat4& transform,
                  const glm::vec2& halfExtents = glm::vec2(10.0f)) -> uint32_t;

    [[nodiscard]] auto getRenderObjects() const -> const std::vector<RenderObject>& {
        return m_renderObjects;
    }
    auto updateRenderObjects(const MaterialManager* matManager = nullptr) -> void;
    auto destroy(BufferManager& bufferManager) -> void;

    [[nodiscard]] auto getNodes() const -> const std::vector<SceneNode>& {
        return m_nodes;
    }
    [[nodiscard]] auto getNodesMutable() -> std::vector<SceneNode>& {
        return m_nodes;
    }
    [[nodiscard]] auto getMeshes() const -> const std::vector<MeshData>& {
        return m_meshes;
    }
    [[nodiscard]] auto getRootNodes() const -> const std::vector<uint32_t>& {
        return m_rootNodes;
    }

    auto instantiate(const std::vector<uint32_t>& protoRoots, const glm::mat4& transform) -> void;

   private:
    auto traverseNode(uint32_t nodeIndex, const glm::mat4& parentTransform) -> void;
    auto cloneNodeRecursive(uint32_t srcIdx, uint32_t newParent, const glm::mat4* rootTransform) -> uint32_t;

    std::vector<SceneNode> m_nodes;
    std::vector<MeshData> m_meshes;
    std::vector<uint32_t> m_rootNodes;
    std::vector<uint32_t> m_textureIndices;

    std::vector<RenderObject> m_renderObjects;
    const MaterialManager* m_materialManager = nullptr;
};
