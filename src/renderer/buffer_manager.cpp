#include "buffer_manager.h"

#include <cstring>

#include <print>
#include <volk.h>

auto BufferManager::init(VkDevice device, VkPhysicalDevice physicalDevice, VmaAllocator allocator,
                         VkQueue graphicsQueue) -> void {
    m_device = device;
    m_physicalDevice = physicalDevice;
    m_allocator = allocator;
    m_graphicsQueue = graphicsQueue;

    // create staging pool for uploads
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    vkCreateCommandPool(m_device, &poolInfo, nullptr, &m_stagingPool);

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = m_stagingPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    vkAllocateCommandBuffers(m_device, &allocInfo, &m_stagingCmd);

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    vkCreateFence(m_device, &fenceInfo, nullptr, &m_stagingFence);

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        auto& frame = m_frameData[i];
        VkBufferCreateInfo bufInfo{};
        bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufInfo.size = frame.size;
        bufInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo vmaInfo{};
        vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

        if (vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &frame.ringBuffer, &frame.allocation, nullptr) !=
            VK_SUCCESS) {
            frame.ringBuffer = VK_NULL_HANDLE;
            frame.allocation = VK_NULL_HANDLE;
            frame.mapped = nullptr;
            continue;
        }
        if (vmaMapMemory(m_allocator, frame.allocation, reinterpret_cast<void**>(&frame.mapped)) != VK_SUCCESS) {
            frame.mapped = nullptr;
        }
        frame.offset = 0;
    }
}

auto BufferManager::destroy() -> void {
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        auto& frame = m_frameData[i];
        if (frame.ringBuffer) {
            vmaUnmapMemory(m_allocator, frame.allocation);
            vmaDestroyBuffer(m_allocator, frame.ringBuffer, frame.allocation);
        }
    }
    if (m_stagingFence) {
        vkDestroyFence(m_device, m_stagingFence, nullptr);
    }
    if (m_stagingCmd) {
        vkFreeCommandBuffers(m_device, m_stagingPool, 1, &m_stagingCmd);
    }
    if (m_stagingPool) {
        vkDestroyCommandPool(m_device, m_stagingPool, nullptr);
    }
}

auto BufferManager::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VmaMemoryUsage memoryUsage,
                                 VkBuffer* outBuffer, VmaAllocation* outAllocation) -> void {
    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = usage;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = memoryUsage;

    vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, outBuffer, outAllocation, nullptr);
}

auto BufferManager::stagingUpload(const void* data, uint32_t size, VkBuffer dst, VkDeviceSize dstOffset) -> void {
    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_CPU_ONLY, &stagingBuffer, &stagingAlloc);

    void* mapped = nullptr;
    vmaMapMemory(m_allocator, stagingAlloc, &mapped);
    memcpy(mapped, data, size);
    vmaUnmapMemory(m_allocator, stagingAlloc);

    vkResetFences(m_device, 1, &m_stagingFence);
    vkResetCommandBuffer(m_stagingCmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(m_stagingCmd, &beginInfo);

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = 0;
    copyRegion.dstOffset = dstOffset;
    copyRegion.size = size;
    vkCmdCopyBuffer(m_stagingCmd, stagingBuffer, dst, 1, &copyRegion);

    vkEndCommandBuffer(m_stagingCmd);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &m_stagingCmd;
    vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, m_stagingFence);
    vkWaitForFences(m_device, 1, &m_stagingFence, VK_TRUE, UINT64_MAX);

    vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);
}

auto BufferManager::createVertexBuffer(std::span<const Vertex> vertices) -> GpuBuffer {
    GpuBuffer result{};
    result.size = static_cast<uint32_t>(vertices.size() * sizeof(Vertex));

    createBuffer(result.size,
                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                 VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, &result.buffer, &result.allocation);

    stagingUpload(vertices.data(), result.size, result.buffer, 0);
    return result;
}

auto BufferManager::createIndexBuffer(std::span<const uint32_t> indices) -> GpuBuffer {
    GpuBuffer result{};
    result.size = static_cast<uint32_t>(indices.size() * sizeof(uint32_t));

    createBuffer(result.size,
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                 VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, &result.buffer, &result.allocation);

    stagingUpload(indices.data(), result.size, result.buffer, 0);
    return result;
}

auto BufferManager::createHostIndirectBuffer(uint32_t size) -> GpuBuffer {
    GpuBuffer result{};
    result.size = size;

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

    VmaAllocationInfo allocInfo{};
    vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &result.buffer, &result.allocation, &allocInfo);
    return result;
}

auto BufferManager::createUniformBuffer(uint32_t size) -> GpuBuffer {
    GpuBuffer result{};
    result.size = size;

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

    vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &result.buffer, &result.allocation, nullptr);
    return result;
}

auto BufferManager::createStorageBuffer(uint32_t size) -> GpuBuffer {
    GpuBuffer result{};
    result.size = size;

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

    vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &result.buffer, &result.allocation, nullptr);

    return result;
}

auto BufferManager::createGpuStorageBuffer(uint32_t size) -> GpuBuffer {
    GpuBuffer result{};
    result.size = size;

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    VkResult res = vmaCreateBuffer(m_allocator, &bufInfo, &vmaInfo, &result.buffer, &result.allocation, nullptr);
    if (res != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create GPU storage buffer (size={}): {}", size, static_cast<int>(res));
        result.buffer = VK_NULL_HANDLE;
        result.allocation = VK_NULL_HANDLE;
        result.size = 0;
    }

    return result;
}

auto BufferManager::destroyBuffer(const GpuBuffer& buf) -> void {
    if (buf.buffer) {
        vmaDestroyBuffer(m_allocator, buf.buffer, buf.allocation);
    }
}

auto BufferManager::frameAllocate(uint32_t size) -> std::pair<void*, VkBuffer> {
    auto& frame = m_frameData[m_currentFrame];
    uint32_t alignedOffset = (frame.offset + 15) & ~15u;  // align to 16 bytes
    if (alignedOffset + size > frame.size) {
        std::println(stderr, "Onora: frame ring buffer overflow");
        return {nullptr, VK_NULL_HANDLE};
    }
    void* ptr = frame.mapped + alignedOffset;
    frame.offset = alignedOffset + size;
    return {ptr, frame.ringBuffer};
}

auto BufferManager::beginFrame() -> void {
    m_frameData[m_currentFrame].offset = 0;
    m_currentFrame = (m_currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
}
