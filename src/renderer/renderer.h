#pragma once

#include "buffer_manager.h"
#include "descriptors.h"
#include "ibl.h"
#include "light.h"
#include "material_manager.h"
#include "postprocess.h"
#include "profiler.h"
#include "texture_manager.h"
#include "vma_allocator.h"

#include <chrono>

#include "../thread_pool.h"

#include <array>
#include <functional>
#include <glm/mat4x4.hpp>
#include <numbers>
#include <vector>
#include <vulkan/vulkan.h>

struct GLFWwindow;

struct RenderObject;

struct PushConstants {
    glm::mat4 model;
    uint32_t materialIndex;
    float screenWidth;
    float screenHeight;
    float _pad0;
};

struct IndirectInstanceData {
    glm::mat4 model{1.0f};
    uint32_t materialIndex = 0;
    uint32_t _pad0 = 0;
    uint32_t _pad1 = 0;
    uint32_t _pad2 = 0;
};
static_assert(sizeof(IndirectInstanceData) == 80);

inline constexpr uint32_t MAX_INDIRECT_DRAWS = 4096;

class Renderer {
   public:
    Renderer() = default;
    ~Renderer() = default;

    Renderer(const Renderer&) = delete;
    auto operator=(const Renderer&) -> Renderer& = delete;
    Renderer(Renderer&&) = delete;
    auto operator=(Renderer&&) -> Renderer& = delete;

    auto initialize(GLFWwindow* window) -> bool;
    auto drawFrame(GLFWwindow* window, const std::vector<RenderObject>& objects, const CameraData& camera,
                   const LightData& lightData) -> void;
    auto shutdown() -> void;

    [[nodiscard]] auto getDevice() const -> VkDevice {
        return m_device;
    }
    [[nodiscard]] auto getPhysicalDevice() const -> VkPhysicalDevice {
        return m_physicalDevice;
    }
    [[nodiscard]] auto getVmaAllocator() const -> VmaAllocator {
        return m_vmaAllocator.get();
    }
    [[nodiscard]] auto getGraphicsQueue() const -> VkQueue {
        return m_graphicsQueue;
    }
    [[nodiscard]] auto getCommandPool() const -> VkCommandPool {
        return m_commandPool;
    }
    [[nodiscard]] auto getCurrentFrame() const -> uint32_t {
        return m_currentFrame;
    }
    [[nodiscard]] auto getSwapchainExtent() const -> VkExtent2D {
        return m_swapchainExtent;
    }
    [[nodiscard]] auto getMsaaSamples() const -> VkSampleCountFlagBits {
        return m_msaaSamples;
    }
    auto setMsaaSamples(VkSampleCountFlagBits samples) -> void;
    auto getBufferManager() -> BufferManager& {
        return m_bufferManager;
    }
    auto getTextureManager() -> TextureManager& {
        return m_textureManager;
    }
    auto getMaterialManager() -> MaterialManager& {
        return m_materialManager;
    }
    auto getIblManager() -> IblManager& {
        return m_iblManager;
    }

    auto beginSingleTimeCommands() -> VkCommandBuffer;
    auto endSingleTimeCommands(VkCommandBuffer cmd) -> void;

    auto createMaterialDescriptorSet(MaterialHandle material) -> VkDescriptorSet;
    auto updateMaterialSsboDescriptor() -> void;
    auto updateInstanceDescriptors() -> void;
    auto setIndirectEnabled(bool enabled) -> void {
        m_enableIndirect = enabled;
    }
    [[nodiscard]] auto isIndirectEnabled() const -> bool {
        return m_enableIndirect;
    }
    auto updateIBLDescriptors() -> void;
    auto updateSkyboxDescriptor() -> void;
    auto clearMaterialDescriptorSets() -> void {
        m_materialDescriptorSets.clear();
        m_materialSsboDescriptorSet = VK_NULL_HANDLE;
    }
    auto setShadowDirty() -> void {
        m_shadowDirty = true;
    }
    [[nodiscard]] auto isShadowDirty() const -> bool {
        return m_shadowDirty;
    }
    auto getProfiler() -> FrameProfiler& {
        return m_profiler;
    }
    [[nodiscard]] auto getProfiler() const -> const FrameProfiler& {
        return m_profiler;
    }
    auto setGameHudCallback(std::function<void()> cb) -> void {
        m_gameHudCallback = std::move(cb);
    }

   private:
    auto createInstance() -> bool;
    auto createSurface(GLFWwindow* window) -> bool;
    auto pickPhysicalDevice() -> bool;
    auto createLogicalDevice() -> bool;
    auto createSwapchain(GLFWwindow* window) -> bool;
    auto createDepthResources() -> bool;
    auto createMsaaResources() -> bool;
    auto destroyMsaaResources() -> void;
    auto getMaxUsableSampleCount(VkSampleCountFlagBits requested) -> VkSampleCountFlagBits;
    auto createPipelines() -> bool;
    auto createDepthPrepassPipeline() -> bool;
    auto destroyPipelines() -> void;
    auto createCommandPool() -> bool;
    auto createCommandBuffers() -> void;
    auto createSyncObjects() -> void;
    auto recreateFrameResources() -> void;
    auto recreateSwapchain(GLFWwindow* window) -> void;
    auto cleanupSwapchain() -> void;
    auto updateGlobalDescriptorSet() -> void;
    auto createTileBuffers() -> void;
    auto createLightCullPipeline() -> bool;
    auto createSkyboxPipeline() -> void;
    auto createSkyboxDescriptorLayout(VkDevice device) -> VkDescriptorSetLayout;
    auto dispatchLightCulling(VkCommandBuffer cmd) -> void;
    auto createQueryPool() -> void;
    auto createImguiPool() -> bool;
    auto initImgui(GLFWwindow* window) -> bool;
    auto shutdownImgui() -> void;
    auto createHdrResources() -> bool;
    auto destroyHdrResources() -> void;
    auto createPostProcessImages() -> bool;
    auto destroyPostProcessImages() -> void;
    auto resetImageLayouts() -> void;
    auto createShadowResources() -> bool;
    auto destroyShadowResources() -> void;
    auto createShadowPipeline() -> bool;
    auto createIndirectPipelines() -> bool;
    auto recordIndirectMain(VkCommandBuffer cmd, const std::vector<RenderObject>& list, VkExtent2D extent,
                            bool doPrepass) -> bool;
    auto recordIndirectShadow(VkCommandBuffer cmd, const std::vector<RenderObject>& objects) -> bool;
    auto renderShadowMap(VkCommandBuffer cmd, const std::vector<RenderObject>& objects) -> void;
    auto applyPendingMsaaChange() -> void;

    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_debugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    uint32_t m_graphicsQueueFamily = 0;
    uint32_t m_presentQueueFamily = 0;
    uint32_t m_computeQueueFamily = UINT32_MAX;
    VkQueue m_graphicsQueue = VK_NULL_HANDLE;
    VkQueue m_presentQueue = VK_NULL_HANDLE;
    VkQueue m_computeQueue = VK_NULL_HANDLE;
    VkCommandPool m_computePool = VK_NULL_HANDLE;
    VkCommandBuffer m_computeCmd = VK_NULL_HANDLE;
    VkFence m_computeFence = VK_NULL_HANDLE;
    VkSemaphore m_computeSemaphore = VK_NULL_HANDLE;

    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkFormat m_swapchainFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D m_swapchainExtent = {};
    std::vector<VkImage> m_swapchainImages;
    std::vector<VkImageView> m_swapchainImageViews;

    VkSampleCountFlagBits m_msaaSamples = VK_SAMPLE_COUNT_4_BIT;
    VkSampleCountFlagBits m_pendingMsaaSamples = VK_SAMPLE_COUNT_4_BIT;
    bool m_msaaPending = false;
    VkImage m_msaaColorImage = VK_NULL_HANDLE;
    VkImageView m_msaaColorView = VK_NULL_HANDLE;
    VmaAllocation m_msaaColorAllocation = VK_NULL_HANDLE;

    VkImage m_depthImage = VK_NULL_HANDLE;
    VkImageView m_depthImageView = VK_NULL_HANDLE;
    VmaAllocation m_depthAllocation = VK_NULL_HANDLE;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;

    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_meshPipeline = VK_NULL_HANDLE;
    VkPipeline m_meshPipelineAlpha = VK_NULL_HANDLE;
    VkPipeline m_depthPrepassPipeline = VK_NULL_HANDLE;
    VkPipeline m_meshPipelineNoWrite = VK_NULL_HANDLE;
    bool m_enableDepthPrepass = false;
    bool m_enableFrustumCulling = true;
    bool m_enableIndirect = false;
    bool m_multiDrawIndirect = false;

    VmaAllocatorWrapper m_vmaAllocator;

    DescriptorAllocator m_descriptorAllocator;
    VkDescriptorSetLayout m_globalDescLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_materialDescLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_materialSsboDescLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_instanceDescLayout = VK_NULL_HANDLE;
    VkDescriptorSet m_globalDescriptorSet = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_globalDescriptorSets{};
    VkDescriptorSet m_materialSsboDescriptorSet = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_instanceDescriptorSets{};
    std::array<GpuBuffer, MAX_FRAMES_IN_FLIGHT> m_indirectBuffers{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT> m_indirectMapped{};
    std::array<GpuBuffer, MAX_FRAMES_IN_FLIGHT> m_instanceBuffers{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT> m_instanceMapped{};
    std::array<GpuBuffer, MAX_FRAMES_IN_FLIGHT> m_shadowIndirectBuffers{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT> m_shadowIndirectMapped{};
    std::array<GpuBuffer, MAX_FRAMES_IN_FLIGHT> m_shadowInstanceBuffers{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT> m_shadowInstanceMapped{};
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_shadowInstanceDescriptorSets{};
    VkPipeline m_meshPipelineIndirect = VK_NULL_HANDLE;
    VkPipeline m_meshPipelineNoWriteIndirect = VK_NULL_HANDLE;
    VkPipeline m_shadowPipelineIndirect = VK_NULL_HANDLE;

    std::array<GpuBuffer, MAX_FRAMES_IN_FLIGHT> m_cameraUBOs{};
    std::array<GpuBuffer, MAX_FRAMES_IN_FLIGHT> m_lightSSBOs{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT> m_cameraMapped{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT> m_lightMapped{};
    GpuBuffer m_cameraUBO{};
    GpuBuffer m_lightSSBO{};
    void* m_cameraMappedLegacy = nullptr;
    void* m_lightMappedLegacy = nullptr;

    BufferManager m_bufferManager;
    TextureManager m_textureManager;
    MaterialManager m_materialManager;
    IblManager m_iblManager;

    std::vector<VkDescriptorSet> m_materialDescriptorSets;

    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> m_commandBuffers;

    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT> m_imageAvailableSemaphores{};
    std::vector<VkSemaphore> m_renderFinishedSemaphores;
    std::array<VkFence, MAX_FRAMES_IN_FLIGHT> m_inFlightFences{};
    std::vector<VkFence> m_imagesInFlight;
    uint32_t m_currentFrame = 0;

    static constexpr uint32_t TILE_SIZE = 16;
    static constexpr uint32_t MAX_LIGHTS_PER_TILE = 32;
    GpuBuffer m_tileLightCount{};
    GpuBuffer m_tileLightIndices{};

    VkPipelineLayout m_lightCullPipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_lightCullPipeline = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_lightCullDescLayout = VK_NULL_HANDLE;
    VkDescriptorSet m_lightCullDescriptorSet = VK_NULL_HANDLE;

    VkDescriptorSetLayout m_skyboxDescLayout = VK_NULL_HANDLE;
    VkDescriptorSet m_skyboxDescSet = VK_NULL_HANDLE;
    VkPipelineLayout m_skyboxPipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_skyboxPipeline = VK_NULL_HANDLE;

    VkQueryPool m_queryPool = VK_NULL_HANDLE;
    VkDescriptorPool m_imguiPool = VK_NULL_HANDLE;
    double m_gpuMs = 0.0;
    double m_fps = 0.0;
    uint32_t m_frameTriCount = 0;
    uint32_t m_culledCount = 0;
    uint32_t m_drawnCount = 0;
    std::chrono::steady_clock::time_point m_lastFpsTime{};
    uint32_t m_fpsFrameCount = 0;

    VkFormat m_hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImage m_hdrImage = VK_NULL_HANDLE;
    VkImageView m_hdrView = VK_NULL_HANDLE;
    VmaAllocation m_hdrAlloc = VK_NULL_HANDLE;
    VkImageLayout m_hdrLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage m_hdrMsaaImage = VK_NULL_HANDLE;
    VkImageView m_hdrMsaaView = VK_NULL_HANDLE;
    VmaAllocation m_hdrMsaaAlloc = VK_NULL_HANDLE;
    VkImageLayout m_hdrMsaaLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage m_postPingImage = VK_NULL_HANDLE;
    VkImageView m_postPingView = VK_NULL_HANDLE;
    VmaAllocation m_postPingAlloc = VK_NULL_HANDLE;
    VkImageLayout m_postPingLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage m_postPongImage = VK_NULL_HANDLE;
    VkImageView m_postPongView = VK_NULL_HANDLE;
    VmaAllocation m_postPongAlloc = VK_NULL_HANDLE;
    VkImageLayout m_postPongLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage m_fsrIntermediateImage = VK_NULL_HANDLE;
    VkImageView m_fsrIntermediateView = VK_NULL_HANDLE;
    VmaAllocation m_fsrIntermediateAlloc = VK_NULL_HANDLE;
    VkImageLayout m_fsrIntermediateLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout m_depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    PostProcess m_postProcess;
    PostProcessSettings m_ppSettings{};

    static constexpr uint32_t SHADOW_MAP_SIZE = 2048;
    VkImage m_shadowImage = VK_NULL_HANDLE;
    VkImageView m_shadowView = VK_NULL_HANDLE;
    VmaAllocation m_shadowAlloc = VK_NULL_HANDLE;
    VkSampler m_shadowSampler = VK_NULL_HANDLE;
    VkFormat m_shadowFormat = VK_FORMAT_D32_SFLOAT;
    VkImageLayout m_shadowLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineLayout m_shadowPipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_shadowPipeline = VK_NULL_HANDLE;
    std::vector<RenderObject> m_visibleObjects;
    std::vector<RenderObject> m_shadowVisibleObjects;
    std::array<std::vector<VkCommandPool>, MAX_FRAMES_IN_FLIGHT> m_secondaryPools{};
    std::array<std::vector<VkCommandBuffer>, MAX_FRAMES_IN_FLIGHT> m_secondaryCmds{};
    bool m_enableSecondary = false;
    ThreadPool m_cullPool{std::max(2u, std::thread::hardware_concurrency())};
    mutable std::vector<std::vector<RenderObject>> m_cullLocals;
    mutable std::vector<std::future<void>> m_cullFuts;
    std::vector<VkCommandBuffer> m_execCmdsTmp;
    std::vector<std::future<void>> m_secondaryFutsTmp;

    bool m_enableShadows = true;
    bool m_cacheShadows = false;
    bool m_shadowDirty = true;
    float m_shadowBias = 0.0009f;
    glm::mat4 m_prevLightViewProj{0.0f};
    glm::vec4 m_prevLightDir{0.0f};
    uint32_t m_prevShadowObjectsCount = 0;
    glm::vec3 m_sunDir{-std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>,
                       -std::numbers::inv_sqrt3_v<float>};
    bool m_sunOverride = false;

    FrameProfiler m_profiler;
    std::function<void()> m_gameHudCallback;
};
