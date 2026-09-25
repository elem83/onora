#pragma once

#include <span>
#include <vector>
#include <vulkan/vulkan.h>

class DescriptorAllocator {
   public:
    struct PoolSizeRatio {
        VkDescriptorType type;
        float ratio;
    };

    auto init(VkDevice device, uint32_t maxSets, std::span<PoolSizeRatio> poolRatios) -> void;
    auto clearPools() -> void;
    auto allocate(VkDescriptorSetLayout layout) -> VkDescriptorSet;
    auto destroy() -> void;

   private:
    auto grabPool() -> VkDescriptorPool;

    VkDevice m_device = VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> m_fullPools;
    std::vector<VkDescriptorPool> m_readyPools;
    uint32_t m_setsPerPool = 0;
    std::vector<PoolSizeRatio> m_poolRatios;
};

auto createGlobalDescriptorLayout(VkDevice device) -> VkDescriptorSetLayout;
auto createMaterialDescriptorLayout(VkDevice device) -> VkDescriptorSetLayout;
auto createMaterialSsboDescriptorLayout(VkDevice device) -> VkDescriptorSetLayout;
auto createInstanceSsboDescriptorLayout(VkDevice device) -> VkDescriptorSetLayout;
