#pragma once

#include "vma_allocator.h"

#include <optional>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    uint32_t bindlessIndex = UINT32_MAX;
    VkExtent2D extent = {};
    VkFormat format = VK_FORMAT_UNDEFINED;
};

class TextureManager {
   public:
    auto init(VkDevice device, VkPhysicalDevice physicalDevice, VmaAllocator allocator) -> void;
    auto destroy() -> void;

    auto loadFromFile(const std::string& path, VkCommandBuffer cmd) -> std::optional<uint32_t>;
    auto loadFromPixels(const void* pixels, uint32_t width, uint32_t height, uint32_t channels, VkCommandBuffer cmd)
        -> uint32_t;

    auto generateMipmaps(VkImage image, uint32_t width, uint32_t height, uint32_t mipLevels, VkCommandBuffer cmd)
        -> void;

    [[nodiscard]] auto getTexture(uint32_t index) const -> const Texture&;
    [[nodiscard]] auto getSampler() const -> VkSampler {
        return m_sampler;
    }

    auto writeDescriptor(VkDescriptorSet set, uint32_t binding, uint32_t index, VkImageView view,
                         VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) -> void;

   private:
    auto createImage(uint32_t width, uint32_t height, uint32_t mipLevels, VkFormat format, VkImageTiling tiling,
                     VkImageUsageFlags usage, VmaMemoryUsage memoryUsage, VkImage* outImage,
                     VmaAllocation* outAllocation) -> void;
    auto transitionLayout(VkImage image, VkFormat format, uint32_t mipLevels, VkImageLayout oldLayout,
                          VkImageLayout newLayout, VkCommandBuffer cmd) -> void;
    auto copyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height, VkCommandBuffer cmd)
        -> void;

    VkDevice m_device = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;

    std::vector<Texture> m_textures;
    uint32_t m_nextIndex = 0;

    // staging
    VkBuffer m_stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation m_stagingAllocation = VK_NULL_HANDLE;
    uint32_t m_stagingSize = 0;
};
