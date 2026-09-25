#include "renderer.h"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "core/engine_cfg.h"
#include "scene/frustum.h"
#include "scene/scene_manager.h"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <fstream>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <print>
#include <set>
#include <utility>
#include <volk.h>

#define VK_CHECK(call)                                                                        \
    do {                                                                                      \
        VkResult result_ = (call);                                                            \
        if (result_ != VK_SUCCESS) {                                                          \
            std::println(stderr, "Vulkan error at {}: {}", #call, static_cast<int>(result_)); \
            return false;                                                                     \
        }                                                                                     \
    } while (0)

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

auto findQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface) -> std::pair<uint32_t, uint32_t> {
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

    uint32_t graphics = UINT32_MAX;
    uint32_t present = UINT32_MAX;
    for (uint32_t i = 0; i < count; i++) {
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && graphics == UINT32_MAX) {
            graphics = i;
        }
        VkBool32 supportsPresent = false;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &supportsPresent);
        if (supportsPresent && present == UINT32_MAX) {
            present = i;
        }
        if (graphics != UINT32_MAX && present != UINT32_MAX) {
            break;
        }
    }
    return {graphics, present};
}
auto findComputeQueueFamily(VkPhysicalDevice device) -> uint32_t {
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
    uint32_t computeOnly = UINT32_MAX;
    uint32_t anyCompute = UINT32_MAX;
    for (uint32_t i = 0; i < count; i++) {
        if (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && computeOnly == UINT32_MAX) {
                computeOnly = i;
            }
            if (anyCompute == UINT32_MAX) {
                anyCompute = i;
            }
        }
    }
    return computeOnly != UINT32_MAX ? computeOnly : anyCompute;
}

struct SwapchainSupport {
    VkSurfaceCapabilitiesKHR capabilities{};
    std::vector<VkSurfaceFormatKHR> formats;
    std::vector<VkPresentModeKHR> presentModes;
};

auto querySwapchainSupport(VkPhysicalDevice device, VkSurfaceKHR surface) -> SwapchainSupport {
    SwapchainSupport support{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface, &support.capabilities);

    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, nullptr);
    if (formatCount) {
        support.formats.resize(formatCount);
        vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, support.formats.data());
    }

    uint32_t modeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &modeCount, nullptr);
    if (modeCount) {
        support.presentModes.resize(modeCount);
        vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &modeCount, support.presentModes.data());
    }
    return support;
}

auto chooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats) -> VkSurfaceFormatKHR {
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_B8G8R8A8_SRGB && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return f;
        }
    }
    return formats[0];
}

auto choosePresentMode(const std::vector<VkPresentModeKHR>& modes) -> VkPresentModeKHR {
    for (const auto& m : modes) {
        if (m == VK_PRESENT_MODE_MAILBOX_KHR) {
            return m;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

auto chooseExtent(const VkSurfaceCapabilitiesKHR& caps, GLFWwindow* window) -> VkExtent2D {
    if (caps.currentExtent.width != 0xFFFFFFFF) {
        return caps.currentExtent;
    }
    int w = 0, h = 0;
    glfwGetFramebufferSize(window, &w, &h);
    return {
        .width = std::clamp(static_cast<uint32_t>(w), caps.minImageExtent.width, caps.maxImageExtent.width),
        .height = std::clamp(static_cast<uint32_t>(h), caps.minImageExtent.height, caps.maxImageExtent.height),
    };
}

auto chooseDepthFormat(VkPhysicalDevice device) -> VkFormat {
    std::array<VkFormat, 3> candidates = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT,
    };

    for (auto format : candidates) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(device, format, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            return format;
        }
    }
    return VK_FORMAT_D32_SFLOAT;
}

}  // namespace

auto Renderer::initialize(GLFWwindow* window) -> bool {
    if (volkInitialize() != VK_SUCCESS) {
        std::println(stderr, "Onora: volk initialization failed");
        return false;
    }
    if (!createInstance()) {
        return false;
    }
    if (!createSurface(window)) {
        return false;
    }
    if (!pickPhysicalDevice()) {
        return false;
    }
    if (!createLogicalDevice()) {
        return false;
    }

    if (!m_vmaAllocator.init(m_instance, m_physicalDevice, m_device)) {
        std::println(stderr, "Onora: VMA initialization failed");
        return false;
    }

    std::array<DescriptorAllocator::PoolSizeRatio, 3> poolRatios = {{
        {.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .ratio = 16.0f},
        {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .ratio = 4.0f},
        {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .ratio = 4.0f},
    }};
    m_descriptorAllocator.init(m_device, 1024, poolRatios);

    m_globalDescLayout = createGlobalDescriptorLayout(m_device);
    m_materialDescLayout = createMaterialDescriptorLayout(m_device);
    m_materialSsboDescLayout = createMaterialSsboDescriptorLayout(m_device);
    m_instanceDescLayout = createInstanceSsboDescriptorLayout(m_device);

    m_bufferManager.init(m_device, m_physicalDevice, m_vmaAllocator.get(), m_graphicsQueue);
    m_textureManager.init(m_device, m_physicalDevice, m_vmaAllocator.get());
    m_materialManager.init(m_device, m_bufferManager);
    m_iblManager.init(m_device, m_physicalDevice, m_vmaAllocator.get());

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        m_cameraUBOs[i] = m_bufferManager.createUniformBuffer(sizeof(CameraData));
        m_lightSSBOs[i] = m_bufferManager.createStorageBuffer(sizeof(LightData));
        vmaMapMemory(m_vmaAllocator.get(), m_cameraUBOs[i].allocation, &m_cameraMapped[i]);
        vmaMapMemory(m_vmaAllocator.get(), m_lightSSBOs[i].allocation, &m_lightMapped[i]);
    }
    m_cameraUBO = m_cameraUBOs[0];
    m_lightSSBO = m_lightSSBOs[0];
    m_cameraMappedLegacy = m_cameraMapped[0];
    m_lightMappedLegacy = m_lightMapped[0];

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        m_indirectBuffers[i] =
            m_bufferManager.createHostIndirectBuffer(MAX_INDIRECT_DRAWS * sizeof(VkDrawIndexedIndirectCommand));
        m_instanceBuffers[i] =
            m_bufferManager.createHostIndirectBuffer(MAX_INDIRECT_DRAWS * sizeof(IndirectInstanceData));
        m_indirectMapped[i] = nullptr;
        m_instanceMapped[i] = nullptr;
        if (m_indirectBuffers[i].buffer) {
            vmaMapMemory(m_vmaAllocator.get(), m_indirectBuffers[i].allocation, &m_indirectMapped[i]);
        }
        if (m_instanceBuffers[i].buffer) {
            vmaMapMemory(m_vmaAllocator.get(), m_instanceBuffers[i].allocation, &m_instanceMapped[i]);
        }
        m_shadowIndirectBuffers[i] =
            m_bufferManager.createHostIndirectBuffer(MAX_INDIRECT_DRAWS * sizeof(VkDrawIndexedIndirectCommand));
        m_shadowInstanceBuffers[i] =
            m_bufferManager.createHostIndirectBuffer(MAX_INDIRECT_DRAWS * sizeof(IndirectInstanceData));
        m_shadowIndirectMapped[i] = nullptr;
        m_shadowInstanceMapped[i] = nullptr;
        if (m_shadowIndirectBuffers[i].buffer) {
            vmaMapMemory(m_vmaAllocator.get(), m_shadowIndirectBuffers[i].allocation, &m_shadowIndirectMapped[i]);
        }
        if (m_shadowInstanceBuffers[i].buffer) {
            vmaMapMemory(m_vmaAllocator.get(), m_shadowInstanceBuffers[i].allocation, &m_shadowInstanceMapped[i]);
        }
    }

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        m_globalDescriptorSets[i] = m_descriptorAllocator.allocate(m_globalDescLayout);
    }
    m_globalDescriptorSet = m_globalDescriptorSets[0];

    createCommandPool();

    {
        VkCommandBuffer cmd = beginSingleTimeCommands();
        m_textureManager.createDefaultTextures(cmd);
        endSingleTimeCommands(cmd);
        m_textureManager.freePendingStaging();
    }

    updateGlobalDescriptorSet();

    if (!createSwapchain(window)) {
        return false;
    }
    m_msaaSamples = VK_SAMPLE_COUNT_1_BIT;
    std::println("Onora: MSAA {}x (FFX 1x — 2x MSAA before resolve unsupported on BDW GT2: R16 2x SAMPLED fails)",
                 static_cast<int>(m_msaaSamples));
    if (!createDepthResources()) {
        return false;
    }
    if (!createMsaaResources()) {
        return false;
    }
    if (!createHdrResources()) {
        return false;
    }
    if (!createPostProcessImages()) {
        return false;
    }

    createTileBuffers();
    createShadowResources();
    createShadowPipeline();
    updateGlobalDescriptorSet();

    if (!createPipelines()) {
        return false;
    }
    if (!createIndirectPipelines()) {
        std::println(stderr, "Onora: indirect pipelines missing, indirect path disabled");
    }
    if (!createLightCullPipeline()) {
        return false;
    }
    createSkyboxPipeline();
    if (!m_postProcess.init(m_device, m_physicalDevice, m_vmaAllocator.get())) {
        std::println(stderr, "Onora: FFX postprocess init failed");
    } else {
        std::println("Onora: FFX CAS/FSR1/LPM ready");
    }
    createCommandBuffers();
    createSyncObjects();
    recreateFrameResources();
    createQueryPool();
    createImguiPool();
    initImgui(window);
    if (const char* e = std::getenv("ONORA_INDIRECT"); e && (e[0] == '1' || e[0] == 'y' || e[0] == 'Y')) {
        m_enableIndirect = true;
        std::println("Onora: indirect rendering enabled via ONORA_INDIRECT");
    }
    m_lastFpsTime = std::chrono::steady_clock::now();
    m_profiler.sessionStartTime = std::chrono::steady_clock::now();

    std::println("Onora: renderer initialized (Vulkan 1.3, dynamic rendering, PBR + FFX)");
    return true;
}

auto Renderer::updateGlobalDescriptorSet() -> void {
    for (uint32_t f = 0; f < MAX_FRAMES_IN_FLIGHT; f++) {
        if (m_globalDescriptorSets[f] == VK_NULL_HANDLE) {
            continue;
        }
        VkDescriptorBufferInfo cameraInfo{
            .buffer = m_cameraUBOs[f].buffer ? m_cameraUBOs[f].buffer : m_cameraUBO.buffer,
            .offset = 0,
            .range = sizeof(CameraData),
        };
        VkDescriptorBufferInfo lightInfo{
            .buffer = m_lightSSBOs[f].buffer ? m_lightSSBOs[f].buffer : m_lightSSBO.buffer,
            .offset = 0,
            .range = sizeof(LightData),
        };

        VkDescriptorBufferInfo tileCountInfo{};
        VkDescriptorBufferInfo tileIndicesInfo{};

        std::array<VkWriteDescriptorSet, 4> writes{};

        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = m_globalDescriptorSets[f];
        writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].descriptorCount = 1;
        writes[0].pBufferInfo = &cameraInfo;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = m_globalDescriptorSets[f];
        writes[1].dstBinding = 4;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].descriptorCount = 1;
        writes[1].pBufferInfo = &lightInfo;

        uint32_t writeCount = 2;

        if (m_tileLightCount.buffer) {
            tileCountInfo.buffer = m_tileLightCount.buffer;
            tileCountInfo.offset = 0;
            tileCountInfo.range = m_tileLightCount.size;

            tileIndicesInfo.buffer = m_tileLightIndices.buffer;
            tileIndicesInfo.offset = 0;
            tileIndicesInfo.range = m_tileLightIndices.size;

            writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[2].dstSet = m_globalDescriptorSets[f];
            writes[2].dstBinding = 5;
            writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[2].descriptorCount = 1;
            writes[2].pBufferInfo = &tileCountInfo;

            writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[3].dstSet = m_globalDescriptorSets[f];
            writes[3].dstBinding = 6;
            writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[3].descriptorCount = 1;
            writes[3].pBufferInfo = &tileIndicesInfo;

            writeCount = 4;
        }

        vkUpdateDescriptorSets(m_device, writeCount, writes.data(), 0, nullptr);

        if (m_shadowView && m_shadowSampler) {
            VkDescriptorImageInfo shadowInfo{};
            shadowInfo.sampler = m_shadowSampler;
            shadowInfo.imageView = m_shadowView;
            shadowInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkWriteDescriptorSet w{};
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = m_globalDescriptorSets[f];
            w.dstBinding = 7;
            w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.descriptorCount = 1;
            w.pImageInfo = &shadowInfo;
            vkUpdateDescriptorSets(m_device, 1, &w, 0, nullptr);
        }
    }
    if (m_globalDescriptorSets[0]) {
        m_globalDescriptorSet = m_globalDescriptorSets[0];
    }
}

auto Renderer::updateMaterialSsboDescriptor() -> void {
    m_materialSsboDescriptorSet = m_descriptorAllocator.allocate(m_materialSsboDescLayout);

    VkDescriptorBufferInfo ssboInfo = m_materialManager.getMaterialSsbo();

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_materialSsboDescriptorSet;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.descriptorCount = 1;
    write.pBufferInfo = &ssboInfo;

    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
}

auto Renderer::updateInstanceDescriptors() -> void {
    for (uint32_t f = 0; f < MAX_FRAMES_IN_FLIGHT; f++) {
        if (m_instanceBuffers[f].buffer) {
            m_instanceDescriptorSets[f] = m_descriptorAllocator.allocate(m_instanceDescLayout);
            VkDescriptorBufferInfo info{};
            info.buffer = m_instanceBuffers[f].buffer;
            info.offset = 0;
            info.range = m_instanceBuffers[f].size;
            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = m_instanceDescriptorSets[f];
            write.dstBinding = 0;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.descriptorCount = 1;
            write.pBufferInfo = &info;
            vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
        }
        if (m_shadowInstanceBuffers[f].buffer) {
            m_shadowInstanceDescriptorSets[f] = m_descriptorAllocator.allocate(m_instanceDescLayout);
            VkDescriptorBufferInfo info{};
            info.buffer = m_shadowInstanceBuffers[f].buffer;
            info.offset = 0;
            info.range = m_shadowInstanceBuffers[f].size;
            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = m_shadowInstanceDescriptorSets[f];
            write.dstBinding = 0;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.descriptorCount = 1;
            write.pBufferInfo = &info;
            vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
        }
    }
}

auto Renderer::updateIBLDescriptors() -> void {
    VkDescriptorImageInfo irradianceInfo{};
    irradianceInfo.sampler = m_iblManager.getSampler();
    irradianceInfo.imageView = m_iblManager.getIrradianceView();
    irradianceInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkDescriptorImageInfo prefilteredInfo{};
    prefilteredInfo.sampler = m_iblManager.getSampler();
    prefilteredInfo.imageView = m_iblManager.getPrefilteredView();
    prefilteredInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkDescriptorImageInfo brdfInfo{};
    brdfInfo.sampler = m_iblManager.getSampler();
    brdfInfo.imageView = m_iblManager.getBrdfLutView();
    brdfInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    for (uint32_t f = 0; f < MAX_FRAMES_IN_FLIGHT; f++) {
        if (m_globalDescriptorSets[f] == VK_NULL_HANDLE) {
            continue;
        }
        std::array<VkWriteDescriptorSet, 3> writes{};

        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = m_globalDescriptorSets[f];
        writes[0].dstBinding = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].descriptorCount = 1;
        writes[0].pImageInfo = &irradianceInfo;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = m_globalDescriptorSets[f];
        writes[1].dstBinding = 2;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].descriptorCount = 1;
        writes[1].pImageInfo = &prefilteredInfo;

        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = m_globalDescriptorSets[f];
        writes[2].dstBinding = 3;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].descriptorCount = 1;
        writes[2].pImageInfo = &brdfInfo;

        vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }
}

auto Renderer::updateSkyboxDescriptor() -> void {
    auto equirectView = m_iblManager.getEquirectView();
    if (!equirectView || !m_skyboxDescLayout) {
        return;
    }

    m_skyboxDescSet = m_descriptorAllocator.allocate(m_skyboxDescLayout);

    VkDescriptorImageInfo envInfo{};
    envInfo.sampler = m_iblManager.getSampler();
    envInfo.imageView = equirectView;
    envInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_skyboxDescSet;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &envInfo;

    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
}

auto Renderer::createMaterialDescriptorSet(MaterialHandle material) -> VkDescriptorSet {
    VkDescriptorSet descSet = m_descriptorAllocator.allocate(m_materialDescLayout);

    const auto& texManager = m_textureManager;
    const auto& mat = m_materialManager.getMaterial(material);

    auto writeTex = [&](uint32_t binding, uint32_t texIdx) -> void {
        VkDescriptorImageInfo info{};
        info.sampler = texManager.getSampler();
        if (texIdx != INVALID_TEXTURE_INDEX && texIdx < texManager.getTextureCount()) {
            info.imageView = texManager.getTexture(texIdx).view;
        } else {
            if (binding == 1) {
                info.imageView = texManager.getTexture(texManager.getNeutralMRTexture()).view;
            } else if (binding == 2) {
                info.imageView = texManager.getTexture(texManager.getFlatNormalTexture()).view;
            } else {
                info.imageView = texManager.getTexture(texManager.getWhiteTexture()).view;
            }
        }
        info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descSet;
        write.dstBinding = binding;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = 1;
        write.pImageInfo = &info;
        vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    };

    writeTex(0, mat.albedoTexture);
    writeTex(1, mat.metallicRoughnessTexture);
    writeTex(2, mat.normalTexture);
    writeTex(3, mat.occlusionTexture);
    writeTex(4, mat.emissiveTexture);
    writeTex(5, mat.transmissionTexture);

    if (material >= m_materialDescriptorSets.size()) {
        m_materialDescriptorSets.resize(material + 1, VK_NULL_HANDLE);
    }
    m_materialDescriptorSets[material] = descSet;

    return descSet;
}

auto Renderer::createInstance() -> bool {
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Onora Engine";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.pEngineName = "Onora";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);

    std::vector<const char*> extensions(glfwExts, glfwExts + glfwExtCount);
    bool hasDebugUtils = false;
    {
        uint32_t extCount = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        vkEnumerateInstanceExtensionProperties(nullptr, &extCount, exts.data());
        for (auto& e : exts) {
            if (std::string_view(e.extensionName) == VK_EXT_DEBUG_UTILS_EXTENSION_NAME) {
                hasDebugUtils = true;
                break;
            }
        }
    }
    if (hasDebugUtils) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    bool hasValidation = false;
    {
        uint32_t layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> layers(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, layers.data());
        for (auto& l : layers) {
            if (std::string_view(l.layerName) == "VK_LAYER_KHRONOS_validation") {
                hasValidation = true;
                break;
            }
        }
    }

    VkDebugUtilsMessengerCreateInfoEXT dbgInfo{};
    dbgInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    dbgInfo.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbgInfo.messageType =
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbgInfo.pfnUserCallback = [](VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT,
                                 const VkDebugUtilsMessengerCallbackDataEXT* data, void*) -> VkBool32 {
        if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
            std::println(stderr, "[Vulkan {}] {}", data->pMessageIdName ? data->pMessageIdName : "validation",
                         data->pMessage);
        }
        return VK_FALSE;
    };

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();
    if (hasDebugUtils) {
        createInfo.pNext = &dbgInfo;
    }

    const char* validationLayers[] = {"VK_LAYER_KHRONOS_validation"};
    if (hasValidation) {
        createInfo.enabledLayerCount = 1;
        createInfo.ppEnabledLayerNames = validationLayers;
    } else {
        createInfo.enabledLayerCount = 0;
        std::println(stderr, "Onora: VK_LAYER_KHRONOS_validation not present, running without validation");
    }

    VK_CHECK(vkCreateInstance(&createInfo, nullptr, &m_instance));
    volkLoadInstance(m_instance);

    if (hasDebugUtils) {
        auto fp = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT"));
        if (fp) {
            VkDebugUtilsMessengerCreateInfoEXT ci = dbgInfo;
            ci.pNext = nullptr;
            fp(m_instance, &ci, nullptr, &m_debugMessenger);
        }
    }

    std::println("Onora: Vulkan instance created (1.3){}", hasValidation ? " +validation" : "");
    return true;
}

auto Renderer::createSurface(GLFWwindow* window) -> bool {
    VK_CHECK(glfwCreateWindowSurface(m_instance, window, nullptr, &m_surface));
    return true;
}

auto Renderer::pickPhysicalDevice() -> bool {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(m_instance, &deviceCount, nullptr);
    if (deviceCount == 0) {
        std::println(stderr, "Onora: no Vulkan GPUs found");
        return false;
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(m_instance, &deviceCount, devices.data());

    for (auto& dev : devices) {
        auto [gfx, prs] = findQueueFamilies(dev, m_surface);
        if (gfx == UINT32_MAX || prs == UINT32_MAX) {
            continue;
        }

        auto support = querySwapchainSupport(dev, m_surface);
        if (support.formats.empty() || support.presentModes.empty()) {
            continue;
        }

        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(dev, &props);

        m_physicalDevice = dev;
        m_graphicsQueueFamily = gfx;
        m_presentQueueFamily = prs;
        std::println("Onora: using GPU: {}", props.deviceName);
        return true;
    }

    std::println(stderr, "Onora: no suitable GPU found");
    return false;
}

auto Renderer::createLogicalDevice() -> bool {
    VkPhysicalDeviceHostQueryResetFeatures hostQueryResetFeatures{};
    hostQueryResetFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES;
    hostQueryResetFeatures.hostQueryReset = VK_TRUE;

    VkPhysicalDeviceShaderDrawParametersFeatures drawParamsFeatures{};
    drawParamsFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES;
    drawParamsFeatures.shaderDrawParameters = VK_TRUE;
    drawParamsFeatures.pNext = &hostQueryResetFeatures;

    VkPhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures{};
    dynamicRenderingFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynamicRenderingFeatures.dynamicRendering = VK_TRUE;
    dynamicRenderingFeatures.pNext = &drawParamsFeatures;

    m_computeQueueFamily = findComputeQueueFamily(m_physicalDevice);
    std::set<uint32_t> queueFamilies = {m_graphicsQueueFamily, m_presentQueueFamily};
    if (m_computeQueueFamily != UINT32_MAX) {
        queueFamilies.insert(m_computeQueueFamily);
    }

    float queuePriority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    for (uint32_t family : queueFamilies) {
        VkDeviceQueueCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        info.queueFamilyIndex = family;
        info.queueCount = 1;
        info.pQueuePriorities = &queuePriority;
        queueInfos.push_back(info);
    }

    const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

    VkPhysicalDeviceFeatures2 deviceFeatures2{};
    deviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    vkGetPhysicalDeviceFeatures2(m_physicalDevice, &deviceFeatures2);

    VkPhysicalDeviceFeatures features{};
    features.samplerAnisotropy = deviceFeatures2.features.samplerAnisotropy;
    // without this, VUID-vkCmdDrawIndexedIndirect-drawCount-02718 fires.
    features.multiDrawIndirect = deviceFeatures2.features.multiDrawIndirect;
    m_multiDrawIndirect = features.multiDrawIndirect == VK_TRUE;
    if (!m_multiDrawIndirect) {
        std::println(stderr, "Onora: WARNING: multiDrawIndirect not supported, indirect batching will fall back");
    }

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = &dynamicRenderingFeatures;
    createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueInfos.size());
    createInfo.pQueueCreateInfos = queueInfos.data();
    createInfo.pEnabledFeatures = &features;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(std::size(deviceExtensions));
    createInfo.ppEnabledExtensionNames = deviceExtensions;
    createInfo.enabledLayerCount = 0;

    VK_CHECK(vkCreateDevice(m_physicalDevice, &createInfo, nullptr, &m_device));
    volkLoadDevice(m_device);
    vkGetDeviceQueue(m_device, m_graphicsQueueFamily, 0, &m_graphicsQueue);
    vkGetDeviceQueue(m_device, m_presentQueueFamily, 0, &m_presentQueue);
    if (m_computeQueueFamily != UINT32_MAX) {
        vkGetDeviceQueue(m_device, m_computeQueueFamily, 0, &m_computeQueue);
        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.queueFamilyIndex = m_computeQueueFamily;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        vkCreateCommandPool(m_device, &cpi, nullptr, &m_computePool);
        VkCommandBufferAllocateInfo cai{};
        cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cai.commandPool = m_computePool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        vkAllocateCommandBuffers(m_device, &cai, &m_computeCmd);
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(m_device, &fi, nullptr, &m_computeFence);
        VkSemaphoreCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(m_device, &si, nullptr, &m_computeSemaphore);
        bool async = m_computeQueueFamily != m_graphicsQueueFamily;
        std::println("Onora: compute queue family {} {} (async={})", m_computeQueueFamily,
                     m_computeQueue ? "ready" : "null", async);
    }

    std::println("Onora: device created (dynamic rendering=yes)");
    return true;
}

auto Renderer::createSwapchain(GLFWwindow* window) -> bool {
    auto support = querySwapchainSupport(m_physicalDevice, m_surface);
    auto surfaceFormat = chooseSurfaceFormat(support.formats);
    auto presentMode = choosePresentMode(support.presentModes);
    auto extent = chooseExtent(support.capabilities, window);

    uint32_t imageCount = support.capabilities.minImageCount + 1;
    if (support.capabilities.maxImageCount > 0 && imageCount > support.capabilities.maxImageCount) {
        imageCount = support.capabilities.maxImageCount;
    }

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = m_surface;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = surfaceFormat.format;
    createInfo.imageColorSpace = surfaceFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    createInfo.preTransform = support.capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = presentMode;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = VK_NULL_HANDLE;

    uint32_t queueFamilyIndices[] = {m_graphicsQueueFamily, m_presentQueueFamily};
    if (m_graphicsQueueFamily != m_presentQueueFamily) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = 2;
        createInfo.pQueueFamilyIndices = queueFamilyIndices;
    } else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    VK_CHECK(vkCreateSwapchainKHR(m_device, &createInfo, nullptr, &m_swapchain));

    m_swapchainFormat = surfaceFormat.format;
    m_swapchainExtent = extent;

    vkGetSwapchainImagesKHR(m_device, m_swapchain, &imageCount, nullptr);
    m_swapchainImages.resize(imageCount);
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &imageCount, m_swapchainImages.data());

    m_swapchainImageViews.resize(m_swapchainImages.size());
    for (size_t i = 0; i < m_swapchainImages.size(); i++) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = m_swapchainImages[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = m_swapchainFormat;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;

        VK_CHECK(vkCreateImageView(m_device, &viewInfo, nullptr, &m_swapchainImageViews[i]));
    }
    return true;
}

auto Renderer::getMaxUsableSampleCount(VkSampleCountFlagBits requested) -> VkSampleCountFlagBits {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(m_physicalDevice, &props);
    VkSampleCountFlags counts = props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
    if ((counts & requested) != 0) {
        return requested;
    }
    VkSampleCountFlagBits fallback[] = {VK_SAMPLE_COUNT_8_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_2_BIT,
                                        VK_SAMPLE_COUNT_1_BIT};
    for (auto f : fallback) {
        if ((counts & f) && f < requested) {
            return f;
        }
    }
    for (auto f : fallback) {
        if (counts & f) {
            return f;
        }
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

auto Renderer::destroyPipelines() -> void {
    if (m_depthPrepassPipeline) {
        vkDestroyPipeline(m_device, m_depthPrepassPipeline, nullptr);
        m_depthPrepassPipeline = VK_NULL_HANDLE;
    }
    if (m_meshPipelineNoWrite) {
        vkDestroyPipeline(m_device, m_meshPipelineNoWrite, nullptr);
        m_meshPipelineNoWrite = VK_NULL_HANDLE;
    }
    if (m_meshPipeline) {
        vkDestroyPipeline(m_device, m_meshPipeline, nullptr);
        m_meshPipeline = VK_NULL_HANDLE;
    }
    if (m_meshPipelineAlpha) {
        vkDestroyPipeline(m_device, m_meshPipelineAlpha, nullptr);
        m_meshPipelineAlpha = VK_NULL_HANDLE;
    }
    if (m_meshPipelineIndirect) {
        vkDestroyPipeline(m_device, m_meshPipelineIndirect, nullptr);
        m_meshPipelineIndirect = VK_NULL_HANDLE;
    }
    if (m_meshPipelineNoWriteIndirect) {
        vkDestroyPipeline(m_device, m_meshPipelineNoWriteIndirect, nullptr);
        m_meshPipelineNoWriteIndirect = VK_NULL_HANDLE;
    }
    if (m_pipelineLayout) {
        vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
        m_pipelineLayout = VK_NULL_HANDLE;
    }
}

auto Renderer::applyPendingMsaaChange() -> void {
    if (!m_msaaPending) {
        return;
    }
    VkSampleCountFlagBits clamped = getMaxUsableSampleCount(m_pendingMsaaSamples);
    m_msaaPending = false;
    if (clamped == m_msaaSamples) {
        return;
    }
    vkDeviceWaitIdle(m_device);
    destroyPipelines();
    if (m_skyboxPipeline) {
        vkDestroyPipeline(m_device, m_skyboxPipeline, nullptr);
    }
    if (m_skyboxPipelineLayout) {
        vkDestroyPipelineLayout(m_device, m_skyboxPipelineLayout, nullptr);
    }
    if (m_skyboxDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_skyboxDescLayout, nullptr);
        m_skyboxDescLayout = VK_NULL_HANDLE;
        m_skyboxDescSet = VK_NULL_HANDLE;
    }
    m_skyboxPipeline = VK_NULL_HANDLE;
    m_skyboxPipelineLayout = VK_NULL_HANDLE;
    destroyMsaaResources();
    if (m_depthImageView) {
        vkDestroyImageView(m_device, m_depthImageView, nullptr);
        m_depthImageView = VK_NULL_HANDLE;
    }
    if (m_depthImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_depthImage, m_depthAllocation);
        m_depthImage = VK_NULL_HANDLE;
    }
    m_msaaSamples = clamped;
    m_pendingMsaaSamples = clamped;
    createDepthResources();
    createMsaaResources();
    destroyHdrResources();
    destroyPostProcessImages();
    createHdrResources();
    createPostProcessImages();
    createPipelines();
    createIndirectPipelines();
    createSkyboxPipeline();
    std::println("Onora: MSAA changed to {}x", static_cast<int>(m_msaaSamples));
}

auto Renderer::setMsaaSamples(VkSampleCountFlagBits samples) -> void {
    VkSampleCountFlagBits clamped = getMaxUsableSampleCount(samples);
    if (clamped == m_msaaSamples && !m_msaaPending) {
        return;
    }
    if (m_device == VK_NULL_HANDLE) {
        m_msaaSamples = clamped;
        m_pendingMsaaSamples = clamped;
        return;
    }
    m_pendingMsaaSamples = clamped;
    m_msaaPending = true;
    std::println("Onora: MSAA {}x queued (will apply next frame)", static_cast<int>(clamped));
}

auto Renderer::createMsaaResources() -> bool {
    if (m_msaaSamples == VK_SAMPLE_COUNT_1_BIT) {
        return true;
    }
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = m_swapchainExtent.width;
    imageInfo.extent.height = m_swapchainExtent.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = m_swapchainFormat;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    imageInfo.samples = m_msaaSamples;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_CHECK(
        vmaCreateImage(m_vmaAllocator.get(), &imageInfo, &vmaInfo, &m_msaaColorImage, &m_msaaColorAllocation, nullptr));
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = m_msaaColorImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = m_swapchainFormat;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    VK_CHECK(vkCreateImageView(m_device, &viewInfo, nullptr, &m_msaaColorView));
    return true;
}

auto Renderer::destroyMsaaResources() -> void {
    if (m_msaaColorView) {
        vkDestroyImageView(m_device, m_msaaColorView, nullptr);
        m_msaaColorView = VK_NULL_HANDLE;
    }
    if (m_msaaColorImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_msaaColorImage, m_msaaColorAllocation);
        m_msaaColorImage = VK_NULL_HANDLE;
        m_msaaColorAllocation = VK_NULL_HANDLE;
    }
}

auto Renderer::resetImageLayouts() -> void {
    m_hdrLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_hdrMsaaLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_postPingLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_postPongLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_fsrIntermediateLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

auto Renderer::createHdrResources() -> bool {
    if (m_msaaSamples != VK_SAMPLE_COUNT_1_BIT) {
        VkImageFormatProperties fp{};
        VkResult rr = vkGetPhysicalDeviceImageFormatProperties(m_physicalDevice, m_hdrFormat, VK_IMAGE_TYPE_2D,
                                                               VK_IMAGE_TILING_OPTIMAL,
                                                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &fp);
        if (rr != VK_SUCCESS || !(fp.sampleCounts & m_msaaSamples)) {
            VkImageFormatProperties fp2{};
            VkResult rr2 = vkGetPhysicalDeviceImageFormatProperties(m_physicalDevice, m_swapchainFormat,
                                                                    VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &fp2);
            if (rr2 == VK_SUCCESS && (fp2.sampleCounts & m_msaaSamples)) {
                std::println("Onora: HDR {} unsupported @{}x, using {} for MSAA", static_cast<int>(m_hdrFormat),
                             static_cast<int>(m_msaaSamples), static_cast<int>(m_swapchainFormat));
                m_hdrFormat = m_swapchainFormat;
            } else {
                std::println("Onora: MSAA {}x not supported, disabling", static_cast<int>(m_msaaSamples));
                m_msaaSamples = VK_SAMPLE_COUNT_1_BIT;
            }
        }
    }
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = m_swapchainExtent.width;
    imageInfo.extent.height = m_swapchainExtent.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = m_hdrFormat;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_CHECK(vmaCreateImage(m_vmaAllocator.get(), &imageInfo, &vmaInfo, &m_hdrImage, &m_hdrAlloc, nullptr));
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = m_hdrImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = m_hdrFormat;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    VK_CHECK(vkCreateImageView(m_device, &viewInfo, nullptr, &m_hdrView));
    if (m_msaaSamples != VK_SAMPLE_COUNT_1_BIT) {
        imageInfo.samples = m_msaaSamples;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        VK_CHECK(vmaCreateImage(m_vmaAllocator.get(), &imageInfo, &vmaInfo, &m_hdrMsaaImage, &m_hdrMsaaAlloc, nullptr));
        viewInfo.image = m_hdrMsaaImage;
        VK_CHECK(vkCreateImageView(m_device, &viewInfo, nullptr, &m_hdrMsaaView));
    }
    m_hdrLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_hdrMsaaLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

auto Renderer::destroyHdrResources() -> void {
    if (m_hdrView) {
        vkDestroyImageView(m_device, m_hdrView, nullptr);
        m_hdrView = VK_NULL_HANDLE;
    }
    if (m_hdrImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_hdrImage, m_hdrAlloc);
        m_hdrImage = VK_NULL_HANDLE;
        m_hdrAlloc = VK_NULL_HANDLE;
    }
    if (m_hdrMsaaView) {
        vkDestroyImageView(m_device, m_hdrMsaaView, nullptr);
        m_hdrMsaaView = VK_NULL_HANDLE;
    }
    if (m_hdrMsaaImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_hdrMsaaImage, m_hdrMsaaAlloc);
        m_hdrMsaaImage = VK_NULL_HANDLE;
        m_hdrMsaaAlloc = VK_NULL_HANDLE;
    }
}

auto Renderer::createPostProcessImages() -> bool {
    VkFormat ppFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent.width = m_swapchainExtent.width;
    info.extent.height = m_swapchainExtent.height;
    info.extent.depth = 1;
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.format = ppFormat;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo vma{};
    vma.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_CHECK(vmaCreateImage(m_vmaAllocator.get(), &info, &vma, &m_postPingImage, &m_postPingAlloc, nullptr));
    VK_CHECK(vmaCreateImage(m_vmaAllocator.get(), &info, &vma, &m_postPongImage, &m_postPongAlloc, nullptr));
    VK_CHECK(
        vmaCreateImage(m_vmaAllocator.get(), &info, &vma, &m_fsrIntermediateImage, &m_fsrIntermediateAlloc, nullptr));
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = ppFormat;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    vi.image = m_postPingImage;
    VK_CHECK(vkCreateImageView(m_device, &vi, nullptr, &m_postPingView));
    vi.image = m_postPongImage;
    VK_CHECK(vkCreateImageView(m_device, &vi, nullptr, &m_postPongView));
    vi.image = m_fsrIntermediateImage;
    VK_CHECK(vkCreateImageView(m_device, &vi, nullptr, &m_fsrIntermediateView));
    m_postPingLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_postPongLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_fsrIntermediateLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

auto Renderer::destroyPostProcessImages() -> void {
    if (m_postPingView) {
        vkDestroyImageView(m_device, m_postPingView, nullptr);
    }
    if (m_postPongView) {
        vkDestroyImageView(m_device, m_postPongView, nullptr);
    }
    if (m_fsrIntermediateView) {
        vkDestroyImageView(m_device, m_fsrIntermediateView, nullptr);
    }
    m_postPingView = m_postPongView = m_fsrIntermediateView = VK_NULL_HANDLE;
    if (m_postPingImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_postPingImage, m_postPingAlloc);
    }
    if (m_postPongImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_postPongImage, m_postPongAlloc);
    }
    if (m_fsrIntermediateImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_fsrIntermediateImage, m_fsrIntermediateAlloc);
    }
    m_postPingImage = m_postPongImage = m_fsrIntermediateImage = VK_NULL_HANDLE;
    m_postPingAlloc = m_postPongAlloc = m_fsrIntermediateAlloc = VK_NULL_HANDLE;
}

auto Renderer::createDepthResources() -> bool {
    m_depthFormat = chooseDepthFormat(m_physicalDevice);

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = m_swapchainExtent.width;
    imageInfo.extent.height = m_swapchainExtent.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = m_depthFormat;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    imageInfo.samples = m_msaaSamples;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo vmaInfo{};
    vmaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    VK_CHECK(vmaCreateImage(m_vmaAllocator.get(), &imageInfo, &vmaInfo, &m_depthImage, &m_depthAllocation, nullptr));

    VkImageAspectFlags depthAspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    if (m_depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT || m_depthFormat == VK_FORMAT_D24_UNORM_S8_UINT) {
        depthAspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
    }
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = m_depthImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = m_depthFormat;
    viewInfo.subresourceRange.aspectMask = depthAspect;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    VK_CHECK(vkCreateImageView(m_device, &viewInfo, nullptr, &m_depthImageView));
    m_depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

auto Renderer::createPipelines() -> bool {
    auto vertCode = loadSpv((onora::EngineCfg::shaderDir / "mesh_vert.spv").string().c_str());
    auto fragCode = loadSpv((onora::EngineCfg::shaderDir / "mesh_frag.spv").string().c_str());
    if (vertCode.empty() || fragCode.empty()) {
        return false;
    }

    auto createShaderModule = [&](const uint32_t* code, size_t size, VkShaderModule* out) -> bool {
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = size;
        info.pCode = code;
        return vkCreateShaderModule(m_device, &info, nullptr, out) == VK_SUCCESS;
    };

    VkShaderModule vertModule = VK_NULL_HANDLE;
    VkShaderModule fragModule = VK_NULL_HANDLE;

    if (!createShaderModule(vertCode.data(), vertCode.size() * sizeof(uint32_t), &vertModule)) {
        std::println(stderr, "Onora: failed to create vertex shader module");
        return false;
    }
    if (!createShaderModule(fragCode.data(), fragCode.size() * sizeof(uint32_t), &fragModule)) {
        std::println(stderr, "Onora: failed to create fragment shader module");
        vkDestroyShaderModule(m_device, vertModule, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertModule;
    vertStage.pName = "main";

    VkPipelineShaderStageCreateInfo fragStage{};
    fragStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStage.module = fragModule;
    fragStage.pName = "main";

    VkPipelineShaderStageCreateInfo stages[] = {vertStage, fragStage};

    auto bindingDesc = Vertex::getBindingDescription();
    auto attrDescs = Vertex::getAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    vertexInput.pVertexAttributeDescriptions = attrDescs.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = m_msaaSamples;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;

    std::array<VkDescriptorSetLayout, 4> layouts = {m_globalDescLayout, m_materialDescLayout, m_materialSsboDescLayout,
                                                    m_instanceDescLayout};

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(PushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = static_cast<uint32_t>(layouts.size());
    layoutInfo.pSetLayouts = layouts.data();
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;

    VK_CHECK(vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, &m_pipelineLayout));

    std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &m_hdrFormat;
    renderingInfo.depthAttachmentFormat = m_depthFormat;
    renderingInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;

    auto createPipeline = [&](VkPipeline* outPipeline, VkPipelineColorBlendAttachmentState colorBlendAttachment,
                              VkPipelineDepthStencilStateCreateInfo* pDepthStencil) -> bool {
        VkPipelineColorBlendStateCreateInfo colorBlending{};
        colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        colorBlending.logicOpEnable = VK_FALSE;
        colorBlending.attachmentCount = 1;
        colorBlending.pAttachments = &colorBlendAttachment;

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.pNext = &renderingInfo;
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        pipelineInfo.pDepthStencilState = pDepthStencil;
        pipelineInfo.pColorBlendState = &colorBlending;
        pipelineInfo.pDynamicState = &dynamicState;
        pipelineInfo.layout = m_pipelineLayout;

        VkResult result = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, outPipeline);
        if (result != VK_SUCCESS) {
            std::println(stderr, "Onora: failed to create pipeline: {}", static_cast<int>(result));
            return false;
        }
        return true;
    };

    // Opaque pipeline
    {
        VkPipelineColorBlendAttachmentState opaqueBlend{};
        opaqueBlend.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        opaqueBlend.blendEnable = VK_FALSE;

        if (!createPipeline(&m_meshPipeline, opaqueBlend, &depthStencil)) {
            return false;
        }
    }

    // Alpha blending pipeline
    {
        VkPipelineColorBlendAttachmentState alphaBlend{};
        alphaBlend.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        alphaBlend.blendEnable = VK_TRUE;
        alphaBlend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        alphaBlend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        alphaBlend.colorBlendOp = VK_BLEND_OP_ADD;
        alphaBlend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        alphaBlend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        alphaBlend.alphaBlendOp = VK_BLEND_OP_ADD;

        VkPipelineDepthStencilStateCreateInfo alphaDepthStencil{};
        alphaDepthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        alphaDepthStencil.depthTestEnable = VK_TRUE;
        alphaDepthStencil.depthWriteEnable = VK_FALSE;
        alphaDepthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
        alphaDepthStencil.depthBoundsTestEnable = VK_FALSE;
        alphaDepthStencil.stencilTestEnable = VK_FALSE;

        if (!createPipeline(&m_meshPipelineAlpha, alphaBlend, &alphaDepthStencil)) {
            return false;
        }
    }

    {
        VkPipelineDepthStencilStateCreateInfo noWriteDepth{};
        noWriteDepth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        noWriteDepth.depthTestEnable = VK_TRUE;
        noWriteDepth.depthWriteEnable = VK_FALSE;
        noWriteDepth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        noWriteDepth.depthBoundsTestEnable = VK_FALSE;
        noWriteDepth.stencilTestEnable = VK_FALSE;

        VkPipelineColorBlendAttachmentState opaqueBlend{};
        opaqueBlend.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        opaqueBlend.blendEnable = VK_FALSE;

        if (!createPipeline(&m_meshPipelineNoWrite, opaqueBlend, &noWriteDepth)) {
            return false;
        }
    }

    if (!createDepthPrepassPipeline()) {
        return false;
    }

    vkDestroyShaderModule(m_device, vertModule, nullptr);
    vkDestroyShaderModule(m_device, fragModule, nullptr);
    return true;
}

auto Renderer::createDepthPrepassPipeline() -> bool {
    auto vertCode = loadSpv((onora::EngineCfg::shaderDir / "mesh_vert.spv").string().c_str());
    if (vertCode.empty()) {
        return false;
    }

    VkShaderModule vertModule = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = vertCode.size() * sizeof(uint32_t);
    ci.pCode = vertCode.data();
    if (vkCreateShaderModule(m_device, &ci, nullptr, &vertModule) != VK_SUCCESS) {
        return false;
    }

    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertModule;
    vertStage.pName = "main";

    auto bindingDesc = Vertex::getBindingDescription();
    auto attrDescs = Vertex::getAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    vertexInput.pVertexAttributeDescriptions = attrDescs.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.lineWidth = 1.0f;
    rasterizer.depthBiasEnable = VK_FALSE;
    rasterizer.depthBiasConstantFactor = 0.0f;
    rasterizer.depthBiasSlopeFactor = 0.0f;
    rasterizer.depthBiasClamp = 0.0f;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = m_msaaSamples;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;

    std::array<VkDynamicState, 2> dyn = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dyn.data();

    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 0;
    renderingInfo.depthAttachmentFormat = m_depthFormat;

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pNext = &renderingInfo;
    pipelineInfo.stageCount = 1;
    pipelineInfo.pStages = &vertStage;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = m_pipelineLayout;

    VkResult result =
        vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_depthPrepassPipeline);
    vkDestroyShaderModule(m_device, vertModule, nullptr);
    if (result != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create depth prepass pipeline: {}", static_cast<int>(result));
        return false;
    }
    return true;
}

auto Renderer::createTileBuffers() -> void {
    uint32_t tilesX = (m_swapchainExtent.width + TILE_SIZE - 1) / TILE_SIZE;
    uint32_t tilesY = (m_swapchainExtent.height + TILE_SIZE - 1) / TILE_SIZE;
    uint32_t totalTiles = tilesX * tilesY;

    VkDeviceSize countBytes = static_cast<VkDeviceSize>(totalTiles) * sizeof(uint32_t);
    m_tileLightCount = m_bufferManager.createGpuStorageBuffer(static_cast<uint32_t>(countBytes));

    VkDeviceSize indicesBytes = static_cast<VkDeviceSize>(totalTiles) * MAX_LIGHTS_PER_TILE * sizeof(uint32_t);
    m_tileLightIndices = m_bufferManager.createGpuStorageBuffer(static_cast<uint32_t>(indicesBytes));
}

auto Renderer::createShadowResources() -> bool {
    VkFormat candidates[] = {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT};
    m_shadowFormat = VK_FORMAT_UNDEFINED;
    for (auto f : candidates) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(m_physicalDevice, f, &props);
        VkFormatFeatureFlags need =
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if ((props.optimalTilingFeatures & need) == need) {
            m_shadowFormat = f;
            break;
        }
    }
    if (m_shadowFormat == VK_FORMAT_UNDEFINED) {
        m_shadowFormat = VK_FORMAT_D32_SFLOAT;
    }

    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.extent = {.width = SHADOW_MAP_SIZE, .height = SHADOW_MAP_SIZE, .depth = 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.format = m_shadowFormat;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo vma{};
    vma.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(m_vmaAllocator.get(), &ci, &vma, &m_shadowImage, &m_shadowAlloc, nullptr) != VK_SUCCESS) {
        return false;
    }
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = m_shadowImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = m_shadowFormat;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(m_device, &vi, nullptr, &m_shadowView) != VK_SUCCESS) {
        return false;
    }
    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = VK_FILTER_LINEAR;
    si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    si.compareEnable = VK_TRUE;
    si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    si.minLod = 0;
    si.maxLod = 0;
    if (vkCreateSampler(m_device, &si, nullptr, &m_shadowSampler) != VK_SUCCESS) {
        return false;
    }
    m_shadowLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::println("Onora: shadow map {}x{} fmt {}", SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, static_cast<int>(m_shadowFormat));
    return true;
}

auto Renderer::destroyShadowResources() -> void {
    if (m_shadowSampler) {
        vkDestroySampler(m_device, m_shadowSampler, nullptr);
    }
    if (m_shadowView) {
        vkDestroyImageView(m_device, m_shadowView, nullptr);
    }
    if (m_shadowImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_shadowImage, m_shadowAlloc);
    }
    m_shadowSampler = VK_NULL_HANDLE;
    m_shadowView = VK_NULL_HANDLE;
    m_shadowImage = VK_NULL_HANDLE;
    m_shadowAlloc = VK_NULL_HANDLE;
}

auto Renderer::createShadowPipeline() -> bool {
    auto code = loadSpv((onora::EngineCfg::shaderDir / "shadow_vert.spv").string().c_str());
    if (code.empty()) {
        std::println(stderr, "Onora: shadow shader missing, shadows disabled");
        return false;
    }
    VkShaderModule mod = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = code.size() * sizeof(uint32_t);
    ci.pCode = code.data();
    if (vkCreateShaderModule(m_device, &ci, nullptr, &mod) != VK_SUCCESS) {
        return false;
    }
    VkPipelineShaderStageCreateInfo stage{};
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    stage.module = mod;
    stage.pName = "main";
    auto binding = Vertex::getBindingDescription();
    auto attrs = Vertex::getPositionOnlyAttribute();
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrs.size());
    vi.pVertexAttributeDescriptions = attrs.data();
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_BACK_BIT;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    rs.depthBiasEnable = VK_TRUE;
    rs.depthBiasConstantFactor = 2.0f;
    rs.depthBiasSlopeFactor = 2.5f;
    rs.depthBiasClamp = 0.0f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    std::array<VkDynamicState, 2> dyn = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };
    VkPipelineDynamicStateCreateInfo dyns{};
    dyns.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyns.dynamicStateCount = 2;
    dyns.pDynamicStates = dyn.data();
    VkPushConstantRange pc{};
    pc.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = sizeof(PushConstants);
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    std::array<VkDescriptorSetLayout, 4> layouts = {m_globalDescLayout, m_materialDescLayout, m_materialSsboDescLayout,
                                                    m_instanceDescLayout};
    pli.setLayoutCount = static_cast<uint32_t>(layouts.size());
    pli.pSetLayouts = layouts.data();
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(m_device, &pli, nullptr, &m_shadowPipelineLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(m_device, mod, nullptr);
        return false;
    }
    VkPipelineRenderingCreateInfo ri{};
    ri.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ri.depthAttachmentFormat = m_shadowFormat;
    ri.colorAttachmentCount = 0;
    VkGraphicsPipelineCreateInfo gpi{};
    gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpi.pNext = &ri;
    gpi.stageCount = 1;
    gpi.pStages = &stage;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pDepthStencilState = &ds;
    gpi.pDynamicState = &dyns;
    gpi.layout = m_shadowPipelineLayout;
    VkResult r = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &gpi, nullptr, &m_shadowPipeline);
    vkDestroyShaderModule(m_device, mod, nullptr);
    if (r != VK_SUCCESS) {
        std::println(stderr, "Onora: shadow pipeline failed {}", static_cast<int>(r));
        return false;
    }
    return true;
}

auto Renderer::createIndirectPipelines() -> bool {
    auto vertCode = loadSpv((onora::EngineCfg::shaderDir / "mesh_vert_indirect.spv").string().c_str());
    auto fragCode = loadSpv((onora::EngineCfg::shaderDir / "mesh_frag.spv").string().c_str());
    if (vertCode.empty() || fragCode.empty()) {
        return false;
    }
    auto makeModule = [&](const std::vector<uint32_t>& code, VkShaderModule* out) -> bool {
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = code.size() * sizeof(uint32_t);
        info.pCode = code.data();
        return vkCreateShaderModule(m_device, &info, nullptr, out) == VK_SUCCESS;
    };
    VkShaderModule vertModule = VK_NULL_HANDLE;
    VkShaderModule fragModule = VK_NULL_HANDLE;
    if (!makeModule(vertCode, &vertModule) || !makeModule(fragCode, &fragModule)) {
        if (vertModule) {
            vkDestroyShaderModule(m_device, vertModule, nullptr);
        }
        return false;
    }
    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertModule;
    vertStage.pName = "main";
    VkPipelineShaderStageCreateInfo fragStage{};
    fragStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStage.module = fragModule;
    fragStage.pName = "main";
    VkPipelineShaderStageCreateInfo stages[] = {vertStage, fragStage};

    auto bindingDesc = Vertex::getBindingDescription();
    auto attrDescs = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    vertexInput.pVertexAttributeDescriptions = attrDescs.data();
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;
    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = m_msaaSamples;
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineDepthStencilStateCreateInfo noWriteDepth = depthStencil;
    noWriteDepth.depthWriteEnable = VK_FALSE;
    noWriteDepth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();
    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &m_hdrFormat;
    renderingInfo.depthAttachmentFormat = m_depthFormat;
    auto createOne = [&](VkPipeline* out, bool noWrite) -> bool {
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        blend.blendEnable = VK_FALSE;
        VkPipelineColorBlendStateCreateInfo blending{};
        blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blending.attachmentCount = 1;
        blending.pAttachments = &blend;
        VkGraphicsPipelineCreateInfo pi{};
        pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pi.pNext = &renderingInfo;
        pi.stageCount = 2;
        pi.pStages = stages;
        pi.pVertexInputState = &vertexInput;
        pi.pInputAssemblyState = &inputAssembly;
        pi.pViewportState = &viewportState;
        pi.pRasterizationState = &rasterizer;
        pi.pMultisampleState = &multisampling;
        pi.pDepthStencilState = noWrite ? &noWriteDepth : &depthStencil;
        pi.pColorBlendState = &blending;
        pi.pDynamicState = &dynamicState;
        pi.layout = m_pipelineLayout;
        return vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pi, nullptr, out) == VK_SUCCESS;
    };
    bool ok = createOne(&m_meshPipelineIndirect, false) && createOne(&m_meshPipelineNoWriteIndirect, true);

    if (ok) {
        auto code = loadSpv((onora::EngineCfg::shaderDir / "shadow_vert_indirect.spv").string().c_str());
        VkShaderModule mod = VK_NULL_HANDLE;
        VkShaderModuleCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        if (!code.empty()) {
            ci.codeSize = code.size() * sizeof(uint32_t);
            ci.pCode = code.data();
        }
        if (code.empty() || vkCreateShaderModule(m_device, &ci, nullptr, &mod) != VK_SUCCESS) {
            ok = false;
        } else {
            VkPipelineShaderStageCreateInfo stage{};
            stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
            stage.module = mod;
            stage.pName = "main";
            auto sBinding = Vertex::getBindingDescription();
            auto sAttrs = Vertex::getPositionOnlyAttribute();
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vi.vertexBindingDescriptionCount = 1;
            vi.pVertexBindingDescriptions = &sBinding;
            vi.vertexAttributeDescriptionCount = static_cast<uint32_t>(sAttrs.size());
            vi.pVertexAttributeDescriptions = sAttrs.data();
            VkPipelineInputAssemblyStateCreateInfo ia{};
            ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp{};
            vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
            vp.viewportCount = 1;
            vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs{};
            rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_BACK_BIT;
            rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            rs.lineWidth = 1.0f;
            rs.depthBiasEnable = VK_TRUE;
            rs.depthBiasConstantFactor = 2.0f;
            rs.depthBiasSlopeFactor = 2.5f;
            VkPipelineMultisampleStateCreateInfo ms{};
            ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineDepthStencilStateCreateInfo ds{};
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.depthTestEnable = VK_TRUE;
            ds.depthWriteEnable = VK_TRUE;
            ds.depthCompareOp = VK_COMPARE_OP_LESS;
            VkPipelineRenderingCreateInfo ri{};
            ri.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
            ri.depthAttachmentFormat = m_shadowFormat;
            ri.colorAttachmentCount = 0;
            VkGraphicsPipelineCreateInfo gpi{};
            gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpi.pNext = &ri;
            gpi.stageCount = 1;
            gpi.pStages = &stage;
            gpi.pVertexInputState = &vi;
            gpi.pInputAssemblyState = &ia;
            gpi.pViewportState = &vp;
            gpi.pRasterizationState = &rs;
            gpi.pMultisampleState = &ms;
            gpi.pDepthStencilState = &ds;
            gpi.pDynamicState = &dynamicState;
            gpi.layout = m_shadowPipelineLayout;
            if (vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &gpi, nullptr, &m_shadowPipelineIndirect) !=
                VK_SUCCESS) {
                ok = false;
            }
            vkDestroyShaderModule(m_device, mod, nullptr);
        }
    }
    vkDestroyShaderModule(m_device, vertModule, nullptr);
    vkDestroyShaderModule(m_device, fragModule, nullptr);
    if (!ok) {
        std::println(stderr, "Onora: failed to create indirect pipelines");
    }
    return ok;
}

auto Renderer::recordIndirectMain(VkCommandBuffer cmd, const std::vector<RenderObject>& list, VkExtent2D extent,
                                  bool doPrepass) -> bool {
    if (!m_meshPipelineIndirect || !m_meshPipelineNoWriteIndirect) {
        return false;
    }
    if (!m_indirectMapped[m_currentFrame] || !m_instanceMapped[m_currentFrame]) {
        return false;
    }
    if (!m_indirectBuffers[m_currentFrame].buffer || !m_instanceBuffers[m_currentFrame].buffer) {
        return false;
    }
    size_t opaqueEnd = list.size();
    for (size_t i = 0; i < list.size(); i++) {
        if (m_materialManager.getAlphaMode(list[i].material) == AlphaMode::BLEND) {
            opaqueEnd = i;
            break;
        }
    }
    if (opaqueEnd == 0 || opaqueEnd > MAX_INDIRECT_DRAWS) {
        if (opaqueEnd == 0) {
            return true;
        }
        return false;
    }
    auto* cmds = static_cast<VkDrawIndexedIndirectCommand*>(m_indirectMapped[m_currentFrame]);
    auto* inst = static_cast<IndirectInstanceData*>(m_instanceMapped[m_currentFrame]);
    for (size_t i = 0; i < opaqueEnd; i++) {
        cmds[i].indexCount = list[i].mesh->indexCount;
        cmds[i].instanceCount = 1;
        cmds[i].firstIndex = list[i].mesh->firstIndex;
        cmds[i].vertexOffset = list[i].mesh->vertexOffset;
        cmds[i].firstInstance = static_cast<uint32_t>(i);
        inst[i].model = list[i].transform;
        inst[i].materialIndex = list[i].material;
    }
    MaterialHandle curMat = UINT32_MAX;
    VkPipeline curPipe = VK_NULL_HANDLE;
    VkBuffer curVB = VK_NULL_HANDLE;
    VkBuffer curIB = VK_NULL_HANDLE;
    size_t runStart = 0;
    size_t runCount = 0;
    auto flushRun = [&]() -> void {
        if (runCount == 0) {
            return;
        }
        if (m_multiDrawIndirect) {
            vkCmdDrawIndexedIndirect(cmd, m_indirectBuffers[m_currentFrame].buffer,
                                     runStart * sizeof(VkDrawIndexedIndirectCommand), static_cast<uint32_t>(runCount),
                                     sizeof(VkDrawIndexedIndirectCommand));
        } else {
            for (size_t k = 0; k < runCount; ++k) {
                vkCmdDrawIndexedIndirect(cmd, m_indirectBuffers[m_currentFrame].buffer,
                                         (runStart + k) * sizeof(VkDrawIndexedIndirectCommand), 1,
                                         sizeof(VkDrawIndexedIndirectCommand));
            }
        }
        runCount = 0;
    };
    for (size_t i = 0; i < opaqueEnd; i++) {
        const auto& obj = list[i];
        VkPipeline wanted = doPrepass ? m_meshPipelineNoWriteIndirect : m_meshPipelineIndirect;
        VkBuffer vb = obj.mesh->vertexBuffer.buffer;
        VkBuffer ib = obj.mesh->indexBuffer.buffer;
        if (wanted != curPipe || obj.material != curMat || vb != curVB || ib != curIB) {
            flushRun();
            runStart = i;
            if (wanted != curPipe) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, wanted);
                curPipe = wanted;
                curMat = UINT32_MAX;
            }
            if (obj.material != curMat) {
                if (obj.material >= m_materialDescriptorSets.size()) {
                    continue;
                }
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 1, 1,
                                        &m_materialDescriptorSets[obj.material], 0, nullptr);
                PushConstants push{};
                push.materialIndex = obj.material;
                push.screenWidth = static_cast<float>(extent.width);
                push.screenHeight = static_cast<float>(extent.height);
                vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                   sizeof(PushConstants), &push);
                curMat = obj.material;
            }
            if (vb != curVB) {
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
                curVB = vb;
            }
            if (ib != curIB) {
                vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
                curIB = ib;
            }
        }
        runCount++;
    }
    flushRun();
    return true;
}

auto Renderer::recordIndirectShadow(VkCommandBuffer cmd, const std::vector<RenderObject>& objects) -> bool {
    if (!m_shadowPipelineIndirect) {
        return false;
    }
    if (!m_shadowIndirectMapped[m_currentFrame] || !m_shadowInstanceMapped[m_currentFrame]) {
        return false;
    }
    if (!m_shadowIndirectBuffers[m_currentFrame].buffer || !m_shadowInstanceBuffers[m_currentFrame].buffer) {
        return false;
    }
    auto* cmds = static_cast<VkDrawIndexedIndirectCommand*>(m_shadowIndirectMapped[m_currentFrame]);
    auto* inst = static_cast<IndirectInstanceData*>(m_shadowInstanceMapped[m_currentFrame]);
    size_t n = 0;
    for (auto& o : objects) {
        if (m_materialManager.getAlphaMode(o.material) == AlphaMode::BLEND) {
            continue;
        }
        if (n >= MAX_INDIRECT_DRAWS) {
            return false;
        }
        cmds[n].indexCount = o.mesh->indexCount;
        cmds[n].instanceCount = 1;
        cmds[n].firstIndex = o.mesh->firstIndex;
        cmds[n].vertexOffset = o.mesh->vertexOffset;
        cmds[n].firstInstance = static_cast<uint32_t>(n);
        inst[n].model = o.transform;
        inst[n].materialIndex = o.material;
        n++;
    }
    if (n == 0) {
        return true;
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipelineIndirect);
    VkDescriptorSet instSet = m_shadowInstanceDescriptorSets[m_currentFrame];
    if (instSet) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipelineLayout, 3, 1, &instSet, 0,
                                nullptr);
    }
    VkBuffer curVB = VK_NULL_HANDLE;
    VkBuffer curIB = VK_NULL_HANDLE;
    size_t runStart = 0;
    size_t runCount = 0;
    size_t cmdIdx = 0;
    auto flushRun = [&]() -> void {
        if (runCount == 0) {
            return;
        }
        if (m_multiDrawIndirect) {
            vkCmdDrawIndexedIndirect(cmd, m_shadowIndirectBuffers[m_currentFrame].buffer,
                                     runStart * sizeof(VkDrawIndexedIndirectCommand), static_cast<uint32_t>(runCount),
                                     sizeof(VkDrawIndexedIndirectCommand));
        } else {
            for (size_t k = 0; k < runCount; ++k) {
                vkCmdDrawIndexedIndirect(cmd, m_shadowIndirectBuffers[m_currentFrame].buffer,
                                         (runStart + k) * sizeof(VkDrawIndexedIndirectCommand), 1,
                                         sizeof(VkDrawIndexedIndirectCommand));
            }
        }
        runCount = 0;
    };
    for (auto& o : objects) {
        if (m_materialManager.getAlphaMode(o.material) == AlphaMode::BLEND) {
            continue;
        }
        VkBuffer vb = o.mesh->vertexBuffer.buffer;
        VkBuffer ib = o.mesh->indexBuffer.buffer;
        if (vb != curVB || ib != curIB) {
            flushRun();
            runStart = cmdIdx;
            if (vb != curVB) {
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
                curVB = vb;
            }
            if (ib != curIB) {
                vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
                curIB = ib;
            }
        }
        runCount++;
        cmdIdx++;
    }
    flushRun();
    (void)n;
    return true;
}

auto Renderer::renderShadowMap(VkCommandBuffer cmd, const std::vector<RenderObject>& objects) -> void {
    if (!m_shadowPipeline || !m_shadowImage) {
        return;
    }
    VkImageMemoryBarrier b0{};
    b0.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b0.oldLayout = m_shadowLayout;
    b0.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    b0.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b0.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b0.image = m_shadowImage;
    b0.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                           .baseMipLevel = 0,
                           .levelCount = 1,
                           .baseArrayLayer = 0,
                           .layerCount = 1};
    if (m_shadowLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        b0.srcAccessMask = 0;
        b0.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0, 0,
                             nullptr, 0, nullptr, 1, &b0);
    } else {
        b0.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b0.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &b0);
    }
    m_shadowLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkClearValue cv{};
    cv.depthStencil = {.depth = 1.0f, .stencil = 0};
    VkRenderingAttachmentInfo depthAtt{};
    depthAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depthAtt.imageView = m_shadowView;
    depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAtt.clearValue = cv;
    VkRenderingInfo ri{};
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea = {.offset = {.x = 0, .y = 0}, .extent = {.width = SHADOW_MAP_SIZE, .height = SHADOW_MAP_SIZE}};
    ri.layerCount = 1;
    ri.pDepthAttachment = &depthAtt;
    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{};
    vp.width = static_cast<float>(SHADOW_MAP_SIZE);
    vp.height = static_cast<float>(SHADOW_MAP_SIZE);
    vp.minDepth = 0;
    vp.maxDepth = 1;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{.offset = {.x = 0, .y = 0}, .extent = {.width = SHADOW_MAP_SIZE, .height = SHADOW_MAP_SIZE}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    {
        VkDescriptorSet curSet =
            m_globalDescriptorSets[m_currentFrame] ? m_globalDescriptorSets[m_currentFrame] : m_globalDescriptorSet;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipelineLayout, 0, 1, &curSet, 0,
                                nullptr);
    }
    if (m_enableIndirect && recordIndirectShadow(cmd, objects)) {
    } else {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipeline);
        VkBuffer curVBShadow = VK_NULL_HANDLE;
        VkBuffer curIBShadow = VK_NULL_HANDLE;
        for (auto& o : objects) {
            if (m_materialManager.getAlphaMode(o.material) == AlphaMode::BLEND) {
                continue;
            }
            PushConstants pc{};
            pc.model = o.transform;
            pc.materialIndex = o.material;
            pc.screenWidth = static_cast<float>(SHADOW_MAP_SIZE);
            pc.screenHeight = static_cast<float>(SHADOW_MAP_SIZE);
            vkCmdPushConstants(cmd, m_shadowPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(PushConstants), &pc);
            VkBuffer vb = o.mesh->vertexBuffer.buffer;
            VkBuffer ib = o.mesh->indexBuffer.buffer;
            if (vb != curVBShadow) {
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
                curVBShadow = vb;
            }
            if (ib != curIBShadow) {
                vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
                curIBShadow = ib;
            }
            vkCmdDrawIndexed(cmd, o.mesh->indexCount, 1, o.mesh->firstIndex, o.mesh->vertexOffset, 0);
        }
    }
    vkCmdEndRendering(cmd);
    VkImageMemoryBarrier b1{};
    b1.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b1.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    b1.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1.image = m_shadowImage;
    b1.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                           .baseMipLevel = 0,
                           .levelCount = 1,
                           .baseArrayLayer = 0,
                           .layerCount = 1};
    b1.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    b1.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &b1);
    m_shadowLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

auto Renderer::createLightCullPipeline() -> bool {
    auto cullCode = loadSpv((onora::EngineCfg::shaderDir / "light_cull.spv").string().c_str());
    if (cullCode.empty()) {
        return false;
    }

    VkShaderModule cullModule = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = cullCode.size() * sizeof(uint32_t);
    info.pCode = cullCode.data();
    if (vkCreateShaderModule(m_device, &info, nullptr, &cullModule) != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create light cull shader module");
        return false;
    }

    VkPipelineShaderStageCreateInfo cullStage{};
    cullStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cullStage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cullStage.module = cullModule;
    cullStage.pName = "main";

    std::array<VkDescriptorSetLayout, 1> layouts = {m_globalDescLayout};

    struct CullPushConstants {
        float invViewProj[16];
        uint32_t screenDims[2];
        uint32_t tileCount[2];
    };

    VkPushConstantRange cullPushRange{};
    cullPushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    cullPushRange.offset = 0;
    cullPushRange.size = sizeof(CullPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = static_cast<uint32_t>(layouts.size());
    layoutInfo.pSetLayouts = layouts.data();
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &cullPushRange;

    VK_CHECK(vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, &m_lightCullPipelineLayout));

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage = cullStage;
    pipelineInfo.layout = m_lightCullPipelineLayout;

    VkResult result =
        vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_lightCullPipeline);
    if (result != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create light cull pipeline: {}", static_cast<int>(result));
        return false;
    }

    vkDestroyShaderModule(m_device, cullModule, nullptr);
    return true;
}

auto Renderer::dispatchLightCulling(VkCommandBuffer cmd) -> void {
    if (!m_lightCullPipeline || !m_tileLightCount.buffer) {
        return;
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_lightCullPipeline);

    VkDescriptorSet curSet =
        m_globalDescriptorSets[m_currentFrame] ? m_globalDescriptorSets[m_currentFrame] : m_globalDescriptorSet;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_lightCullPipelineLayout, 0, 1, &curSet, 0, nullptr);

    uint32_t tilesX = (m_swapchainExtent.width + TILE_SIZE - 1) / TILE_SIZE;
    uint32_t tilesY = (m_swapchainExtent.height + TILE_SIZE - 1) / TILE_SIZE;

    struct CullPush {
        float invViewProj[16];
        uint32_t screenDims[2];
        uint32_t tileCount[2];
    };

    CullPush cullPush{};
    CameraData cam{};
    void* mapped = m_cameraMapped[m_currentFrame] ? m_cameraMapped[m_currentFrame] : m_cameraMapped[0];
    memcpy(&cam, mapped, sizeof(CameraData));

    glm::mat4 invViewProj = glm::inverse(cam.projection) * glm::inverse(cam.view);
    memcpy(cullPush.invViewProj, &invViewProj, sizeof(float) * 16);
    cullPush.screenDims[0] = m_swapchainExtent.width;
    cullPush.screenDims[1] = m_swapchainExtent.height;
    cullPush.tileCount[0] = tilesX;
    cullPush.tileCount[1] = tilesY;

    vkCmdPushConstants(cmd, m_lightCullPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CullPush), &cullPush);

    vkCmdDispatch(cmd, tilesX, tilesY, 1);
}

auto Renderer::createQueryPool() -> void {
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = FrameProfiler::GPU_QUERY_COUNT;
    vkCreateQueryPool(m_device, &info, nullptr, &m_queryPool);
    vkResetQueryPool(m_device, m_queryPool, 0, FrameProfiler::GPU_QUERY_COUNT);
}

auto Renderer::createImguiPool() -> bool {
    VkDescriptorPoolSize sizes[] = {{.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_SAMPLER, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, .descriptorCount = 100},
                                    {.type = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, .descriptorCount = 100}};
    VkDescriptorPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    info.maxSets = 1000;
    info.poolSizeCount = 11;
    info.pPoolSizes = sizes;
    return vkCreateDescriptorPool(m_device, &info, nullptr, &m_imguiPool) == VK_SUCCESS;
}

auto Renderer::initImgui(GLFWwindow* window) -> bool {
    if (!m_imguiPool) {
        return false;
    }
    ImGui_ImplVulkan_LoadFunctions(
        [](const char* name, void* user_data) -> PFN_vkVoidFunction {
            return reinterpret_cast<PFN_vkVoidFunction>(
                vkGetInstanceProcAddr(*static_cast<VkInstance*>(user_data), name));
        },
        &m_instance);  // NOLINT(bugprone-multi-level-implicit-pointer-conversion)
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForVulkan(window, true);
    ImGui_ImplVulkan_InitInfo ii{};
    ii.Instance = m_instance;
    ii.PhysicalDevice = m_physicalDevice;
    ii.Device = m_device;
    ii.QueueFamily = m_graphicsQueueFamily;
    ii.Queue = m_graphicsQueue;
    ii.DescriptorPool = m_imguiPool;
    ii.MinImageCount = 2;
    ii.ImageCount = static_cast<uint32_t>(m_swapchainImages.size());
    ii.MSAASamples = m_msaaSamples;
    ii.UseDynamicRendering = true;
    VkFormat colorFormat = m_swapchainFormat;
    ii.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ii.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineRenderingCreateInfo.pColorAttachmentFormats = &colorFormat;
    ii.PipelineRenderingCreateInfo.depthAttachmentFormat = m_depthFormat;
    return ImGui_ImplVulkan_Init(&ii);
}

auto Renderer::shutdownImgui() -> void {
    if (m_imguiPool) {
        vkDeviceWaitIdle(m_device);
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
    }
}

auto Renderer::createSkyboxPipeline() -> void {
    auto vertCode = loadSpv((onora::EngineCfg::shaderDir / "skybox_vert.spv").string().c_str());
    auto fragCode = loadSpv((onora::EngineCfg::shaderDir / "skybox_frag.spv").string().c_str());
    if (vertCode.empty() || fragCode.empty()) {
        return;
    }

    auto createShaderModule = [&](const uint32_t* code, size_t size, VkShaderModule* out) -> bool {
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = size;
        info.pCode = code;
        return vkCreateShaderModule(m_device, &info, nullptr, out) == VK_SUCCESS;
    };

    VkShaderModule vertModule = VK_NULL_HANDLE;
    VkShaderModule fragModule = VK_NULL_HANDLE;
    if (!createShaderModule(vertCode.data(), vertCode.size() * sizeof(uint32_t), &vertModule)) {
        return;
    }
    if (!createShaderModule(fragCode.data(), fragCode.size() * sizeof(uint32_t), &fragModule)) {
        vkDestroyShaderModule(m_device, vertModule, nullptr);
        return;
    }

    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertModule;
    vertStage.pName = "main";

    VkPipelineShaderStageCreateInfo fragStage{};
    fragStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStage.module = fragModule;
    fragStage.pName = "main";

    VkPipelineShaderStageCreateInfo stages[] = {vertStage, fragStage};

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 0;
    vertexInput.vertexAttributeDescriptionCount = 0;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = m_msaaSamples;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_FALSE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    m_skyboxDescLayout = createSkyboxDescriptorLayout(m_device);

    VkDescriptorSetLayout descLayout = m_skyboxDescLayout;
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &descLayout;

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(float) * 16 * 2;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;

    if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, &m_skyboxPipelineLayout) != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create skybox pipeline layout");
        return;
    }

    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &m_hdrFormat;
    renderingInfo.depthAttachmentFormat = m_depthFormat;
    renderingInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pNext = &renderingInfo;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = m_skyboxPipelineLayout;

    VkResult result = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_skyboxPipeline);
    if (result != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to create skybox pipeline: {}", static_cast<int>(result));
    }

    vkDestroyShaderModule(m_device, vertModule, nullptr);
    vkDestroyShaderModule(m_device, fragModule, nullptr);
}

auto Renderer::createSkyboxDescriptorLayout(VkDevice device) -> VkDescriptorSetLayout {
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;

    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout);
    return layout;
}

auto Renderer::createCommandPool() -> bool {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = m_graphicsQueueFamily;

    VK_CHECK(vkCreateCommandPool(m_device, &poolInfo, nullptr, &m_commandPool));
    return true;
}

auto Renderer::createCommandBuffers() -> void {
    m_commandBuffers.resize(m_swapchainImages.size());

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = m_commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(m_commandBuffers.size());

    VkResult result = vkAllocateCommandBuffers(m_device, &allocInfo, m_commandBuffers.data());
    if (result != VK_SUCCESS) {
        std::println(stderr, "Onora: failed to allocate command buffers: {}", static_cast<int>(result));
    }
}

auto Renderer::createSyncObjects() -> void {
    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (m_imageAvailableSemaphores[i] == VK_NULL_HANDLE) {
            vkCreateSemaphore(m_device, &semInfo, nullptr, &m_imageAvailableSemaphores[i]);
        }
        if (m_inFlightFences[i] == VK_NULL_HANDLE) {
            vkCreateFence(m_device, &fenceInfo, nullptr, &m_inFlightFences[i]);
        }
    }

    m_renderFinishedSemaphores.resize(m_swapchainImages.size());
    for (auto& sem : m_renderFinishedSemaphores) {
        vkCreateSemaphore(m_device, &semInfo, nullptr, &sem);
    }

    m_imagesInFlight.assign(m_swapchainImages.size(), VK_NULL_HANDLE);
}

auto Renderer::recreateFrameResources() -> void {
    m_imagesInFlight.resize(m_swapchainImages.size(), VK_NULL_HANDLE);
}

auto Renderer::beginSingleTimeCommands() -> VkCommandBuffer {
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = m_commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(m_device, &allocInfo, &cmd);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &beginInfo);

    return cmd;
}

auto Renderer::endSingleTimeCommands(VkCommandBuffer cmd) -> void {
    vkEndCommandBuffer(cmd);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;

    vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(m_graphicsQueue);

    vkFreeCommandBuffers(m_device, m_commandPool, 1, &cmd);
}

auto Renderer::drawFrame(GLFWwindow* window, const std::vector<RenderObject>& objects, const CameraData& camera,
                         const LightData& lightData) -> void {
    {
        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        if (fbW > 0 && fbH > 0 &&
            (std::cmp_not_equal(static_cast<uint32_t>(fbW), m_swapchainExtent.width) ||
             std::cmp_not_equal(static_cast<uint32_t>(fbH), m_swapchainExtent.height))) {
            recreateSwapchain(window);
            return;
        }
    }
    CpuScopeTimer frameCpuTimer(m_profiler.cpuTotalFrame);
    {
        CpuScopeTimer fenceTimer(m_profiler.cpuFenceWait);
        vkWaitForFences(m_device, 1, &m_inFlightFences[m_currentFrame], VK_TRUE, UINT64_MAX);
    }
    if (m_msaaPending) {
        applyPendingMsaaChange();
    }
    m_postProcess.resetPool(m_currentFrame);

    uint32_t imageIndex = 0;
    VkResult result = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX,
                                            m_imageAvailableSemaphores[m_currentFrame], VK_NULL_HANDLE, &imageIndex);

    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain(window);
        return;
    }

    m_imagesInFlight[imageIndex] = m_inFlightFences[m_currentFrame];

    vkResetFences(m_device, 1, &m_inFlightFences[m_currentFrame]);

    LightData ldUpload = lightData;
    if (m_sunOverride) {
        glm::vec3 nd = glm::length(m_sunDir) > 0.001f ? glm::normalize(m_sunDir) : glm::vec3(0, -1, 0);
        m_sunDir = nd;
        for (uint32_t i = 0; i < ldUpload.lightCount; ++i) {
            if (ldUpload.lights[i].positionAndType.w == 0.0f) {
                ldUpload.lights[i].positionAndType = glm::vec4(nd, 0.0f);
                ldUpload.lights[i].directionAndRange = glm::vec4(nd, 0.0f);
                break;
            }
        }
        if (ldUpload.lightCount == 0) {
            ldUpload.lightCount = 1;
            ldUpload.lights[0].positionAndType = glm::vec4(nd, 0.0f);
            ldUpload.lights[0].colorAndIntensity = glm::vec4(1.0f, 0.98f, 0.95f, 2.2f);
            ldUpload.lights[0].directionAndRange = glm::vec4(nd, 0.0f);
        }
    }
    CameraData camUpload = camera;
    {
        glm::vec3 dir = glm::vec3(0.0f, -1.0f, -0.3f);
        bool foundDir = false;
        for (uint32_t i = 0; i < ldUpload.lightCount; ++i) {
            if (ldUpload.lights[i].positionAndType.w == 0.0f) {
                auto d = glm::vec3(ldUpload.lights[i].directionAndRange);
                if (glm::length(d) < 0.001f) {
                    d = glm::vec3(ldUpload.lights[i].positionAndType);
                }
                if (glm::length(d) > 0.001f) {
                    dir = glm::normalize(d);
                    foundDir = true;
                    break;
                }
            }
        }
        if (!foundDir && ldUpload.lightCount > 0) {
            auto d = glm::vec3(ldUpload.lights[0].directionAndRange);
            if (glm::length(d) > 0.001f) {
                dir = glm::normalize(d);
            } else {
                auto p = glm::vec3(ldUpload.lights[0].positionAndType);
                if (glm::length(p) > 0.001f) {
                    dir = glm::normalize(p);
                }
            }
        }
        glm::vec3 center = glm::vec3(0.0f, 0.0f, -2.0f);
        float s = 22.0f;
        if (!objects.empty()) {
            glm::vec3 bmin(1e9f), bmax(-1e9f);
            bool hasB = false;
            for (auto& o : objects) {
                if (!o.mesh->hasBounds) {
                    continue;
                }
                glm::vec3 wmin, wmax;
                worldAABB(o.mesh->aabbMin, o.mesh->aabbMax, o.transform, wmin, wmax);
                bmin = glm::min(bmin, wmin);
                bmax = glm::max(bmax, wmax);
                hasB = true;
            }
            if (hasB) {
                center = (bmin + bmax) * 0.5f;
                glm::vec3 ext = (bmax - bmin) * 0.5f;
                float r = glm::length(ext);
                s = glm::clamp(r * 0.85f, 12.0f, 40.0f);
            }
        }
        glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
        if (fabs(glm::dot(dir, up)) > 0.98f) {
            up = glm::vec3(0.0f, 0.0f, 1.0f);
        }
        float dist = s * 1.5f + 12.0f;
        glm::mat4 lightView = glm::lookAt(center - dir * dist, center, up);
        float texelSize = (2.0f * s) / static_cast<float>(SHADOW_MAP_SIZE);
        glm::vec4 lightSpaceCenter = lightView * glm::vec4(center, 1.0f);
        lightSpaceCenter.x = std::round(lightSpaceCenter.x / texelSize) * texelSize;
        lightSpaceCenter.y = std::round(lightSpaceCenter.y / texelSize) * texelSize;
        glm::vec4 worldSnapped = glm::inverse(lightView) * lightSpaceCenter;
        auto snappedCenter = glm::vec3(worldSnapped);
        glm::vec3 snappedEye = snappedCenter - dir * dist;
        lightView = glm::lookAt(snappedEye, snappedCenter, up);
        glm::mat4 lightProj = glm::ortho(-s, s, -s, s, 1.0f, dist * 2.2f);
        lightProj[1][1] *= -1.0f;
        camUpload.lightViewProj = lightProj * lightView;
        camUpload.lightDir = glm::vec4(dir, 0.0f);
        camUpload.shadowParams = glm::vec4(m_enableShadows ? 1.0f : 0.0f, m_shadowBias, 0.0f, 0.0f);
    }
    {
        CpuScopeTimer uploadTimer(m_profiler.cpuBufferUpload);
        memcpy(m_cameraMapped[m_currentFrame], &camUpload, sizeof(CameraData));
        memcpy(m_lightMapped[m_currentFrame], &ldUpload, sizeof(LightData));
    }

    VkDescriptorSet curGlobalSet =
        m_globalDescriptorSets[m_currentFrame] ? m_globalDescriptorSets[m_currentFrame] : m_globalDescriptorSet;

    auto& cmd = m_commandBuffers[imageIndex];
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(cmd, &beginInfo);

    auto parallelCull = [&](const std::vector<RenderObject>& src, const Frustum& fr,
                            std::vector<RenderObject>& dst) -> void {
        dst.clear();
        if (dst.capacity() < src.size()) {
            dst.reserve(src.size());
        }
        if (src.size() < 64) {
            for (const auto& o : src) {
                if (!o.mesh->hasBounds) {
                    dst.push_back(o);
                    continue;
                }
                glm::vec3 wmin, wmax;
                worldAABB(o.mesh->aabbMin, o.mesh->aabbMax, o.transform, wmin, wmax);
                if (isVisibleAABB(fr, wmin, wmax)) {
                    dst.push_back(o);
                }
            }
            return;
        }
        size_t threads = m_cullPool.size();
        size_t chunk = (src.size() + threads - 1) / threads;
        if (m_cullLocals.size() != threads) {
            m_cullLocals.assign(threads, {});
            for (auto& v : m_cullLocals) {
                v.reserve(64);
            }
        }
        for (auto& v : m_cullLocals) {
            v.clear();
        }
        m_cullFuts.clear();
        m_cullFuts.reserve(threads);
        for (size_t t = 0; t < threads; ++t) {
            size_t start = t * chunk;
            size_t end = std::min(start + chunk, src.size());
            if (start >= end) {
                break;
            }
            m_cullFuts.emplace_back(m_cullPool.submit([&, t, start, end] -> void {
                auto& local = m_cullLocals[t];
                if (local.capacity() < end - start) {
                    local.reserve(end - start);
                }
                for (size_t i = start; i < end; ++i) {
                    const auto& o = src[i];
                    if (!o.mesh->hasBounds) {
                        local.push_back(o);
                        continue;
                    }
                    glm::vec3 wmin, wmax;
                    worldAABB(o.mesh->aabbMin, o.mesh->aabbMax, o.transform, wmin, wmax);
                    if (isVisibleAABB(fr, wmin, wmax)) {
                        local.push_back(o);
                    }
                }
            }));
        }
        for (auto& f : m_cullFuts) {
            f.get();
        }
        for (auto& local : m_cullLocals) {
            if (local.empty()) {
                continue;
            }
            dst.insert(dst.end(), local.begin(), local.end());
        }
    };

    const std::vector<RenderObject>* drawObjects = &objects;
    const std::vector<RenderObject>* shadowObjects = &objects;
    {
        CpuScopeTimer cullTimer(m_profiler.cpuCulling);
        if (m_enableFrustumCulling) {
            glm::mat4 vp = camera.projection * camera.view;
            Frustum fr = extractFrustum(vp);
            parallelCull(objects, fr, m_visibleObjects);
            if (!m_visibleObjects.empty()) {
                auto camPos = glm::vec3(camera.position);
                std::ranges::stable_sort(m_visibleObjects, [&](const RenderObject& a, const RenderObject& b) -> bool {
                    bool aBlend = m_materialManager.getAlphaMode(a.material) == AlphaMode::BLEND;
                    bool bBlend = m_materialManager.getAlphaMode(b.material) == AlphaMode::BLEND;
                    if (aBlend != bBlend) {
                        return !aBlend && bBlend;
                    }
                    if (a.material != b.material) {
                        return a.material < b.material;
                    }
                    auto pa = glm::vec3(a.transform[3]);
                    auto pb = glm::vec3(b.transform[3]);
                    float da = glm::dot(camPos - pa, camPos - pa);
                    float db = glm::dot(camPos - pb, camPos - pb);
                    if (aBlend) {
                        return da > db;
                    }
                    return da < db;
                });
            }
            m_culledCount = static_cast<uint32_t>(objects.size() - m_visibleObjects.size());
            m_drawnCount = static_cast<uint32_t>(m_visibleObjects.size());
            drawObjects = &m_visibleObjects;
        } else {
            m_culledCount = 0;
            m_drawnCount = static_cast<uint32_t>(objects.size());
        }

        if (m_enableShadows) {
            if (m_enableFrustumCulling) {
                Frustum shadowFr = extractFrustum(camUpload.lightViewProj);
                parallelCull(objects, shadowFr, m_shadowVisibleObjects);
                shadowObjects = &m_shadowVisibleObjects;
            }
        }
    }

    m_frameTriCount = 0;
    for (const auto& o : *drawObjects) {
        m_frameTriCount += o.mesh->indexCount / 3;
    }
    if (m_queryPool) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(m_physicalDevice, &props);
        double periodNs = props.limits.timestampPeriod;

        for (uint32_t stage = 0; stage < FrameProfiler::GPU_STAGE_COUNT; stage++) {
            uint64_t pair[2]{};
            VkResult r = vkGetQueryPoolResults(m_device, m_queryPool, stage * 2, 2, sizeof(pair), pair,
                                               sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
            if (r == VK_SUCCESS && pair[1] > pair[0] && pair[0] > 0) {
                double ms = static_cast<double>(pair[1] - pair[0]) * periodNs / 1e6;
                if (stage == FrameProfiler::GPU_STAGE_TOTAL) {
                    m_gpuMs = ms;
                }
                m_profiler.recordGpuStage(stage, ms);
            }
        }
    }
    {
        auto now = std::chrono::steady_clock::now();
        m_fpsFrameCount++;
        double elapsed = std::chrono::duration<double>(now - m_lastFpsTime).count();
        if (elapsed >= 0.5) {
            m_fps = m_fpsFrameCount / elapsed;
            m_fpsFrameCount = 0;
            m_lastFpsTime = now;
        }
    }
    if (m_queryPool) {
        vkCmdResetQueryPool(cmd, m_queryPool, 0, FrameProfiler::GPU_QUERY_COUNT);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_queryPool, 0);
    }

    VkExtent2D renderExtent = m_swapchainExtent;
    if (m_ppSettings.enableFSR) {
        float scale = m_ppSettings.fsrScale > 0.1f ? m_ppSettings.fsrScale : 1.5f;
        renderExtent.width = std::max(1u, static_cast<uint32_t>(static_cast<float>(m_swapchainExtent.width) / scale));
        renderExtent.height = std::max(1u, static_cast<uint32_t>(static_cast<float>(m_swapchainExtent.height) / scale));
    }
    bool useMsaa = m_msaaSamples != VK_SAMPLE_COUNT_1_BIT;

    {
        VkImageLayout oldL = m_hdrLayout;
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldL;
        b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = m_hdrImage;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        if (oldL == VK_IMAGE_LAYOUT_UNDEFINED) {
            b.srcAccessMask = 0;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &b);
        } else {
            b.srcAccessMask =
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        }
        m_hdrLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    if (useMsaa) {
        VkImageLayout oldL = m_hdrMsaaLayout;
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldL;
        b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = m_hdrMsaaImage;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        if (oldL == VK_IMAGE_LAYOUT_UNDEFINED) {
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &b);
        } else {
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        }
        m_hdrMsaaLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    {
        VkImageLayout oldL = m_depthLayout;
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldL == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_UNDEFINED
                                                        : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = m_depthImage;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        if (oldL == VK_IMAGE_LAYOUT_UNDEFINED) {
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0,
                                 0, nullptr, 0, nullptr, 1, &b);
        } else {
            b.srcAccessMask =
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            b.dstAccessMask =
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            vkCmdPipelineBarrier(cmd,
                                 VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                                 VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        }
        m_depthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    }

    bool doLightCull =
        lightData.lightCount > 8 && m_tileLightCount.buffer && m_tileLightIndices.buffer && m_lightCullPipeline;
    bool asyncCompute = doLightCull && m_computePool && m_computeQueueFamily != m_graphicsQueueFamily;
    if (doLightCull) {
        if (asyncCompute) {
            vkWaitForFences(m_device, 1, &m_computeFence, VK_TRUE, UINT64_MAX);
            vkResetFences(m_device, 1, &m_computeFence);
            vkResetCommandBuffer(m_computeCmd, 0);
            VkCommandBufferBeginInfo cbi{};
            cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            vkBeginCommandBuffer(m_computeCmd, &cbi);
            VkCommandBuffer computeCmd = m_computeCmd;
            vkCmdBindPipeline(computeCmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_lightCullPipeline);
            vkCmdBindDescriptorSets(computeCmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_lightCullPipelineLayout, 0, 1,
                                    &curGlobalSet, 0, nullptr);
            {
                uint32_t tilesX = (m_swapchainExtent.width + TILE_SIZE - 1) / TILE_SIZE;
                uint32_t tilesY = (m_swapchainExtent.height + TILE_SIZE - 1) / TILE_SIZE;
                struct CullPush {
                    float invViewProj[16];
                    uint32_t screenDims[2];
                    uint32_t tileCount[2];
                } cp{};
                glm::mat4 invViewProj = glm::inverse(camUpload.projection) * glm::inverse(camUpload.view);
                memcpy(cp.invViewProj, &invViewProj, sizeof(float) * 16);
                cp.screenDims[0] = m_swapchainExtent.width;
                cp.screenDims[1] = m_swapchainExtent.height;
                cp.tileCount[0] = tilesX;
                cp.tileCount[1] = tilesY;
                vkCmdPushConstants(computeCmd, m_lightCullPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cp),
                                   &cp);
                vkCmdDispatch(computeCmd, tilesX, tilesY, 1);
            }
            vkEndCommandBuffer(computeCmd);
            VkSubmitInfo si{};
            si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            si.commandBufferCount = 1;
            si.pCommandBuffers = &computeCmd;
            vkQueueSubmit(m_computeQueue, 1, &si, m_computeFence);
        } else {
            CpuScopeTimer timer(m_profiler.cpuLightCullRecord);
            if (m_queryPool) {
                vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_queryPool, 6);
            }
            dispatchLightCulling(cmd);
            if (m_queryPool) {
                vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queryPool, 7);
            }
        }
    }

    if (doLightCull) {
        if (asyncCompute) {
            vkWaitForFences(m_device, 1, &m_computeFence, VK_TRUE, UINT64_MAX);
        }
        VkBufferMemoryBarrier barriers[2]{};
        barriers[0].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        barriers[0].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[0].buffer = m_tileLightCount.buffer;
        barriers[0].offset = 0;
        barriers[0].size = m_tileLightCount.size;
        barriers[1] = barriers[0];
        barriers[1].buffer = m_tileLightIndices.buffer;
        barriers[1].size = m_tileLightIndices.size;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                             nullptr, 2, barriers, 0, nullptr);
    }

    if (m_enableShadows) {
        CpuScopeTimer timer(m_profiler.cpuShadowRecord);
        bool shadowNeedsUpdate = m_shadowDirty || !m_cacheShadows || m_shadowLayout == VK_IMAGE_LAYOUT_UNDEFINED;
        if (!shadowNeedsUpdate) {
            if (camUpload.lightViewProj != m_prevLightViewProj || camUpload.lightDir != m_prevLightDir ||
                m_prevShadowObjectsCount != shadowObjects->size()) {
                shadowNeedsUpdate = true;
            }
        }

        if (shadowNeedsUpdate) {
            if (m_queryPool) {
                vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_queryPool, 2);
            }
            renderShadowMap(cmd, *shadowObjects);
            if (m_queryPool) {
                vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queryPool, 3);
            }
            m_prevLightViewProj = camUpload.lightViewProj;
            m_prevLightDir = camUpload.lightDir;
            m_prevShadowObjectsCount = static_cast<uint32_t>(shadowObjects->size());
            m_shadowDirty = false;
        }
    }

    const auto& renderList = *drawObjects;
    bool doPrepass = m_enableDepthPrepass && m_depthPrepassPipeline != VK_NULL_HANDLE;
    if (doPrepass) {
        size_t opaqueCount = 0;
        for (const auto& o : renderList) {
            if (m_materialManager.getAlphaMode(o.material) != AlphaMode::BLEND) {
                opaqueCount++;
            } else {
                break;
            }
        }
        doPrepass = opaqueCount > 0;
    }

    if (doPrepass) {
        CpuScopeTimer timer(m_profiler.cpuPrepassRecord);
        if (m_queryPool) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_queryPool, 4);
        }
        VkClearValue depthClear{};
        depthClear.depthStencil = {.depth = 1.0f, .stencil = 0};
        VkRenderingAttachmentInfo depthPre{};
        depthPre.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depthPre.imageView = m_depthImageView;
        depthPre.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthPre.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthPre.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthPre.clearValue = depthClear;
        VkRenderingInfo preInfo{};
        preInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        preInfo.renderArea = {.offset = {.x = 0, .y = 0}, .extent = m_swapchainExtent};
        preInfo.layerCount = 1;
        preInfo.pDepthAttachment = &depthPre;
        vkCmdBeginRendering(cmd, &preInfo);
        VkViewport vp{};
        vp.width = static_cast<float>(renderExtent.width);
        vp.height = static_cast<float>(renderExtent.height);
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{};
        sc.extent = renderExtent;
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_depthPrepassPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &curGlobalSet, 0,
                                nullptr);
        VkBuffer curVBPre = VK_NULL_HANDLE;
        VkBuffer curIBPre = VK_NULL_HANDLE;
        for (const auto& obj : renderList) {
            if (m_materialManager.getAlphaMode(obj.material) == AlphaMode::BLEND) {
                break;
            }
            PushConstants push{};
            push.model = obj.transform;
            push.materialIndex = obj.material;
            push.screenWidth = static_cast<float>(renderExtent.width);
            push.screenHeight = static_cast<float>(renderExtent.height);
            vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(PushConstants), &push);
            VkBuffer vb = obj.mesh->vertexBuffer.buffer;
            VkBuffer ib = obj.mesh->indexBuffer.buffer;
            if (vb != curVBPre) {
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
                curVBPre = vb;
            }
            if (ib != curIBPre) {
                vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
                curIBPre = ib;
            }
            vkCmdDrawIndexed(cmd, obj.mesh->indexCount, 1, obj.mesh->firstIndex, obj.mesh->vertexOffset, 0);
        }
        vkCmdEndRendering(cmd);
        VkImageMemoryBarrier depthBarrier2{};
        depthBarrier2.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        depthBarrier2.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthBarrier2.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthBarrier2.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depthBarrier2.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depthBarrier2.image = m_depthImage;
        depthBarrier2.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                                          .baseMipLevel = 0,
                                          .levelCount = 1,
                                          .baseArrayLayer = 0,
                                          .layerCount = 1};
        depthBarrier2.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        depthBarrier2.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                             VK_DEPENDENCY_BY_REGION_BIT, 0, nullptr, 0, nullptr, 1, &depthBarrier2);
        if (m_queryPool) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queryPool, 5);
        }
    }

    VkClearValue clearColor = {{{0.05f, 0.05f, 0.05f, 1.0f}}};
    VkRenderingAttachmentInfo colorAttachment{};
    colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    colorAttachment.imageView = useMsaa ? m_hdrMsaaView : m_hdrView;
    colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAttachment.resolveMode = useMsaa ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE;
    colorAttachment.resolveImageView = useMsaa ? m_hdrView : VK_NULL_HANDLE;
    colorAttachment.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = useMsaa ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.clearValue = clearColor;

    VkClearValue depthClear2{};
    depthClear2.depthStencil = {.depth = 1.0f, .stencil = 0};
    VkRenderingAttachmentInfo depthAttachment{};
    depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depthAttachment.imageView = m_depthImageView;
    depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depthAttachment.loadOp = doPrepass ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.clearValue = depthClear2;

    const bool USE_SECONDARY = m_enableSecondary && !m_enableIndirect && renderList.size() >= 64;

    VkRenderingInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    renderingInfo.renderArea = {.offset = {.x = 0, .y = 0}, .extent = m_swapchainExtent};
    renderingInfo.layerCount = 1;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachments = &colorAttachment;
    renderingInfo.pDepthAttachment = &depthAttachment;
    if (USE_SECONDARY) {
        renderingInfo.flags = static_cast<VkRenderingFlags>(VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT |
                                                            VK_RENDERING_CONTENTS_INLINE_BIT_KHR);
    }

    vkCmdBeginRendering(cmd, &renderingInfo);

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(renderExtent.width);
    viewport.height = static_cast<float>(renderExtent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.offset = {.x = 0, .y = 0};
    scissor.extent = renderExtent;
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    if (m_skyboxPipeline && m_skyboxDescSet) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyboxPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyboxPipelineLayout, 0, 1, &m_skyboxDescSet, 0,
                                nullptr);
        struct {
            float invProjection[16];
            float invView[16];
        } skyboxPush{};
        glm::mat4 invProj = glm::inverse(camUpload.projection);
        glm::mat4 invView = glm::inverse(camUpload.view);
        memcpy(skyboxPush.invProjection, &invProj, sizeof(float) * 16);
        memcpy(skyboxPush.invView, &invView, sizeof(float) * 16);
        vkCmdPushConstants(cmd, m_skyboxPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(skyboxPush), &skyboxPush);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }

    auto drawRange = [&](VkCommandBuffer c, size_t start, size_t end) -> void {
        MaterialHandle curMat = UINT32_MAX;
        VkPipeline curPipe = VK_NULL_HANDLE;
        VkBuffer curVB = VK_NULL_HANDLE;
        VkBuffer curIB = VK_NULL_HANDLE;
        for (size_t i = start; i < end; ++i) {
            const auto& obj = renderList[i];
            bool isAlpha = m_materialManager.getAlphaMode(obj.material) == AlphaMode::BLEND;
            VkPipeline wanted = isAlpha ? m_meshPipelineAlpha : (doPrepass ? m_meshPipelineNoWrite : m_meshPipeline);
            if (wanted != curPipe) {
                vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, wanted);
                curPipe = wanted;
                curMat = UINT32_MAX;
            }
            if (obj.material != curMat) {
                if (obj.material >= m_materialDescriptorSets.size()) {
                    continue;
                }
                vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 1, 1,
                                        &m_materialDescriptorSets[obj.material], 0, nullptr);
                curMat = obj.material;
            }
            PushConstants push{};
            push.model = obj.transform;
            push.materialIndex = obj.material;
            push.screenWidth = static_cast<float>(renderExtent.width);
            push.screenHeight = static_cast<float>(renderExtent.height);
            vkCmdPushConstants(c, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(PushConstants), &push);
            VkBuffer vb = obj.mesh->vertexBuffer.buffer;
            VkBuffer ib = obj.mesh->indexBuffer.buffer;
            if (vb != curVB) {
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(c, 0, 1, &vb, &off);
                curVB = vb;
            }
            if (ib != curIB) {
                vkCmdBindIndexBuffer(c, ib, 0, VK_INDEX_TYPE_UINT32);
                curIB = ib;
            }
            vkCmdDrawIndexed(c, obj.mesh->indexCount, 1, obj.mesh->firstIndex, obj.mesh->vertexOffset, 0);
        }
    };

    {
        CpuScopeTimer timer(m_profiler.cpuForwardRecord);
        if (m_queryPool) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_queryPool, 8);
        }

        if (USE_SECONDARY) {
            auto& pools = m_secondaryPools[m_currentFrame];
            auto& cmds = m_secondaryCmds[m_currentFrame];
            size_t threads = m_cullPool.size();
            size_t chunk = (renderList.size() + threads - 1) / threads;
            size_t needed = (renderList.size() + chunk - 1) / chunk;
            if (pools.size() < needed) {
                for (size_t i = pools.size(); i < needed; ++i) {
                    VkCommandPoolCreateInfo cpi{};
                    cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
                    cpi.queueFamilyIndex = m_graphicsQueueFamily;
                    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
                    VkCommandPool pool = VK_NULL_HANDLE;
                    vkCreateCommandPool(m_device, &cpi, nullptr, &pool);
                    pools.push_back(pool);
                    VkCommandBufferAllocateInfo cai{};
                    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
                    cai.commandPool = pool;
                    cai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
                    cai.commandBufferCount = 1;
                    VkCommandBuffer cb = VK_NULL_HANDLE;
                    vkAllocateCommandBuffers(m_device, &cai, &cb);
                    cmds.push_back(cb);
                }
            }
            VkFormat colorFmt = m_hdrFormat;
            VkFormat depthFmt = m_depthFormat;
            VkCommandBufferInheritanceRenderingInfo inhRender{};
            inhRender.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO;
            inhRender.colorAttachmentCount = 1;
            inhRender.pColorAttachmentFormats = &colorFmt;
            inhRender.depthAttachmentFormat = depthFmt;
            inhRender.rasterizationSamples = m_msaaSamples;
            m_secondaryFutsTmp.clear();
            m_secondaryFutsTmp.reserve(needed);
            m_execCmdsTmp.clear();
            m_execCmdsTmp.reserve(needed);
            for (size_t t = 0; t < needed; ++t) {
                size_t start = t * chunk;
                size_t end = std::min(start + chunk, renderList.size());
                VkCommandBuffer scb = cmds[t];
                m_execCmdsTmp.push_back(scb);
                m_secondaryFutsTmp.emplace_back(m_cullPool.submit([&, scb, start, end, inhRender]() mutable -> void {
                    VkCommandBufferInheritanceInfo inh{};
                    inh.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
                    inh.pNext = &inhRender;
                    VkCommandBufferBeginInfo bi{};
                    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
                    bi.flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
                    bi.pInheritanceInfo = &inh;
                    vkResetCommandBuffer(scb, 0);
                    vkBeginCommandBuffer(scb, &bi);
                    vkCmdBindDescriptorSets(scb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &curGlobalSet,
                                            0, nullptr);
                    vkCmdBindDescriptorSets(scb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 2, 1,
                                            &m_materialSsboDescriptorSet, 0, nullptr);
                    VkViewport vp{};
                    vp.width = static_cast<float>(renderExtent.width);
                    vp.height = static_cast<float>(renderExtent.height);
                    vp.minDepth = 0;
                    vp.maxDepth = 1;
                    vkCmdSetViewport(scb, 0, 1, &vp);
                    VkRect2D sc{};
                    sc.extent = renderExtent;
                    vkCmdSetScissor(scb, 0, 1, &sc);
                    drawRange(scb, start, end);
                    vkEndCommandBuffer(scb);
                }));
            }
            for (auto& f : m_secondaryFutsTmp) {
                f.get();
            }
            vkCmdExecuteCommands(cmd, static_cast<uint32_t>(m_execCmdsTmp.size()), m_execCmdsTmp.data());
        } else {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &curGlobalSet, 0,
                                    nullptr);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 2, 1,
                                    &m_materialSsboDescriptorSet, 0, nullptr);
            VkDescriptorSet instSet = m_instanceDescriptorSets[m_currentFrame];
            if (m_enableIndirect && instSet) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 3, 1, &instSet, 0,
                                        nullptr);
            }
            bool indirectDone = false;
            if (m_enableIndirect) {
                size_t blendStart = renderList.size();
                for (size_t i = 0; i < renderList.size(); i++) {
                    if (m_materialManager.getAlphaMode(renderList[i].material) == AlphaMode::BLEND) {
                        blendStart = i;
                        break;
                    }
                }
                if (recordIndirectMain(cmd, renderList, renderExtent, doPrepass)) {
                    indirectDone = true;
                    if (blendStart < renderList.size()) {
                        drawRange(cmd, blendStart, renderList.size());
                    }
                }
            }
            if (!indirectDone) {
                drawRange(cmd, 0, renderList.size());
            }
        }

        vkCmdEndRendering(cmd);
        if (m_queryPool) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queryPool, 9);
        }
    }

    auto barrierImg = [&](VkImage img, VkImageLayout oldL, VkImageLayout newL, VkAccessFlags src, VkAccessFlags dst,
                          VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) -> void {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldL;
        b.newLayout = newL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vkCmdPipelineBarrier(cmd, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
    };

    barrierImg(m_hdrImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    m_hdrLayout = VK_IMAGE_LAYOUT_GENERAL;
    if (useMsaa) {
        m_hdrMsaaLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    auto transitionPostToGeneral = [&](VkImage img, VkImageLayout& layout) -> void {
        if (layout == VK_IMAGE_LAYOUT_GENERAL) {
            return;
        }
        VkImageLayout oldL = layout;
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldL;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        if (oldL == VK_IMAGE_LAYOUT_UNDEFINED) {
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0,
                                 nullptr, 0, nullptr, 1, &b);
        } else {
            b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        }
        layout = VK_IMAGE_LAYOUT_GENERAL;
    };
    transitionPostToGeneral(m_postPingImage, m_postPingLayout);
    transitionPostToGeneral(m_postPongImage, m_postPongLayout);
    transitionPostToGeneral(m_fsrIntermediateImage, m_fsrIntermediateLayout);

    VkImageView curView = m_hdrView;
    VkImage curImage = m_hdrImage;
    bool hasPP = m_ppSettings.enableLPM || m_ppSettings.enableFSR || m_ppSettings.enableCAS;
    if (hasPP) {
        CpuScopeTimer timer(m_profiler.cpuPostProcessRecord);
        if (m_queryPool) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_queryPool, 10);
        }
        if (m_ppSettings.enableLPM) {
            m_postProcess.dispatchLPM(cmd, m_currentFrame, curView, m_postPingView, m_swapchainExtent);
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                                 &mb, 0, nullptr, 0, nullptr);
            curView = m_postPingView;
            curImage = m_postPingImage;
        }
        if (m_ppSettings.enableFSR) {
            m_postProcess.dispatchFsrEasu(cmd, m_currentFrame, curView, m_fsrIntermediateView, renderExtent,
                                          m_swapchainExtent);
            {
                VkMemoryBarrier mb{};
                mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                                     1, &mb, 0, nullptr, 0, nullptr);
            }
            if (m_ppSettings.fsrSharpen) {
                m_postProcess.dispatchFsrRcas(cmd, m_currentFrame, m_fsrIntermediateView, m_postPongView,
                                              m_swapchainExtent, m_ppSettings.fsrSharpness);
                VkMemoryBarrier mb{};
                mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                                     1, &mb, 0, nullptr, 0, nullptr);
                curView = m_postPongView;
                curImage = m_postPongImage;
            } else {
                curView = m_fsrIntermediateView;
                curImage = m_fsrIntermediateImage;
            }
        } else if (m_ppSettings.enableCAS) {
            m_postProcess.dispatchCAS(cmd, m_currentFrame, curView, m_postPongView, m_swapchainExtent,
                                      m_swapchainExtent, m_ppSettings.casSharpness);
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                                 &mb, 0, nullptr, 0, nullptr);
            curView = m_postPongView;
            curImage = m_postPongImage;
        }
        if (m_queryPool) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queryPool, 11);
        }
    }

    VkImage finalSrc = hasPP ? curImage : m_hdrImage;
    {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.image = finalSrc;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &b);
    }
    VkImageMemoryBarrier swapToDst{};
    swapToDst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    swapToDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    swapToDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    swapToDst.image = m_swapchainImages[imageIndex];
    swapToDst.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                  .baseMipLevel = 0,
                                  .levelCount = 1,
                                  .baseArrayLayer = 0,
                                  .layerCount = 1};
    swapToDst.srcAccessMask = 0;
    swapToDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &swapToDst);

    VkImageBlit blit{};
    blit.srcSubresource = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1};
    blit.srcOffsets[0] = {.x = 0, .y = 0, .z = 0};
    blit.srcOffsets[1] = {.x = static_cast<int32_t>(m_swapchainExtent.width),
                          .y = static_cast<int32_t>(m_swapchainExtent.height),
                          .z = 1};
    blit.dstSubresource = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1};
    blit.dstOffsets[0] = {.x = 0, .y = 0, .z = 0};
    blit.dstOffsets[1] = {.x = static_cast<int32_t>(m_swapchainExtent.width),
                          .y = static_cast<int32_t>(m_swapchainExtent.height),
                          .z = 1};
    vkCmdBlitImage(cmd, finalSrc, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_swapchainImages[imageIndex],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);

    VkImageMemoryBarrier swapToColor{};
    swapToColor.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    swapToColor.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    swapToColor.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    swapToColor.image = m_swapchainImages[imageIndex];
    swapToColor.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                    .baseMipLevel = 0,
                                    .levelCount = 1,
                                    .baseArrayLayer = 0,
                                    .layerCount = 1};
    swapToColor.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    swapToColor.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &swapToColor);

    {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.image = finalSrc;
        b.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                              .baseMipLevel = 0,
                              .levelCount = 1,
                              .baseArrayLayer = 0,
                              .layerCount = 1};
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &b);
    }

    {
        CpuScopeTimer timer(m_profiler.cpuImguiRecord);
        VkClearValue clearColor2 = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
        VkRenderingAttachmentInfo col{};
        col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        col.imageView = m_swapchainImageViews[imageIndex];
        col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        col.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        col.clearValue = clearColor2;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {.offset = {.x = 0, .y = 0}, .extent = m_swapchainExtent};
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &col;
        vkCmdBeginRendering(cmd, &ri);
        if (m_queryPool) {
            ImGui_ImplVulkan_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.35f);
            ImGui::Begin("HUD", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoMove);
            ImGui::Text("FPS %.0f | %.2f ms | %u tris (%u/%u obj, %u culled)", m_fps, m_gpuMs, m_frameTriCount,
                        m_drawnCount, m_drawnCount + m_culledCount, m_culledCount);
            ImGui::Checkbox("Z-Prepass", &m_enableDepthPrepass);
            ImGui::Checkbox("Frustum Cull", &m_enableFrustumCulling);
            ImGui::Checkbox("Secondary CBs", &m_enableSecondary);
            ImGui::Checkbox("Indirect", &m_enableIndirect);
            ImGui::Checkbox("Shadows", &m_enableShadows);
            if (m_enableShadows) {
                ImGui::SameLine();
                ImGui::Checkbox("Cache", &m_cacheShadows);
                ImGui::SliderFloat("Bias", &m_shadowBias, 0.0f, 0.02f, "%.4f");
            }
            ImGui::Separator();
            ImGui::Checkbox("CAS", &m_ppSettings.enableCAS);
            if (m_ppSettings.enableCAS) {
                ImGui::SliderFloat("CAS Sharp", &m_ppSettings.casSharpness, 0.0f, 1.0f);
            }
            ImGui::Checkbox("FSR1", &m_ppSettings.enableFSR);
            if (m_ppSettings.enableFSR) {
                ImGui::SliderFloat("Scale", &m_ppSettings.fsrScale, 1.1f, 3.0f);
                ImGui::SliderFloat("FSR Sharp", &m_ppSettings.fsrSharpness, 0.0f, 2.0f);
                ImGui::Checkbox("FSR RCAS", &m_ppSettings.fsrSharpen);
                if (m_ppSettings.enableCAS) {
                    m_ppSettings.enableCAS = false;
                }
                ImGui::Text("Render %ux%u", renderExtent.width, renderExtent.height);
            }
            ImGui::Checkbox("LPM", &m_ppSettings.enableLPM);
            ImGui::Separator();
            ImGui::Checkbox("Sun Override", &m_sunOverride);
            if (m_sunOverride) {
                ImGui::SliderFloat3("Sun Dir", &m_sunDir.x, -1.0f, 1.0f);
                if (ImGui::Button("Normalize")) {
                    m_sunDir = glm::normalize(m_sunDir);
                }
                ImGui::SameLine();
                ImGui::Text("%.2f %.2f %.2f", m_sunDir.x, m_sunDir.y, m_sunDir.z);
                m_shadowDirty = true;
            }
            const char* msaaLabels[] = {"1x", "2x", "4x", "8x"};
            int curMsaa = 0;
            VkSampleCountFlagBits bits[] = {VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT,
                                            VK_SAMPLE_COUNT_8_BIT};
            for (int i = 0; i < 4; i++) {
                if (bits[i] == m_msaaSamples) {
                    curMsaa = i;
                }
            }
            if (ImGui::Combo("MSAA", &curMsaa, msaaLabels, 4)) {
                setMsaaSamples(bits[curMsaa]);
            }
            ImGui::End();
            if (m_gameHudCallback) {
                m_gameHudCallback();
            }
            ImGui::Render();
            ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
        }
        vkCmdEndRendering(cmd);
    }

    if (m_queryPool) {
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queryPool, 1);
    }

    VkImageMemoryBarrier presentBarrier{};
    presentBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    presentBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    presentBarrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    presentBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    presentBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    presentBarrier.image = m_swapchainImages[imageIndex];
    presentBarrier.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                       .baseMipLevel = 0,
                                       .levelCount = 1,
                                       .baseArrayLayer = 0,
                                       .layerCount = 1};
    presentBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    presentBarrier.dstAccessMask = 0;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &presentBarrier);

    vkEndCommandBuffer(cmd);

    VkSemaphore waitSemaphores[] = {m_imageAvailableSemaphores[m_currentFrame]};
    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSemaphore signalSemaphores[] = {m_renderFinishedSemaphores[imageIndex]};

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;

    {
        CpuScopeTimer timer(m_profiler.cpuQueueSubmit);
        vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, m_inFlightFences[m_currentFrame]);
    }

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;
    VkSwapchainKHR swapchains[] = {m_swapchain};
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapchains;
    presentInfo.pImageIndices = &imageIndex;

    {
        CpuScopeTimer timer(m_profiler.cpuPresent);
        result = vkQueuePresentKHR(m_graphicsQueue, &presentInfo);
    }
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        recreateSwapchain(window);
    }

    m_profiler.totalFrames++;
    m_currentFrame = (m_currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
}

auto Renderer::recreateSwapchain(GLFWwindow* window) -> void {
    int w = 0, h = 0;
    glfwGetFramebufferSize(window, &w, &h);
    while (w == 0 || h == 0) {
        glfwGetFramebufferSize(window, &w, &h);
        glfwWaitEvents();
    }

    vkDeviceWaitIdle(m_device);

    for (auto sem : m_renderFinishedSemaphores) {
        vkDestroySemaphore(m_device, sem, nullptr);
    }
    m_renderFinishedSemaphores.clear();

    if (!m_commandBuffers.empty()) {
        vkFreeCommandBuffers(m_device, m_commandPool, static_cast<uint32_t>(m_commandBuffers.size()),
                             m_commandBuffers.data());
        m_commandBuffers.clear();
    }
    resetImageLayouts();
    m_shadowLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    cleanupSwapchain();
    createSwapchain(window);
    createDepthResources();
    createMsaaResources();
    createHdrResources();
    createPostProcessImages();

    if (m_tileLightCount.buffer) {
        vmaDestroyBuffer(m_vmaAllocator.get(), m_tileLightCount.buffer, m_tileLightCount.allocation);
        m_tileLightCount = {};
    }
    if (m_tileLightIndices.buffer) {
        vmaDestroyBuffer(m_vmaAllocator.get(), m_tileLightIndices.buffer, m_tileLightIndices.allocation);
        m_tileLightIndices = {};
    }
    createTileBuffers();
    updateGlobalDescriptorSet();

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    m_renderFinishedSemaphores.resize(m_swapchainImages.size());
    for (auto& sem : m_renderFinishedSemaphores) {
        vkCreateSemaphore(m_device, &semInfo, nullptr, &sem);
    }
    m_commandBuffers.resize(m_swapchainImages.size());
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = m_commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(m_commandBuffers.size());
    vkAllocateCommandBuffers(m_device, &allocInfo, m_commandBuffers.data());
    recreateFrameResources();
}

auto Renderer::cleanupSwapchain() -> void {
    destroyPostProcessImages();
    destroyHdrResources();
    destroyMsaaResources();
    if (m_depthImageView) {
        vkDestroyImageView(m_device, m_depthImageView, nullptr);
        m_depthImageView = VK_NULL_HANDLE;
    }
    if (m_depthImage) {
        vmaDestroyImage(m_vmaAllocator.get(), m_depthImage, m_depthAllocation);
        m_depthImage = VK_NULL_HANDLE;
    }

    for (auto iv : m_swapchainImageViews) {
        vkDestroyImageView(m_device, iv, nullptr);
    }
    m_swapchainImageViews.clear();

    if (m_swapchain) {
        vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
        m_swapchain = VK_NULL_HANDLE;
    }

    m_imagesInFlight.clear();
}

auto Renderer::shutdown() -> void {
    if (!m_device) {
        return;
    }

    for (auto& f : m_cullFuts) {
        if (f.valid()) {
            f.wait();
        }
    }
    m_cullFuts.clear();
    for (auto& f : m_secondaryFutsTmp) {
        if (f.valid()) {
            f.wait();
        }
    }
    m_cullFuts.clear();
    m_secondaryFutsTmp.clear();
    m_cullPool.drain();
    vkDeviceWaitIdle(m_device);

    cleanupSwapchain();

    m_iblManager.destroy();
    m_textureManager.destroy();
    m_materialManager.shutdown();

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (m_cameraUBOs[i].buffer) {
            if (m_cameraMapped[i]) {
                vmaUnmapMemory(m_vmaAllocator.get(), m_cameraUBOs[i].allocation);
            }
            vmaDestroyBuffer(m_vmaAllocator.get(), m_cameraUBOs[i].buffer, m_cameraUBOs[i].allocation);
            m_cameraUBOs[i] = {};
            m_cameraMapped[i] = nullptr;
        }
        if (m_lightSSBOs[i].buffer) {
            if (m_lightMapped[i]) {
                vmaUnmapMemory(m_vmaAllocator.get(), m_lightSSBOs[i].allocation);
            }
            vmaDestroyBuffer(m_vmaAllocator.get(), m_lightSSBOs[i].buffer, m_lightSSBOs[i].allocation);
            m_lightSSBOs[i] = {};
            m_lightMapped[i] = nullptr;
        }
    }
    m_cameraUBO = {};
    m_lightSSBO = {};
    m_cameraMappedLegacy = nullptr;
    m_lightMappedLegacy = nullptr;

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (m_indirectMapped[i]) {
            vmaUnmapMemory(m_vmaAllocator.get(), m_indirectBuffers[i].allocation);
            m_indirectMapped[i] = nullptr;
        }
        if (m_instanceMapped[i]) {
            vmaUnmapMemory(m_vmaAllocator.get(), m_instanceBuffers[i].allocation);
            m_instanceMapped[i] = nullptr;
        }
        if (m_indirectBuffers[i].buffer) {
            m_bufferManager.destroyBuffer(m_indirectBuffers[i]);
            m_indirectBuffers[i] = {};
        }
        if (m_instanceBuffers[i].buffer) {
            m_bufferManager.destroyBuffer(m_instanceBuffers[i]);
            m_instanceBuffers[i] = {};
        }
        if (m_shadowIndirectMapped[i]) {
            vmaUnmapMemory(m_vmaAllocator.get(), m_shadowIndirectBuffers[i].allocation);
            m_shadowIndirectMapped[i] = nullptr;
        }
        if (m_shadowInstanceMapped[i]) {
            vmaUnmapMemory(m_vmaAllocator.get(), m_shadowInstanceBuffers[i].allocation);
            m_shadowInstanceMapped[i] = nullptr;
        }
        if (m_shadowIndirectBuffers[i].buffer) {
            m_bufferManager.destroyBuffer(m_shadowIndirectBuffers[i]);
            m_shadowIndirectBuffers[i] = {};
        }
        if (m_shadowInstanceBuffers[i].buffer) {
            m_bufferManager.destroyBuffer(m_shadowInstanceBuffers[i]);
            m_shadowInstanceBuffers[i] = {};
        }
        m_shadowInstanceDescriptorSets[i] = VK_NULL_HANDLE;
        m_instanceDescriptorSets[i] = VK_NULL_HANDLE;
    }

    m_bufferManager.destroy();

    destroyPipelines();
    destroyShadowResources();
    if (m_shadowPipeline) {
        vkDestroyPipeline(m_device, m_shadowPipeline, nullptr);
    }
    if (m_shadowPipelineIndirect) {
        vkDestroyPipeline(m_device, m_shadowPipelineIndirect, nullptr);
        m_shadowPipelineIndirect = VK_NULL_HANDLE;
    }
    if (m_shadowPipelineLayout) {
        vkDestroyPipelineLayout(m_device, m_shadowPipelineLayout, nullptr);
    }

    if (m_lightCullPipeline) {
        vkDestroyPipeline(m_device, m_lightCullPipeline, nullptr);
    }
    if (m_lightCullPipelineLayout) {
        vkDestroyPipelineLayout(m_device, m_lightCullPipelineLayout, nullptr);
    }
    if (m_computeFence) {
        vkDestroyFence(m_device, m_computeFence, nullptr);
    }
    if (m_computeSemaphore) {
        vkDestroySemaphore(m_device, m_computeSemaphore, nullptr);
    }
    if (m_computePool) {
        vkDestroyCommandPool(m_device, m_computePool, nullptr);
    }
    for (auto& pools : m_secondaryPools) {
        for (auto p : pools) {
            vkDestroyCommandPool(m_device, p, nullptr);
        }
    }
    if (m_skyboxPipeline) {
        vkDestroyPipeline(m_device, m_skyboxPipeline, nullptr);
    }
    if (m_skyboxPipelineLayout) {
        vkDestroyPipelineLayout(m_device, m_skyboxPipelineLayout, nullptr);
    }
    if (m_skyboxDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_skyboxDescLayout, nullptr);
    }

    m_postProcess.destroy();
    shutdownImgui();
    if (m_queryPool) {
        vkDestroyQueryPool(m_device, m_queryPool, nullptr);
    }
    if (m_imguiPool) {
        vkDestroyDescriptorPool(m_device, m_imguiPool, nullptr);
    }
    if (m_tileLightCount.buffer) {
        vmaDestroyBuffer(m_vmaAllocator.get(), m_tileLightCount.buffer, m_tileLightCount.allocation);
        m_tileLightCount = {};
    }
    if (m_tileLightIndices.buffer) {
        vmaDestroyBuffer(m_vmaAllocator.get(), m_tileLightIndices.buffer, m_tileLightIndices.allocation);
        m_tileLightIndices = {};
    }

    if (m_globalDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_globalDescLayout, nullptr);
    }
    if (m_materialDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_materialDescLayout, nullptr);
    }
    if (m_materialSsboDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_materialSsboDescLayout, nullptr);
    }
    if (m_instanceDescLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_instanceDescLayout, nullptr);
        m_instanceDescLayout = VK_NULL_HANDLE;
    }
    m_descriptorAllocator.destroy();

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        vkDestroySemaphore(m_device, m_imageAvailableSemaphores[i], nullptr);
        vkDestroyFence(m_device, m_inFlightFences[i], nullptr);
    }
    for (auto sem : m_renderFinishedSemaphores) {
        vkDestroySemaphore(m_device, sem, nullptr);
    }

    if (m_commandPool) {
        vkDestroyCommandPool(m_device, m_commandPool, nullptr);
    }

    m_vmaAllocator.destroy();
    vkDestroyDevice(m_device, nullptr);
    vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
    if (m_debugMessenger) {
        auto fp = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (fp) {
            fp(m_instance, m_debugMessenger, nullptr);
        }
        m_debugMessenger = VK_NULL_HANDLE;
    }
    vkDestroyInstance(m_instance, nullptr);

    m_device = VK_NULL_HANDLE;
}
