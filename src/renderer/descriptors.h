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

auto createBindlessLayout(VkDevice device, bool descriptorIndexingSupported) -> VkDescriptorSetLayout;
auto createGlobalDescriptorPool(VkDevice device, bool descriptorIndexingSupported) -> VkDescriptorPool;
auto createGlobalDescriptorSet(VkDevice device, VkDescriptorSetLayout layout, VkDescriptorPool pool,
                               bool descriptorIndexingSupported) -> VkDescriptorSet;
