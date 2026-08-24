#pragma once

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>

class VmaAllocatorWrapper {
   public:
    VmaAllocatorWrapper() = default;
    ~VmaAllocatorWrapper();

    VmaAllocatorWrapper(const VmaAllocatorWrapper&) = delete;
    auto operator=(const VmaAllocatorWrapper&) -> VmaAllocatorWrapper& = delete;
    VmaAllocatorWrapper(VmaAllocatorWrapper&&) = delete;
    auto operator=(VmaAllocatorWrapper&&) -> VmaAllocatorWrapper& = delete;

    auto init(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device) -> bool;
    auto destroy() -> void;

    [[nodiscard]] auto get() const -> VmaAllocator {
        return m_allocator;
    }

   private:
    VmaAllocator m_allocator = VK_NULL_HANDLE;
};
