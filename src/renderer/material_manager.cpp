#include "material_manager.h"

#include <cstring>

#include <print>

auto MaterialManager::init(VkDevice device, BufferManager& bufferManager) -> void {
    m_device = device;
    m_bufferManager = &bufferManager;

    PbrMaterial defaultMat{};
    m_materials.push_back(defaultMat);
    m_gpuData.push_back(MaterialGpuData::fromPbrMaterial(defaultMat));
}

auto MaterialManager::clear() -> void {
    if (m_ssbo.buffer) {
        vmaDestroyBuffer(m_bufferManager->getAllocator(), m_ssbo.buffer, m_ssbo.allocation);
        m_ssbo = {};
    }
    m_materials.clear();
    m_gpuData.clear();
    PbrMaterial defaultMat{};
    m_materials.push_back(defaultMat);
    m_gpuData.push_back(MaterialGpuData::fromPbrMaterial(defaultMat));
    m_dirty = true;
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
        return AlphaMode::OPAQUE_;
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

    VmaAllocator allocator = m_bufferManager->getAllocator();

    // Destroy the old buffer if it exists
    if (m_ssbo.buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator, m_ssbo.buffer, m_ssbo.allocation);
        m_ssbo = {};
    }

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = newSize;
    bufInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    vmaInfo.usage = VMA_MEMORY_USAGE_CPU_ONLY;

    if (vmaCreateBuffer(allocator, &bufInfo, &vmaInfo, &m_ssbo.buffer, &m_ssbo.allocation, nullptr) != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to recreate material SSBO");
        return;
    }

    m_ssbo.size = static_cast<uint32_t>(newSize);

    void* data = nullptr;
    vmaMapMemory(allocator, m_ssbo.allocation, &data);
    memcpy(data, m_gpuData.data(), newSize);
    vmaUnmapMemory(allocator, m_ssbo.allocation);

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
