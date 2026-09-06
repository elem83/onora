#pragma once
#include "renderer/buffer_manager.h"
#include "renderer/material_manager.h"
#include "renderer/mesh_loader.h"
#include "renderer/texture_manager.h"

#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

struct GltfNodeInfo {
    std::string name;
    glm::mat4 localTransform{1.0f};
    int meshIndex{-1};
    std::vector<uint32_t> children;
    uint32_t parent{UINT32_MAX};
};

struct LoadedGltf {
    std::vector<MeshData> meshes;
    std::vector<GltfNodeInfo> nodes;
    std::vector<uint32_t> rootNodes;
    uint32_t baseMaterial{0};
};

class GltfLoader {
   public:
    static auto load(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                     MaterialManager& matManager, VkCommandBuffer cmd) -> std::optional<LoadedGltf>;
};
