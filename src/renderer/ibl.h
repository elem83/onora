#pragma once

#include "texture_manager.h"
#include "vma_allocator.h"

#include <functional>
#include <vulkan/vulkan.h>

class IblManager {
   public:
    auto init(VkDevice device, VkPhysicalDevice physicalDevice, VmaAllocator allocator) -> void;
    auto destroy() -> void;

    auto precompute(VkCommandBuffer& cmd, uint32_t envTextureIndex, TextureManager& texManager, VkCommandPool pool,
                    VkQueue queue, const std::function<void()>& onProgress) -> void;

    [[nodiscard]] auto getIrradianceView() const -> VkImageView {
        return m_irradianceCubeView;
    }
    [[nodiscard]] auto getPrefilteredView() const -> VkImageView {
        return m_prefilteredCubeView;
    }
    [[nodiscard]] auto getBrdfLutView() const -> VkImageView {
        return m_brdfLutView;
    }
    [[nodiscard]] auto getEquirectView() const -> VkImageView {
        return m_equirectCubemapCubeView;
    }

    [[nodiscard]] auto getSampler() const -> VkSampler {
        return m_sampler;
    }

   private:
    auto createComputePipeline(const std::string& spvPath, VkDescriptorSetLayout descLayout, uint32_t pushSize,
                               VkPipeline* outPipeline, VkPipelineLayout* outLayout) -> bool;
    auto createCubeImage(uint32_t size, uint32_t mipLevels, VkFormat format, VkImage* outImage, VmaAllocation* outAlloc,
                         VkImageView* outCubeView, VkImageView* outArrayView) -> void;
    auto createImage2D(uint32_t width, uint32_t height, VkFormat format, VkImage* outImage, VmaAllocation* outAlloc,
                       VkImageView* outView) -> void;
    auto allocDescSet() -> VkDescriptorSet;
    auto transitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                         VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage, uint32_t baseMip = 0,
                         uint32_t mipCount = 1, uint32_t layerCount = 6) -> void;
    auto submitAndWait(VkCommandBuffer cmd, VkCommandPool pool, VkQueue queue, const std::function<void()>& onProgress)
        -> VkCommandBuffer;

    VkDevice m_device = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VmaAllocator m_allocator = VK_NULL_HANDLE;

    VkDescriptorPool m_descPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_computeDescLayout = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;

    VkPipeline m_equirectPipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_equirectLayout = VK_NULL_HANDLE;

    VkPipeline m_irradiancePipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_irradianceLayout = VK_NULL_HANDLE;

    VkPipeline m_prefilterPipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_prefilterLayout = VK_NULL_HANDLE;

    VkPipeline m_brdfPipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_brdfLayout = VK_NULL_HANDLE;

    VkImage m_equirectCubemap = VK_NULL_HANDLE;
    VmaAllocation m_equirectCubemapAlloc = VK_NULL_HANDLE;
    VkImageView m_equirectCubemapCubeView = VK_NULL_HANDLE;
    VkImageView m_equirectCubemapArrayView = VK_NULL_HANDLE;

    VkImage m_irradianceImage = VK_NULL_HANDLE;
    VmaAllocation m_irradianceAlloc = VK_NULL_HANDLE;
    VkImageView m_irradianceCubeView = VK_NULL_HANDLE;
    VkImageView m_irradianceArrayView = VK_NULL_HANDLE;

    VkImage m_prefilteredImage = VK_NULL_HANDLE;
    VmaAllocation m_prefilteredAlloc = VK_NULL_HANDLE;
    VkImageView m_prefilteredCubeView = VK_NULL_HANDLE;
    VkImageView m_prefilteredArrayView = VK_NULL_HANDLE;
    std::vector<VkImageView> m_prefilteredMipViews;

    VkImage m_brdfLutImage = VK_NULL_HANDLE;
    VmaAllocation m_brdfLutAlloc = VK_NULL_HANDLE;
    VkImageView m_brdfLutView = VK_NULL_HANDLE;
};
