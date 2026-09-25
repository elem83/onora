#define STB_IMAGE_IMPLEMENTATION
#include "texture_manager.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <print>
#include <stb_image.h>
#include <volk.h>

#ifdef _MSC_VER
typedef signed long long int __ssize_t;
#endif

auto TextureManager::init(VkDevice device, VkPhysicalDevice physicalDevice, VmaAllocator allocator) -> void {
    m_device = device;
    m_physicalDevice = physicalDevice;
    m_allocator = allocator;

    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    // override via ONORA_ANISO=1/2/4/16.
    float reqAniso = 8.0f;
    if (const char* e = std::getenv("ONORA_ANISO")) {
        reqAniso = std::clamp(static_cast<float>(std::atof(e)), 1.0f, 16.0f);
    }
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physicalDevice, &props);
    float maxAniso = std::max(1.0f, props.limits.maxSamplerAnisotropy);
    if (reqAniso > 1.0f) {
        samplerInfo.anisotropyEnable = VK_TRUE;
        samplerInfo.maxAnisotropy = std::min(reqAniso, maxAniso);
    } else {
        samplerInfo.anisotropyEnable = VK_FALSE;
        samplerInfo.maxAnisotropy = 1.0f;
    }
    std::println("Onora: texture sampler aniso {} (requested {}, device max {})", samplerInfo.maxAnisotropy, reqAniso,
                 maxAniso);
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = VK_LOD_CLAMP_NONE;

    vkCreateSampler(m_device, &samplerInfo, nullptr, &m_sampler);

    VkSamplerCreateInfo clampSamplerInfo{};
    clampSamplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    clampSamplerInfo.magFilter = VK_FILTER_LINEAR;
    clampSamplerInfo.minFilter = VK_FILTER_LINEAR;
    clampSamplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    clampSamplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    clampSamplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    clampSamplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    clampSamplerInfo.anisotropyEnable = VK_FALSE;
    clampSamplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    clampSamplerInfo.unnormalizedCoordinates = VK_FALSE;
    clampSamplerInfo.compareEnable = VK_FALSE;
    clampSamplerInfo.minLod = 0.0f;
    clampSamplerInfo.maxLod = VK_LOD_CLAMP_NONE;

    vkCreateSampler(m_device, &clampSamplerInfo, nullptr, &m_clampSampler);
}

auto TextureManager::clearNonDefaults() -> void {
    std::vector<Texture> kept;
    kept.reserve(3);
    for (auto& tex : m_textures) {
        bool isDefault = tex.bindlessIndex == m_whiteTextureIndex || tex.bindlessIndex == m_neutralMRTextureIndex ||
                         tex.bindlessIndex == m_flatNormalTextureIndex;
        if (isDefault) {
            kept.push_back(tex);
        } else {
            if (tex.view) {
                vkDestroyImageView(m_device, tex.view, nullptr);
            }
            if (tex.image) {
                vmaDestroyImage(m_allocator, tex.image, tex.allocation);
            }
        }
    }
    m_textures = std::move(kept);
    freePendingStaging();
}

auto TextureManager::destroy() -> void {
    for (auto& tex : m_textures) {
        if (tex.view) {
            vkDestroyImageView(m_device, tex.view, nullptr);
        }
        if (tex.image) {
            vmaDestroyImage(m_allocator, tex.image, tex.allocation);
        }
    }
    m_textures.clear();
    if (m_sampler) {
        vkDestroySampler(m_device, m_sampler, nullptr);
    }
    if (m_clampSampler) {
        vkDestroySampler(m_device, m_clampSampler, nullptr);
    }
    freePendingStaging();
}

auto TextureManager::freePendingStaging() -> void {
    for (auto& [buf, alloc] : m_pendingStaging) {
        vmaDestroyBuffer(m_allocator, buf, alloc);
    }
    m_pendingStaging.clear();
}

auto TextureManager::loadFromHDR(const std::string& path, VkCommandBuffer cmd) -> std::optional<uint32_t> {
    int w, h, channels;
    float* pixels = stbi_loadf(path.c_str(), &w, &h, &channels, STBI_rgb_alpha);
    if (!pixels) {
        std::println(stderr, "Onora: failed to load HDR texture: {}", path);
        return std::nullopt;
    }

    uint32_t index = loadFromFloatPixels(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), 4, cmd);
    stbi_image_free(pixels);
    return index;
}

auto TextureManager::loadFromPixels(const void* pixels, uint32_t width, uint32_t height, uint32_t channels,
                                    VkCommandBuffer cmd, bool isSRGB) -> uint32_t {
    VkFormat format = isSRGB ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t mipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(width, height)))) + 1;

    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    createImage(width, height, mipLevels, format, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, &image, &allocation);

    auto imageSize = static_cast<VkDeviceSize>(width) * height * 4;

    VkBuffer stagingBuf;
    VmaAllocation stagingAlloc;
    {
        VkBufferCreateInfo bufInfo{};
        bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufInfo.size = imageSize;
        bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

        VmaAllocationCreateInfo vmaInfo{};
        vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

        vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &stagingBuf, &stagingAlloc, nullptr);
    }

    void* mapped = nullptr;
    vmaMapMemory(m_allocator, stagingAlloc, &mapped);
    memcpy(mapped, pixels, imageSize);
    vmaUnmapMemory(m_allocator, stagingAlloc);

    if (cmd) {
        transitionLayout(image, format, mipLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         cmd);
        copyBufferToImage(stagingBuf, image, width, height, cmd);
        generateMipmaps(image, width, height, mipLevels, cmd, format);
    }

    m_pendingStaging.emplace_back(stagingBuf, stagingAlloc);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(m_device, &viewInfo, nullptr, &view);

    uint32_t index = m_nextIndex++;
    Texture tex{};
    tex.image = image;
    tex.view = view;
    tex.allocation = allocation;
    tex.bindlessIndex = index;
    tex.extent = {.width = width, .height = height};
    tex.format = format;
    m_textures.push_back(tex);

    return index;
}

auto TextureManager::loadFromFloatPixels(const float* pixels, uint32_t width, uint32_t height, uint32_t channels,
                                         VkCommandBuffer cmd) -> uint32_t {
    VkFormat format = VK_FORMAT_R32G32B32A32_SFLOAT;
    uint32_t mipLevels = 1;

    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    createImage(width, height, mipLevels, format, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                &image, &allocation);

    auto imageSize = static_cast<VkDeviceSize>(static_cast<__ssize_t>(width * height * channels) * sizeof(float));

    VkBuffer stagingBuf;
    VmaAllocation stagingAlloc;
    {
        VkBufferCreateInfo bufInfo{};
        bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufInfo.size = imageSize;
        bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

        VmaAllocationCreateInfo vmaInfo{};
        vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

        vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &stagingBuf, &stagingAlloc, nullptr);
    }

    void* mapped = nullptr;
    vmaMapMemory(m_allocator, stagingAlloc, &mapped);
    memcpy(mapped, pixels, imageSize);
    vmaUnmapMemory(m_allocator, stagingAlloc);

    if (cmd) {
        transitionLayout(image, format, mipLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         cmd);
        copyBufferToImage(stagingBuf, image, width, height, cmd);
        transitionLayout(image, format, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, cmd);
    }

    m_pendingStaging.emplace_back(stagingBuf, stagingAlloc);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(m_device, &viewInfo, nullptr, &view);

    uint32_t index = m_nextIndex++;
    Texture tex{};
    tex.image = image;
    tex.view = view;
    tex.allocation = allocation;
    tex.bindlessIndex = index;
    tex.extent = {.width = width, .height = height};
    tex.format = format;
    m_textures.push_back(tex);

    return index;
}

auto TextureManager::createDefaultTextures(VkCommandBuffer cmd) -> void {
    {
        uint8_t white[4] = {255, 255, 255, 255};
        m_whiteTextureIndex = loadFromPixels(white, 1, 1, 4, cmd, true);
    }
    {
        uint8_t neutralMR[4] = {0, 255, 0, 255};
        m_neutralMRTextureIndex = loadFromPixels(neutralMR, 1, 1, 4, cmd, false);
    }
    {
        uint8_t flatNormal[4] = {128, 128, 255, 255};
        m_flatNormalTextureIndex = loadFromPixels(flatNormal, 1, 1, 4, cmd, false);
    }
}

auto TextureManager::generateMipmaps(VkImage image, uint32_t width, uint32_t height, uint32_t mipLevels,
                                     VkCommandBuffer cmd, VkFormat format) -> void {
    if (cmd == VK_NULL_HANDLE) {
        return;
    }

    auto mipWidth = static_cast<int32_t>(width);
    auto mipHeight = static_cast<int32_t>(height);

    for (uint32_t i = 1; i < mipLevels; i++) {
        transitionLayout(image, format, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         cmd, i - 1);

        VkImageBlit blit{};
        blit.srcOffsets[0] = {.x = 0, .y = 0, .z = 0};
        blit.srcOffsets[1] = {.x = mipWidth, .y = mipHeight, .z = 1};
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = i - 1;
        blit.srcSubresource.baseArrayLayer = 0;
        blit.srcSubresource.layerCount = 1;
        blit.dstOffsets[0] = {.x = 0, .y = 0, .z = 0};
        blit.dstOffsets[1] = {.x = mipWidth > 1 ? mipWidth / 2 : 1, .y = mipHeight > 1 ? mipHeight / 2 : 1, .z = 1};
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = i;
        blit.dstSubresource.baseArrayLayer = 0;
        blit.dstSubresource.layerCount = 1;

        vkCmdBlitImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                       &blit, VK_FILTER_LINEAR);

        transitionLayout(image, format, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, cmd, i - 1);

        if (mipWidth > 1) {
            mipWidth /= 2;
        }
        if (mipHeight > 1) {
            mipHeight /= 2;
        }
    }

    transitionLayout(image, format, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     cmd, mipLevels - 1);
}

auto TextureManager::transitionLayout(VkImage image, VkFormat format, uint32_t mipLevels, VkImageLayout oldLayout,
                                      VkImageLayout newLayout, VkCommandBuffer cmd, uint32_t baseMipLevel) -> void {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = baseMipLevel;
    barrier.subresourceRange.levelCount = mipLevels;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;

    VkPipelineStageFlags srcStage;
    VkPipelineStageFlags dstStage;

    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
               newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
               newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    } else {
        srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        dstStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    }

    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

auto TextureManager::copyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height,
                                       VkCommandBuffer cmd) -> void {
    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {.x = 0, .y = 0, .z = 0};
    region.imageExtent = {.width = width, .height = height, .depth = 1};

    vkCmdCopyBufferToImage(cmd, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

auto TextureManager::createImage(uint32_t width, uint32_t height, uint32_t mipLevels, VkFormat format,
                                 VkImageTiling tiling, VkImageUsageFlags usage, VmaMemoryUsage memoryUsage,
                                 VkImage* outImage, VmaAllocation* outAllocation) -> void {
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = width;
    imageInfo.extent.height = height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = mipLevels;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = tiling;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = usage;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = memoryUsage;

    vmaCreateImage(m_allocator, &imageInfo, &vmaInfo, outImage, outAllocation, nullptr);
}

auto TextureManager::getTexture(uint32_t index) const -> const Texture& {
    return m_textures[index];
}

auto TextureManager::writeDescriptor(VkDescriptorSet set, uint32_t binding, uint32_t index, VkImageView view,
                                     VkImageLayout layout) -> void {
    VkDescriptorImageInfo imageInfo{};
    imageInfo.sampler = m_sampler;
    imageInfo.imageView = view;
    imageInfo.imageLayout = layout;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = binding;
    write.dstArrayElement = index;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &imageInfo;

    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
}
