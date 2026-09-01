#pragma once

#include "vma_allocator.h"

#include <array>
#include <glm/glm.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <span>
#include <vulkan/vulkan.h>

static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent;

    static auto getBindingDescription() -> VkVertexInputBindingDescription {
        return {.binding = 0, .stride = sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX};
    }

    static auto getAttributeDescriptions() -> std::array<VkVertexInputAttributeDescription, 4> {
        return {{
            {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Vertex, position)},
            {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Vertex, normal)},
            {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(Vertex, uv)},
            {.location = 3, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = offsetof(Vertex, tangent)},
        }};
    }
};

struct GpuBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    uint32_t size = 0;
};

struct CameraData {
    glm::mat4 view;
    glm::mat4 projection;
    glm::vec4 position;
    glm::mat4 lightViewProj = glm::mat4(1.0f);
    glm::vec4 lightDir = glm::vec4(0.0f);
    glm::vec4 shadowParams = glm::vec4(1.0f, 0.005f, 0.0f, 0.0f);
};

class BufferManager {
   public:
    auto init(VkDevice device, VkPhysicalDevice physicalDevice, VmaAllocator allocator, VkQueue graphicsQueue) -> void;
    auto destroy() -> void;

    [[nodiscard]] auto getAllocator() const -> VmaAllocator {
        return m_allocator;
    }

    auto createVertexBuffer(std::span<const Vertex> vertices) -> GpuBuffer;
    auto createIndexBuffer(std::span<const uint32_t> indices) -> GpuBuffer;
    auto createUniformBuffer(uint32_t size) -> GpuBuffer;
    auto createStorageBuffer(uint32_t size) -> GpuBuffer;
    auto createGpuStorageBuffer(uint32_t size) -> GpuBuffer;
    auto destroyBuffer(const GpuBuffer& buf) -> void;

    auto frameAllocate(uint32_t size) -> std::pair<void*, VkBuffer>;
    auto beginFrame() -> void;

   private:
    auto createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VmaMemoryUsage memoryUsage, VkBuffer* outBuffer,
                      VmaAllocation* outAllocation) -> void;
    auto stagingUpload(const void* data, uint32_t size, VkBuffer dst, VkDeviceSize dstOffset) -> void;

    VkDevice m_device = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    VkQueue m_graphicsQueue = VK_NULL_HANDLE;

    struct FrameData {
        VkBuffer ringBuffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        uint8_t* mapped = nullptr;
        uint32_t offset = 0;
        uint32_t size = 16 * 1024 * 1024;  // 16 MB ring buffer
    };
    std::array<FrameData, MAX_FRAMES_IN_FLIGHT> m_frameData;
    uint32_t m_currentFrame = 0;

    VkCommandPool m_stagingPool = VK_NULL_HANDLE;
    VkCommandBuffer m_stagingCmd = VK_NULL_HANDLE;
    VkFence m_stagingFence = VK_NULL_HANDLE;
};
