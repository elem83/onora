#include "ibl.h"

#include <cstring>

#include "core/engine_cfg.h"

#include <array>
#include <fstream>
#include <print>
#include <volk.h>

namespace {

auto loadSpv(const char* path) -> std::vector<uint32_t> {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file.is_open()) {
        std::println(stderr, "Onora: failed to open shader: {}", path);
        return {};
    }
    size_t fileSize = static_cast<size_t>(file.tellg());
    std::vector<uint32_t> buffer(fileSize / sizeof(uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(fileSize));
    return buffer;
}

}  // namespace

auto IblManager::init(VkDevice device, VkPhysicalDevice physicalDevice, VmaAllocator allocator) -> void {
    m_device = device;
    m_physicalDevice = physicalDevice;
    m_allocator = allocator;

    // layout: binding 0 = STORAGE_IMAGE (output), binding 1 = SAMPLED_IMAGE (input), binding 2 = SAMPLER
    VkDescriptorSetLayoutBinding storageBinding{};
    storageBinding.binding = 0;
    storageBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    storageBinding.descriptorCount = 1;
    storageBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding sampledBinding{};
    sampledBinding.binding = 1;
    sampledBinding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    sampledBinding.descriptorCount = 1;
    sampledBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding samplerBinding{};
    samplerBinding.binding = 2;
    samplerBinding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    samplerBinding.descriptorCount = 1;
    samplerBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    std::array<VkDescriptorSetLayoutBinding, 3> bindings = {storageBinding, sampledBinding, samplerBinding};

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();
    vkCreateDescriptorSetLayout(m_device, &layoutInfo, nullptr, &m_computeDescLayout);

    std::array<VkDescriptorPoolSize, 3> poolSizes = {{
        {.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 64},
        {.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .descriptorCount = 64},
        {.type = VK_DESCRIPTOR_TYPE_SAMPLER, .descriptorCount = 64},
    }};
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 64;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    vkCreateDescriptorPool(m_device, &poolInfo, nullptr, &m_descPool);

    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    vkCreateSampler(m_device, &samplerInfo, nullptr, &m_sampler);

    createComputePipeline((onora::EngineCfg::shaderDir / "equirect_to_cubemap.spv").string(), m_computeDescLayout,
                          sizeof(uint32_t) * 2, &m_equirectPipeline, &m_equirectLayout);
    createComputePipeline((onora::EngineCfg::shaderDir / "irradiance_convolution.spv").string(), m_computeDescLayout,
                          sizeof(uint32_t) * 3, &m_irradiancePipeline, &m_irradianceLayout);
    createComputePipeline((onora::EngineCfg::shaderDir / "prefilter_env.spv").string(), m_computeDescLayout,
                          sizeof(uint32_t) * 4 + sizeof(float), &m_prefilterPipeline, &m_prefilterLayout);
    createComputePipeline((onora::EngineCfg::shaderDir / "brdf_lut.spv").string(), m_computeDescLayout, 0,
                          &m_brdfPipeline, &m_brdfLayout);
}

auto IblManager::destroy() -> void {
    if (m_equirectCubemapCubeView) {
        vkDestroyImageView(m_device, m_equirectCubemapCubeView, nullptr);
    }
    if (m_equirectCubemapArrayView) {
        vkDestroyImageView(m_device, m_equirectCubemapArrayView, nullptr);
    }
    if (m_equirectCubemap) {
        vmaDestroyImage(m_allocator, m_equirectCubemap, m_equirectCubemapAlloc);
    }

    if (m_irradianceCubeView) {
        vkDestroyImageView(m_device, m_irradianceCubeView, nullptr);
    }
    if (m_irradianceArrayView) {
        vkDestroyImageView(m_device, m_irradianceArrayView, nullptr);
    }
    if (m_irradianceImage) {
        vmaDestroyImage(m_allocator, m_irradianceImage, m_irradianceAlloc);
    }

    for (auto v : m_prefilteredMipViews) {
        vkDestroyImageView(m_device, v, nullptr);
    }
    m_prefilteredMipViews.clear();
    if (m_prefilteredCubeView) {
        vkDestroyImageView(m_device, m_prefilteredCubeView, nullptr);
    }
    if (m_prefilteredArrayView) {
        vkDestroyImageView(m_device, m_prefilteredArrayView, nullptr);
    }
    if (m_prefilteredImage) {
        vmaDestroyImage(m_allocator, m_prefilteredImage, m_prefilteredAlloc);
    }

    if (m_brdfLutView) {
        vkDestroyImageView(m_device, m_brdfLutView, nullptr);
    }
    if (m_brdfLutImage) {
        vmaDestroyImage(m_allocator, m_brdfLutImage, m_brdfLutAlloc);
    }

    if (m_equirectPipeline) {
        vkDestroyPipeline(m_device, m_equirectPipeline, nullptr);
    }
    if (m_equirectLayout) {
        vkDestroyPipelineLayout(m_device, m_equirectLayout, nullptr);
    }
    if (m_irradiancePipeline) {
        vkDestroyPipeline(m_device, m_irradiancePipeline, nullptr);
    }
    if (m_irradianceLayout) {
        vkDestroyPipelineLayout(m_device, m_irradianceLayout, nullptr);
    }
    if (m_prefilterPipeline) {
        vkDestroyPipeline(m_device, m_prefilterPipeline, nullptr);
    }
    if (m_prefilterLayout) {
        vkDestroyPipelineLayout(m_device, m_prefilterLayout, nullptr);
    }
    if (m_brdfPipeline) {
        vkDestroyPipeline(m_device, m_brdfPipeline, nullptr);
    }
    if (m_brdfLayout) {
        vkDestroyPipelineLayout(m_device, m_brdfLayout, nullptr);
    }

    if (m_descPool) {
        vkDestroyDescriptorPool(m_device, m_descPool, nullptr);
    }
    if (m_computeDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_computeDescLayout, nullptr);
    }
    if (m_sampler) {
        vkDestroySampler(m_device, m_sampler, nullptr);
    }
}

auto IblManager::allocDescSet() -> VkDescriptorSet {
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = m_descPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &m_computeDescLayout;

    VkDescriptorSet set = VK_NULL_HANDLE;
    vkAllocateDescriptorSets(m_device, &allocInfo, &set);
    return set;
}

auto IblManager::transitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                                 VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage, uint32_t baseMip,
                                 uint32_t mipCount, uint32_t layerCount) -> void {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = baseMip;
    barrier.subresourceRange.levelCount = mipCount;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = layerCount;

    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        barrier.srcAccessMask = 0;
    } else {
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    }
    barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

auto IblManager::createComputePipeline(const std::string& spvPath, VkDescriptorSetLayout descLayout, uint32_t pushSize,
                                       VkPipeline* outPipeline, VkPipelineLayout* outLayout) -> bool {
    auto code = loadSpv(spvPath.c_str());
    if (code.empty()) {
        return false;
    }

    VkShaderModuleCreateInfo moduleInfo{};
    moduleInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    moduleInfo.codeSize = code.size() * sizeof(uint32_t);
    moduleInfo.pCode = code.data();

    VkShaderModule shaderModule = VK_NULL_HANDLE;
    if (vkCreateShaderModule(m_device, &moduleInfo, nullptr, &shaderModule) != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create compute shader module: {}", spvPath);
        return false;
    }

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushRange.offset = 0;
    pushRange.size = pushSize;

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &descLayout;
    layoutInfo.pushConstantRangeCount = pushSize > 0 ? 1 : 0;
    layoutInfo.pPushConstantRanges = pushSize > 0 ? &pushRange : nullptr;

    if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, outLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(m_device, shaderModule, nullptr);
        return false;
    }

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipelineInfo.stage.module = shaderModule;
    pipelineInfo.stage.pName = "main";
    pipelineInfo.layout = *outLayout;

    VkResult result = vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, outPipeline);
    vkDestroyShaderModule(m_device, shaderModule, nullptr);

    if (result != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create compute pipeline: {}", spvPath);
        return false;
    }
    return true;
}

auto IblManager::createCubeImage(uint32_t size, uint32_t mipLevels, VkFormat format, VkImage* outImage,
                                 VmaAllocation* outAlloc, VkImageView* outCubeView, VkImageView* outArrayView) -> void {
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = size;
    imageInfo.extent.height = size;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = mipLevels;
    imageInfo.arrayLayers = 6;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    vmaCreateImage(m_allocator, &imageInfo, &vmaInfo, outImage, outAlloc, nullptr);

    VkImageViewCreateInfo cubeViewInfo{};
    cubeViewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    cubeViewInfo.image = *outImage;
    cubeViewInfo.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    cubeViewInfo.format = format;
    cubeViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cubeViewInfo.subresourceRange.baseMipLevel = 0;
    cubeViewInfo.subresourceRange.levelCount = mipLevels;
    cubeViewInfo.subresourceRange.baseArrayLayer = 0;
    cubeViewInfo.subresourceRange.layerCount = 6;
    vkCreateImageView(m_device, &cubeViewInfo, nullptr, outCubeView);

    VkImageViewCreateInfo arrayViewInfo{};
    arrayViewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    arrayViewInfo.image = *outImage;
    arrayViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    arrayViewInfo.format = format;
    arrayViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    arrayViewInfo.subresourceRange.baseMipLevel = 0;
    arrayViewInfo.subresourceRange.levelCount = mipLevels;
    arrayViewInfo.subresourceRange.baseArrayLayer = 0;
    arrayViewInfo.subresourceRange.layerCount = 6;
    vkCreateImageView(m_device, &arrayViewInfo, nullptr, outArrayView);
}

auto IblManager::createImage2D(uint32_t width, uint32_t height, VkFormat format, VkImage* outImage,
                               VmaAllocation* outAlloc, VkImageView* outView) -> void {
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = width;
    imageInfo.extent.height = height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    vmaCreateImage(m_allocator, &imageInfo, &vmaInfo, outImage, outAlloc, nullptr);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = *outImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    vkCreateImageView(m_device, &viewInfo, nullptr, outView);
}

auto IblManager::submitAndWait(VkCommandBuffer cmd, VkCommandPool pool, VkQueue queue,
                               const std::function<void()>& onProgress) -> VkCommandBuffer {
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        return cmd;
    }

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    if (vkCreateFence(m_device, &fenceInfo, nullptr, &fence) != VK_SUCCESS) {
        return cmd;
    }

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    if (vkQueueSubmit(queue, 1, &submitInfo, fence) != VK_SUCCESS) {
        vkDestroyFence(m_device, fence, nullptr);
        return cmd;
    }

    while (vkWaitForFences(m_device, 1, &fence, VK_TRUE, 1'000'000) == VK_TIMEOUT) {
        if (onProgress) {
            onProgress();
        }
    }
    if (onProgress) {
        onProgress();
    }
    vkDestroyFence(m_device, fence, nullptr);
    vkFreeCommandBuffers(m_device, pool, 1, &cmd);

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = pool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    VkCommandBuffer newCmd;
    vkAllocateCommandBuffers(m_device, &allocInfo, &newCmd);
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(newCmd, &beginInfo);
    return newCmd;
}

auto IblManager::precompute(VkCommandBuffer& cmd, uint32_t envTextureIndex, TextureManager& texManager,
                            VkCommandPool pool, VkQueue queue, const std::function<void()>& onProgress) -> void {
    constexpr uint32_t CUBE_SIZE = 512;
    constexpr uint32_t IRRADIANCE_SIZE = 64;
    constexpr uint32_t PREFILTER_SIZE = 512;
    constexpr uint32_t PREFILTER_MIP_LEVELS = 5;
    constexpr uint32_t BRDF_SIZE = 512;

    createCubeImage(CUBE_SIZE, 1, VK_FORMAT_R32G32B32A32_SFLOAT, &m_equirectCubemap, &m_equirectCubemapAlloc,
                    &m_equirectCubemapCubeView, &m_equirectCubemapArrayView);
    createCubeImage(IRRADIANCE_SIZE, 1, VK_FORMAT_R32G32B32A32_SFLOAT, &m_irradianceImage, &m_irradianceAlloc,
                    &m_irradianceCubeView, &m_irradianceArrayView);
    createCubeImage(PREFILTER_SIZE, PREFILTER_MIP_LEVELS, VK_FORMAT_R32G32B32A32_SFLOAT, &m_prefilteredImage,
                    &m_prefilteredAlloc, &m_prefilteredCubeView, &m_prefilteredArrayView);
    createImage2D(BRDF_SIZE, BRDF_SIZE, VK_FORMAT_R32G32_SFLOAT, &m_brdfLutImage, &m_brdfLutAlloc, &m_brdfLutView);

    transitionImage(cmd, m_equirectCubemap, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    transitionImage(cmd, m_irradianceImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    transitionImage(cmd, m_prefilteredImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, PREFILTER_MIP_LEVELS,
                    6);
    transitionImage(cmd, m_brdfLutImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, 1);

    const auto& envTex = texManager.getTexture(envTextureIndex);

    std::println("Onora: IBL precomputation starting...");

    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_equirectPipeline);

        for (uint32_t face = 0; face < 6; face++) {
            VkDescriptorSet descSet = allocDescSet();

            VkDescriptorImageInfo storageInfo{};
            storageInfo.imageView = m_equirectCubemapArrayView;
            storageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

            VkDescriptorImageInfo sampledInfo{};
            sampledInfo.imageView = envTex.view;
            sampledInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            VkDescriptorImageInfo samplerInfo{};
            samplerInfo.sampler = m_sampler;

            VkWriteDescriptorSet writeStorage{};
            writeStorage.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writeStorage.dstSet = descSet;
            writeStorage.dstBinding = 0;
            writeStorage.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writeStorage.descriptorCount = 1;
            writeStorage.pImageInfo = &storageInfo;

            VkWriteDescriptorSet writeSampled{};
            writeSampled.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writeSampled.dstSet = descSet;
            writeSampled.dstBinding = 1;
            writeSampled.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writeSampled.descriptorCount = 1;
            writeSampled.pImageInfo = &sampledInfo;

            VkWriteDescriptorSet writeSampler{};
            writeSampler.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writeSampler.dstSet = descSet;
            writeSampler.dstBinding = 2;
            writeSampler.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            writeSampler.descriptorCount = 1;
            writeSampler.pImageInfo = &samplerInfo;

            std::array<VkWriteDescriptorSet, 3> writes = {writeStorage, writeSampled, writeSampler};
            vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_equirectLayout, 0, 1, &descSet, 0, nullptr);

            struct {
                uint32_t face;
                uint32_t cubeSize;
            } push{};
            push.face = face;
            push.cubeSize = CUBE_SIZE;

            vkCmdPushConstants(cmd, m_equirectLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            vkCmdDispatch(cmd, (CUBE_SIZE + 15) / 16, (CUBE_SIZE + 15) / 16, 1);
        }

        transitionImage(cmd, m_equirectCubemap, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }

    std::println("Onora: equirect -> cubemap done");
    cmd = submitAndWait(cmd, pool, queue, onProgress);

    // irradiance convolution: binding 0 = storage (outIrradiance), binding 1 = sampled (inputCube), binding 2 = sampler
    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_irradiancePipeline);

        for (uint32_t face = 0; face < 6; face++) {
            VkDescriptorSet descSet = allocDescSet();

            VkDescriptorImageInfo storageInfo{};
            storageInfo.imageView = m_irradianceArrayView;
            storageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

            VkDescriptorImageInfo sampledInfo{};
            sampledInfo.imageView = m_equirectCubemapCubeView;
            sampledInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            VkDescriptorImageInfo samplerInfo{};
            samplerInfo.sampler = m_sampler;

            VkWriteDescriptorSet writeStorage{};
            writeStorage.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writeStorage.dstSet = descSet;
            writeStorage.dstBinding = 0;
            writeStorage.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writeStorage.descriptorCount = 1;
            writeStorage.pImageInfo = &storageInfo;

            VkWriteDescriptorSet writeSampled{};
            writeSampled.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writeSampled.dstSet = descSet;
            writeSampled.dstBinding = 1;
            writeSampled.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writeSampled.descriptorCount = 1;
            writeSampled.pImageInfo = &sampledInfo;

            VkWriteDescriptorSet writeSampler{};
            writeSampler.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writeSampler.dstSet = descSet;
            writeSampler.dstBinding = 2;
            writeSampler.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            writeSampler.descriptorCount = 1;
            writeSampler.pImageInfo = &samplerInfo;

            std::array<VkWriteDescriptorSet, 3> writes = {writeStorage, writeSampled, writeSampler};
            vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_irradianceLayout, 0, 1, &descSet, 0,
                                    nullptr);

            struct {
                uint32_t face;
                uint32_t cubeSize;
                uint32_t sampleCount;
            } push{};
            push.face = face;
            push.cubeSize = IRRADIANCE_SIZE;
            push.sampleCount = 256;

            vkCmdPushConstants(cmd, m_irradianceLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            vkCmdDispatch(cmd, (IRRADIANCE_SIZE + 15) / 16, (IRRADIANCE_SIZE + 15) / 16, 1);
        }

        transitionImage(cmd, m_irradianceImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }

    std::println("Onora: irradiance convolution done");
    cmd = submitAndWait(cmd, pool, queue, onProgress);

    {
        m_prefilteredMipViews.resize(PREFILTER_MIP_LEVELS);
        for (uint32_t mip = 0; mip < PREFILTER_MIP_LEVELS; mip++) {
            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = m_prefilteredImage;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            viewInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
            viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            viewInfo.subresourceRange.baseMipLevel = mip;
            viewInfo.subresourceRange.levelCount = 1;
            viewInfo.subresourceRange.baseArrayLayer = 0;
            viewInfo.subresourceRange.layerCount = 6;
            vkCreateImageView(m_device, &viewInfo, nullptr, &m_prefilteredMipViews[mip]);
        }

        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(m_physicalDevice, &props);
        bool isIntegrated = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        uint32_t prefilterSamples = isIntegrated ? 256 : 1024;

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_prefilterPipeline);

        for (uint32_t mip = 0; mip < PREFILTER_MIP_LEVELS; mip++) {
            uint32_t mipSize = PREFILTER_SIZE >> mip;
            float roughness = static_cast<float>(mip) / static_cast<float>(PREFILTER_MIP_LEVELS - 1);

            for (uint32_t face = 0; face < 6; face++) {
                VkDescriptorSet descSet = allocDescSet();

                VkDescriptorImageInfo storageInfo{};
                storageInfo.imageView = m_prefilteredMipViews[mip];
                storageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

                VkDescriptorImageInfo sampledInfo{};
                sampledInfo.imageView = m_equirectCubemapCubeView;
                sampledInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

                VkDescriptorImageInfo samplerInfo{};
                samplerInfo.sampler = m_sampler;

                VkWriteDescriptorSet writeStorage{};
                writeStorage.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writeStorage.dstSet = descSet;
                writeStorage.dstBinding = 0;
                writeStorage.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                writeStorage.descriptorCount = 1;
                writeStorage.pImageInfo = &storageInfo;

                VkWriteDescriptorSet writeSampled{};
                writeSampled.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writeSampled.dstSet = descSet;
                writeSampled.dstBinding = 1;
                writeSampled.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                writeSampled.descriptorCount = 1;
                writeSampled.pImageInfo = &sampledInfo;

                VkWriteDescriptorSet writeSampler{};
                writeSampler.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writeSampler.dstSet = descSet;
                writeSampler.dstBinding = 2;
                writeSampler.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
                writeSampler.descriptorCount = 1;
                writeSampler.pImageInfo = &samplerInfo;

                std::array<VkWriteDescriptorSet, 3> writes = {writeStorage, writeSampled, writeSampler};
                vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_prefilterLayout, 0, 1, &descSet, 0,
                                        nullptr);

                struct {
                    uint32_t face;
                    uint32_t cubeSize;
                    uint32_t srcCubeSize;
                    uint32_t sampleCount;
                    float roughness;
                } push{};
                push.face = face;
                push.cubeSize = mipSize;
                push.srcCubeSize = CUBE_SIZE;
                push.sampleCount = prefilterSamples;
                push.roughness = roughness;

                vkCmdPushConstants(cmd, m_prefilterLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
                vkCmdDispatch(cmd, (mipSize + 15) / 16, (mipSize + 15) / 16, 1);
            }
            if (mip + 1 < PREFILTER_MIP_LEVELS) {
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                                     0, nullptr, 0, nullptr, 0, nullptr);
                std::println("Onora: prefiltered mip {}/{} done", mip, PREFILTER_MIP_LEVELS);
                cmd = submitAndWait(cmd, pool, queue, onProgress);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_prefilterPipeline);
            }
        }

        transitionImage(cmd, m_prefilteredImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                        PREFILTER_MIP_LEVELS, 6);
    }

    std::println("Onora: prefiltered environment done");
    cmd = submitAndWait(cmd, pool, queue, onProgress);

    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_brdfPipeline);

        VkDescriptorSet descSet = allocDescSet();

        VkDescriptorImageInfo storageInfo{};
        storageInfo.imageView = m_brdfLutView;
        storageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

        VkWriteDescriptorSet writeStorage{};
        writeStorage.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writeStorage.dstSet = descSet;
        writeStorage.dstBinding = 0;
        writeStorage.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writeStorage.descriptorCount = 1;
        writeStorage.pImageInfo = &storageInfo;

        vkUpdateDescriptorSets(m_device, 1, &writeStorage, 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_brdfLayout, 0, 1, &descSet, 0, nullptr);

        vkCmdDispatch(cmd, (BRDF_SIZE + 15) / 16, (BRDF_SIZE + 15) / 16, 1);

        transitionImage(cmd, m_brdfLutImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, 1);
    }

    std::println("Onora: BRDF LUT done");
    cmd = submitAndWait(cmd, pool, queue, onProgress);
    std::println("Onora: IBL precomputation complete");
}
