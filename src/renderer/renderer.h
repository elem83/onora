#pragma once

#include "buffer_manager.h"
#include "descriptors.h"
#include "material_manager.h"
#include "mesh_loader.h"
#include "texture_manager.h"
#include "vma_allocator.h"

#include <array>
#include <glm/mat4x4.hpp>
#include <vector>
#include <vulkan/vulkan.h>

struct GLFWwindow;

struct PushConstants {
    glm::mat4 model;
};

struct RenderObject {
    MeshPrimitive* mesh;
    glm::mat4 transform;
};

class Renderer {
   public:
    Renderer() = default;
    ~Renderer() = default;

    Renderer(const Renderer&) = delete;
    auto operator=(const Renderer&) -> Renderer& = delete;
    Renderer(Renderer&&) = delete;
    auto operator=(Renderer&&) -> Renderer& = delete;

    auto initialize(GLFWwindow* window) -> bool;
    auto drawFrame(GLFWwindow* window, const std::vector<RenderObject>& objects, const CameraData& camera) -> void;
    auto shutdown() -> void;

    auto getDevice() const -> VkDevice {
        return m_device;
    }
    auto getPhysicalDevice() const -> VkPhysicalDevice {
        return m_physicalDevice;
    }
    auto getVmaAllocator() const -> VmaAllocator {
        return m_vmaAllocator.get();
    }
    auto getGraphicsQueue() const -> VkQueue {
        return m_graphicsQueue;
    }
    auto getCommandPool() const -> VkCommandPool {
        return m_commandPool;
    }
    auto getCurrentFrame() const -> uint32_t {
        return m_currentFrame;
    }
    auto getSwapchainExtent() const -> VkExtent2D {
        return m_swapchainExtent;
    }
    auto getGlobalDescriptorSet() const -> VkDescriptorSet {
        return m_globalDescriptorSet;
    }
    auto getGlobalDescriptorLayout() const -> VkDescriptorSetLayout {
        return m_bindlessLayout;
    }
    auto getBufferManager() -> BufferManager& {
        return m_bufferManager;
    }
    auto getTextureManager() -> TextureManager& {
        return m_textureManager;
    }
    auto getMaterialManager() -> MaterialManager& {
        return m_materialManager;
    }

    auto beginSingleTimeCommands() -> VkCommandBuffer;
    auto endSingleTimeCommands(VkCommandBuffer cmd) -> void;

   private:
    auto createInstance() -> bool;
    auto createSurface(GLFWwindow* window) -> bool;
    auto pickPhysicalDevice() -> bool;
    auto createLogicalDevice() -> bool;
    auto createSwapchain(GLFWwindow* window) -> bool;
    auto createDepthResources() -> bool;
    auto createPipelines() -> bool;
    auto createCommandPool() -> bool;
    auto createCommandBuffers() -> void;
    auto createSyncObjects() -> void;
    auto recreateFrameResources() -> void;
    auto recreateSwapchain(GLFWwindow* window) -> void;
    auto cleanupSwapchain() -> void;

    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    uint32_t m_graphicsQueueFamily = 0;
    uint32_t m_presentQueueFamily = 0;
    VkQueue m_graphicsQueue = VK_NULL_HANDLE;
    VkQueue m_presentQueue = VK_NULL_HANDLE;

    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkFormat m_swapchainFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D m_swapchainExtent = {};
    std::vector<VkImage> m_swapchainImages;
    std::vector<VkImageView> m_swapchainImageViews;

    VkImage m_depthImage = VK_NULL_HANDLE;
    VkImageView m_depthImageView = VK_NULL_HANDLE;
    VmaAllocation m_depthAllocation = VK_NULL_HANDLE;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;

    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_meshPipeline = VK_NULL_HANDLE;

    VmaAllocatorWrapper m_vmaAllocator;

    DescriptorAllocator m_descriptorAllocator;
    VkDescriptorSetLayout m_bindlessLayout = VK_NULL_HANDLE;
    VkDescriptorSet m_globalDescriptorSet = VK_NULL_HANDLE;
    VkDescriptorPool m_globalDescriptorPool = VK_NULL_HANDLE;

    GpuBuffer m_cameraUBO{};

    BufferManager m_bufferManager;
    TextureManager m_textureManager;
    MaterialManager m_materialManager;

    bool m_descriptorIndexingSupported = false;

    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> m_commandBuffers;

    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT> m_imageAvailableSemaphores{};
    std::vector<VkSemaphore> m_renderFinishedSemaphores;
    std::array<VkFence, MAX_FRAMES_IN_FLIGHT> m_inFlightFences{};
    std::vector<VkFence> m_imagesInFlight;
    uint32_t m_currentFrame = 0;
};
