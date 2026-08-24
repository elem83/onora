#pragma once

#include <vector>
#include <vulkan/vulkan.h>

struct GLFWwindow;

class Renderer {
   public:
    Renderer() = default;
    ~Renderer() = default;

    Renderer(const Renderer&) = delete;
    auto operator=(const Renderer&) -> Renderer& = delete;
    Renderer(Renderer&&) = delete;
    auto operator=(Renderer&&) -> Renderer& = delete;

    auto initialize(GLFWwindow* window) -> bool;
    auto drawFrame(GLFWwindow* window) -> void;
    auto shutdown() -> void;

   private:
    auto createInstance() -> bool;
    auto createSurface(GLFWwindow* window) -> bool;
    auto pickPhysicalDevice() -> bool;
    auto createLogicalDevice() -> bool;
    auto createSwapchain(GLFWwindow* window) -> bool;
    auto createRenderPass() -> bool;
    auto createPipeline() -> bool;
    auto createFramebuffers() -> bool;
    auto createCommandPool() -> bool;
    auto createCommandBuffers() -> bool;
    auto createSyncObjects() -> void;
    auto recreateFrameResources() -> void;
    auto recreateSwapchain(GLFWwindow* window) -> void;
    auto cleanupSwapchain() -> void;

    static constexpr int MAX_FRAMES_IN_FLIGHT = 2;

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

    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;

    std::vector<VkFramebuffer> m_framebuffers;

    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> m_commandBuffers;

    std::vector<VkSemaphore> m_imageAvailableSemaphores;
    std::vector<VkSemaphore> m_renderFinishedSemaphores;
    std::vector<VkFence> m_inFlightFences;
    std::vector<VkFence> m_imagesInFlight;
    uint32_t m_currentFrame = 0;
};
