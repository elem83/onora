#pragma once
#include <cstdint>

#include <array>
#include <vk_mem_alloc.h>
#include <volk.h>

struct PostProcessSettings {
    bool enableCAS = false;
    float casSharpness = 0.4f;
    bool enableFSR = false;
    bool fsrSharpen = true;
    float fsrSharpness = 0.2f;
    float fsrScale = 1.5f;
    bool enableLPM = false;
};

class PostProcess {
   public:
    static constexpr uint32_t FRAMES = 2;
    auto init(VkDevice device, VkPhysicalDevice phys, VmaAllocator allocator) -> bool;
    auto destroy() -> void;
    void recreate(VkExtent2D extent) {
        m_extent = extent;
    }
    auto createPipelines() -> bool;
    auto resetPool(uint32_t frame) -> void {
        if (frame < FRAMES && m_pools[frame]) {
            vkResetDescriptorPool(m_device, m_pools[frame], 0);
        }
    }
    auto dispatchCAS(VkCommandBuffer cmd, uint32_t frame, VkImageView inputView, VkImageView outputView,
                     VkExtent2D inExtent, VkExtent2D outExtent, float sharpness) -> void;
    auto dispatchFsrEasu(VkCommandBuffer cmd, uint32_t frame, VkImageView inputView, VkImageView outputView,
                         VkExtent2D inExtent, VkExtent2D outExtent) -> void;
    auto dispatchFsrRcas(VkCommandBuffer cmd, uint32_t frame, VkImageView inView, VkImageView outView,
                         VkExtent2D extent, float sharpness) -> void;
    auto dispatchLPM(VkCommandBuffer cmd, uint32_t frame, VkImageView inputView, VkImageView outputView,
                     VkExtent2D extent) -> void;
    [[nodiscard]] auto getSampler() const -> VkSampler {
        return m_sampler;
    }

   private:
    auto createLayouts() -> bool;
    auto createUniformBuffers() -> bool;
    auto createSampler() -> bool;
    auto createDescriptorPool() -> bool;
    auto loadModule(const char* path) -> VkShaderModule;
    VkDevice m_device = VK_NULL_HANDLE;
    VkPhysicalDevice m_phys = VK_NULL_HANDLE;
    VmaAllocator m_alloc = VK_NULL_HANDLE;
    VkExtent2D m_extent{};
    VkSampler m_sampler = VK_NULL_HANDLE;
    std::array<VkDescriptorPool, FRAMES> m_pools{};
    VkDescriptorSetLayout m_casLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_easuLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_rcasLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_lpmLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_casPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_easuPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_rcasPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_lpmPipeLayout = VK_NULL_HANDLE;
    VkPipeline m_casPipeline = VK_NULL_HANDLE;
    VkPipeline m_easuPipeline = VK_NULL_HANDLE;
    VkPipeline m_rcasPipeline = VK_NULL_HANDLE;
    VkPipeline m_lpmPipeline = VK_NULL_HANDLE;
    struct Ubuf {
        VkBuffer buf = VK_NULL_HANDLE;
        VmaAllocation alloc = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
    };
    Ubuf m_casUbo{};
    Ubuf m_fsrEasuUbo{};
    Ubuf m_fsrRcasUbo{};
    Ubuf m_lpmUbo{};
};
