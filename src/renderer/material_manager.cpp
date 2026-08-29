#include "material_manager.h"

#include <cstring>

auto MaterialManager::init(VkDevice device, BufferManager& bufferManager) -> void {
    m_device = device;
    m_bufferManager = &bufferManager;

    PbrMaterial defaultMat{};
    m_materials.push_back(defaultMat);
    m_gpuData.push_back(MaterialGpuData::fromPbrMaterial(defaultMat));
}

auto MaterialManager::shutdown() -> void {
    if (m_ssbo.buffer) {
        vmaDestroyBuffer(m_bufferManager->getAllocator(), m_ssbo.buffer, m_ssbo.allocation);
        m_ssbo = {};
    }
    m_materials.clear();
    m_gpuData.clear();
}

auto MaterialManager::addMaterial(const PbrMaterial& material) -> MaterialHandle {
    auto handle = static_cast<MaterialHandle>(m_materials.size());
    m_materials.push_back(material);
    m_gpuData.push_back(MaterialGpuData::fromPbrMaterial(material));
    m_dirty = true;
    return handle;
}

auto MaterialManager::getMaterial(MaterialHandle handle) const -> const PbrMaterial& {
    return m_materials[handle];
}

auto MaterialManager::getAlphaMode(MaterialHandle handle) const -> AlphaMode {
    if (handle >= m_materials.size()) {
        return AlphaMode::OPAQUE;
    }
    return m_materials[handle].alphaMode;
}

auto MaterialManager::uploadToGpu() -> void {
    if (!m_dirty) {
        return;
    }

    VkDeviceSize newSize = m_gpuData.size() * sizeof(MaterialGpuData);
    if (newSize == 0) {
        return;
    }

    if (m_ssbo.buffer == VK_NULL_HANDLE || m_ssbo.size < newSize) {
        m_ssbo = m_bufferManager->createStorageBuffer(static_cast<uint32_t>(newSize));
    }

    void* mapped = nullptr;
    VmaAllocationCreateInfo info{};
    // for now, recreate the buffer with fresh data
    // TODO: do something about this
    VkBuffer newBuffer = VK_NULL_HANDLE;
    VmaAllocation newAlloc = VK_NULL_HANDLE;

    VmaAllocator allocator = m_bufferManager->getAllocator();
    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = newSize;
    bufInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

    vmaCreateBuffer(allocator, &bufInfo, &vmaInfo, &newBuffer, &newAlloc, nullptr);

    void* data = nullptr;
    vmaMapMemory(allocator, newAlloc, &data);
    memcpy(data, m_gpuData.data(), newSize);
    vmaUnmapMemory(allocator, newAlloc);

    if (m_ssbo.buffer) {
        vmaDestroyBuffer(allocator, m_ssbo.buffer, m_ssbo.allocation);
    }

    m_ssbo.buffer = newBuffer;
    m_ssbo.allocation = newAlloc;
    m_ssbo.size = static_cast<uint32_t>(newSize);
    m_dirty = false;
}

auto MaterialManager::uploadSingle(MaterialHandle handle) -> void {
    if (handle >= m_gpuData.size()) {
        return;
    }
    m_gpuData[handle] = MaterialGpuData::fromPbrMaterial(m_materials[handle]);
    m_dirty = true;
    uploadToGpu();
}

auto MaterialManager::getMaterialSsbo() const -> VkDescriptorBufferInfo {
    return {
        .buffer = m_ssbo.buffer,
        .offset = 0,
        .range = m_ssbo.size,
    };
}

auto MaterialManager::getMaterialGpuData(MaterialHandle handle) const -> const MaterialGpuData& {
    return m_gpuData[handle];
}
