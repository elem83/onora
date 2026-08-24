#include "descriptors.h"

#include <print>
#include <volk.h>

auto DescriptorAllocator::init(VkDevice device, uint32_t maxSets, std::span<PoolSizeRatio> poolRatios) -> void {
    m_device = device;
    m_poolRatios.assign(poolRatios.begin(), poolRatios.end());
    m_setsPerPool = maxSets;

    grabPool();
}

auto DescriptorAllocator::grabPool() -> VkDescriptorPool {
    std::vector<VkDescriptorPoolSize> sizes;
    sizes.reserve(m_poolRatios.size());
    for (auto& ratio : m_poolRatios) {
        sizes.emplace_back(ratio.type, static_cast<uint32_t>(ratio.ratio * m_setsPerPool));
    }

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = m_setsPerPool;
    poolInfo.poolSizeCount = static_cast<uint32_t>(sizes.size());
    poolInfo.pPoolSizes = sizes.data();

    VkDescriptorPool pool = VK_NULL_HANDLE;
    vkCreateDescriptorPool(m_device, &poolInfo, nullptr, &pool);
    m_readyPools.push_back(pool);
    return pool;
}

auto DescriptorAllocator::clearPools() -> void {
    for (auto pool : m_readyPools) {
        vkResetDescriptorPool(m_device, pool, 0);
    }
    m_fullPools = m_readyPools;
    m_readyPools.clear();
    grabPool();
}

auto DescriptorAllocator::allocate(VkDescriptorSetLayout layout) -> VkDescriptorSet {
    VkDescriptorPool pool = m_readyPools.back();

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = pool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &layout;

    VkDescriptorSet set = VK_NULL_HANDLE;
    VkResult result = vkAllocateDescriptorSets(m_device, &allocInfo, &set);

    if (result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL) {
        m_fullPools.push_back(pool);
        m_readyPools.pop_back();
        pool = grabPool();
        allocInfo.descriptorPool = pool;
        result = vkAllocateDescriptorSets(m_device, &allocInfo, &set);
    }

    if (result != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to allocate descriptor set: {}", static_cast<int>(result));
    }

    return set;
}

auto DescriptorAllocator::destroy() -> void {
    for (auto pool : m_fullPools) {
        vkDestroyDescriptorPool(m_device, pool, nullptr);
    }
    for (auto pool : m_readyPools) {
        vkDestroyDescriptorPool(m_device, pool, nullptr);
    }
    m_fullPools.clear();
    m_readyPools.clear();
}

auto createBindlessLayout(VkDevice device, bool descriptorIndexingSupported) -> VkDescriptorSetLayout {
    if (descriptorIndexingSupported) {
        // bindless layout with variable count and update after bind
        std::array<VkDescriptorSetLayoutBinding, 4> bindings{};

        // binding 0: array of combined image samplers (textures)
        bindings[0].binding = 0;
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[0].descriptorCount = 4096;
        bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        // binding 1: camera uniform buffer
        bindings[1].binding = 1;
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        bindings[1].descriptorCount = 1;
        bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        // binding 2: material storage buffer
        bindings[2].binding = 2;
        bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[2].descriptorCount = 1;
        bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        // binding 3: light storage buffer (VARIABLE_DESCRIPTOR_COUNT on last bnding)
        bindings[3].binding = 3;
        bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[3].descriptorCount = 1;
        bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags{};
        bindingFlags.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;

        std::array<VkDescriptorBindingFlags, 4> flags = {
            VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT_EXT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT_EXT,
            0,
            0,
            VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT_EXT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT_EXT |
                VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT_EXT,
        };
        bindingFlags.bindingCount = static_cast<uint32_t>(flags.size());
        bindingFlags.pBindingFlags = flags.data();

        VkDescriptorSetLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT_EXT;
        layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
        layoutInfo.pBindings = bindings.data();
        layoutInfo.pNext = &bindingFlags;

        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout);
        return layout;
    }

    // fallback: standard layout without bindless features
    std::array<VkDescriptorSetLayoutBinding, 4> bindings{};

    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();

    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout);
    return layout;
}

auto createGlobalDescriptorPool(VkDevice device, bool descriptorIndexingSupported) -> VkDescriptorPool {
    std::array<VkDescriptorPoolSize, 4> poolSizes = {{
        {.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = descriptorIndexingSupported ? 4096u : 64u},
        {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 16},
        {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 16},
        {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 16},
    }};

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT_EXT;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();

    VkDescriptorPool pool = VK_NULL_HANDLE;
    vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool);
    return pool;
}

auto createGlobalDescriptorSet(VkDevice device, VkDescriptorSetLayout layout, VkDescriptorPool pool,
                               bool descriptorIndexingSupported) -> VkDescriptorSet {
    if (descriptorIndexingSupported) {
        VkDescriptorSetVariableDescriptorCountAllocateInfo variableCount{};
        variableCount.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO;
        variableCount.descriptorSetCount = 1;
        uint32_t maxDescriptorCount = 4096;
        variableCount.pDescriptorCounts = &maxDescriptorCount;

        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts = &layout;
        allocInfo.pNext = &variableCount;

        VkDescriptorSet set = VK_NULL_HANDLE;
        vkAllocateDescriptorSets(device, &allocInfo, &set);
        return set;
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &layout;
    allocInfo.descriptorPool = pool;

    VkDescriptorSet set = VK_NULL_HANDLE;
    vkAllocateDescriptorSets(device, &allocInfo, &set);
    return set;
}
