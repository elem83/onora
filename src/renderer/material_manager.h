#pragma once

#include "buffer_manager.h"

#include "resources/material.h"

#include <vector>
#include <vulkan/vulkan.h>

class TextureManager;

class MaterialManager {
   public:
    auto init(VkDevice device, BufferManager& bufferManager) -> void;
    auto shutdown() -> void;

    auto addMaterial(const PbrMaterial& material) -> MaterialHandle;
    [[nodiscard]] auto getMaterial(MaterialHandle handle) const -> const PbrMaterial&;
    [[nodiscard]] auto getMaterialCount() const -> uint32_t {
        return static_cast<uint32_t>(m_materials.size());
    }
    [[nodiscard]] auto getAlphaMode(MaterialHandle handle) const -> AlphaMode;

    auto clear() -> void;
    auto uploadToGpu() -> void;
    auto uploadSingle(MaterialHandle handle) -> void;

    [[nodiscard]] auto getMaterialSsbo() const -> VkDescriptorBufferInfo;
    [[nodiscard]] auto getMaterialGpuData(MaterialHandle handle) const -> const MaterialGpuData&;

   private:
    VkDevice m_device = VK_NULL_HANDLE;
    BufferManager* m_bufferManager = nullptr;

    std::vector<PbrMaterial> m_materials;
    std::vector<MaterialGpuData> m_gpuData;

    GpuBuffer m_ssbo{};
    bool m_dirty = true;
};
