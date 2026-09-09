#include "postprocess.h"

#include <cstdint>
#include <cstring>

#include "core/engine_cfg.h"

#include <fstream>
#include <print>
#include <vector>
#include <volk.h>
// clang-format off
#include <cstdint>
#define FFX_CPU
#include <FidelityFX/gpu/ffx_core.h>
#include <FidelityFX/gpu/cas/ffx_cas.h>
#include <FidelityFX/gpu/fsr1/ffx_fsr1.h>
static float _ffx_fs2S; // NOLINT(readability-identifier-naming)
static float _ffx_hdr10S; // NOLINT(readability-identifier-naming)
static uint32_t _ffx_lpmCtl[96]; // NOLINT(readability-identifier-naming)
static void LpmSetupOut(uint32_t i, uint32_t* v) { // NOLINT(readability-identifier-naming)
    for (int j = 0; j < 4; ++j) {
      _ffx_lpmCtl[i * 4 + j] = v[j];
    }
}
#include <FidelityFX/gpu/lpm/ffx_lpm.h>
// clang-format on

static auto loadSpvFile(const char* path) -> std::vector<uint32_t> {
    std::ifstream f(path, std::ios::ate | std::ios::binary);
    if (!f.is_open()) {
        std::println(stderr, "FFX: failed to open {}", path);
        return {};
    }
    size_t s = static_cast<size_t>(f.tellg());
    std::vector<uint32_t> b(s / sizeof(uint32_t));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(s));
    return b;
}

auto PostProcess::init(VkDevice device, VkPhysicalDevice phys, VmaAllocator allocator) -> bool {
    m_device = device;
    m_phys = phys;
    m_alloc = allocator;
    if (!createSampler()) {
        return false;
    }
    if (!createDescriptorPool()) {
        return false;
    }
    if (!createUniformBuffers()) {
        return false;
    }
    if (!createLayouts()) {
        return false;
    }
    if (!createPipelines()) {
        return false;
    }
    return true;
}
void PostProcess::destroy() {
    if (!m_device) {
        return;
    }
    vkDeviceWaitIdle(m_device);
    if (m_casPipeline) {
        vkDestroyPipeline(m_device, m_casPipeline, nullptr);
    }
    if (m_easuPipeline) {
        vkDestroyPipeline(m_device, m_easuPipeline, nullptr);
    }
    if (m_rcasPipeline) {
        vkDestroyPipeline(m_device, m_rcasPipeline, nullptr);
    }
    if (m_lpmPipeline) {
        vkDestroyPipeline(m_device, m_lpmPipeline, nullptr);
    }
    if (m_casPipeLayout) {
        vkDestroyPipelineLayout(m_device, m_casPipeLayout, nullptr);
    }
    if (m_easuPipeLayout) {
        vkDestroyPipelineLayout(m_device, m_easuPipeLayout, nullptr);
    }
    if (m_rcasPipeLayout) {
        vkDestroyPipelineLayout(m_device, m_rcasPipeLayout, nullptr);
    }
    if (m_lpmPipeLayout) {
        vkDestroyPipelineLayout(m_device, m_lpmPipeLayout, nullptr);
    }
    if (m_casLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_casLayout, nullptr);
    }
    if (m_easuLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_easuLayout, nullptr);
    }
    if (m_rcasLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_rcasLayout, nullptr);
    }
    if (m_lpmLayout) {
        vkDestroyDescriptorSetLayout(m_device, m_lpmLayout, nullptr);
    }
    for (auto p : m_pools) {
        if (p) {
            vkDestroyDescriptorPool(m_device, p, nullptr);
        }
    }
    auto freeU = [&](Ubuf& u) -> void {
        if (u.buf) {
            vmaDestroyBuffer(m_alloc, u.buf, u.alloc);
        }
    };
    freeU(m_casUbo);
    freeU(m_fsrEasuUbo);
    freeU(m_fsrRcasUbo);
    freeU(m_lpmUbo);
    if (m_sampler) {
        vkDestroySampler(m_device, m_sampler, nullptr);
    }
    m_device = VK_NULL_HANDLE;
}
auto PostProcess::createSampler() -> bool {
    VkSamplerCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = VK_FILTER_LINEAR;
    ci.minFilter = VK_FILTER_LINEAR;
    ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return vkCreateSampler(m_device, &ci, nullptr, &m_sampler) == VK_SUCCESS;
}
auto PostProcess::createDescriptorPool() -> bool {
    VkDescriptorPoolSize sizes[] = {
        {.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .descriptorCount = 64},
        {.type = VK_DESCRIPTOR_TYPE_SAMPLER, .descriptorCount = 64},
        {.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 64},
        {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 64},
    };
    for (uint32_t i = 0; i < FRAMES; i++) {
        VkDescriptorPoolCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        ci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        ci.maxSets = 64;
        ci.poolSizeCount = 4;
        ci.pPoolSizes = sizes;
        if (vkCreateDescriptorPool(m_device, &ci, nullptr, &m_pools[i]) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}
auto PostProcess::createUniformBuffers() -> bool {
    auto make = [&](Ubuf& u, VkDeviceSize sz) -> bool {
        VkBufferCreateInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = sz;
        bi.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        VmaAllocationCreateInfo ai{};
        ai.usage = VMA_MEMORY_USAGE_AUTO;
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo inf{};
        if (vmaCreateBuffer(m_alloc, &bi, &ai, &u.buf, &u.alloc, &inf) != VK_SUCCESS) {
            return false;
        }
        u.size = sz;
        return true;
    };
    if (!make(m_casUbo, 32)) {
        return false;
    }
    if (!make(m_fsrEasuUbo, 80)) {
        return false;
    }
    if (!make(m_fsrRcasUbo, 80)) {
        return false;
    }
    if (!make(m_lpmUbo, 416)) {
        return false;
    }
    return true;
}
auto PostProcess::createLayouts() -> bool {
    {
        VkDescriptorSetLayoutBinding b[4]{};
        b[0].binding = 0;
        b[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        b[0].descriptorCount = 1;
        b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[1].binding = 1000;
        b[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        b[1].descriptorCount = 1;
        b[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[2].binding = 2000;
        b[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[2].descriptorCount = 1;
        b[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[3].binding = 3000;
        b[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        b[3].descriptorCount = 1;
        b[3].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        ci.bindingCount = 4;
        ci.pBindings = b;
        if (vkCreateDescriptorSetLayout(m_device, &ci, nullptr, &m_casLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkDescriptorSetLayoutBinding b[5]{};
        b[0].binding = 0;
        b[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        b[0].descriptorCount = 1;
        b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[1].binding = 1000;
        b[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        b[1].descriptorCount = 1;
        b[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[2].binding = 2000;
        b[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[2].descriptorCount = 1;
        b[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[3].binding = 2001;
        b[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[3].descriptorCount = 1;
        b[3].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[4].binding = 3000;
        b[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        b[4].descriptorCount = 1;
        b[4].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        ci.bindingCount = 5;
        ci.pBindings = b;
        if (vkCreateDescriptorSetLayout(m_device, &ci, nullptr, &m_easuLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkDescriptorSetLayoutBinding b[3]{};
        b[0].binding = 0;
        b[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        b[0].descriptorCount = 1;
        b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[1].binding = 2000;
        b[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[1].descriptorCount = 1;
        b[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[2].binding = 3000;
        b[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        b[2].descriptorCount = 1;
        b[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        ci.bindingCount = 3;
        ci.pBindings = b;
        if (vkCreateDescriptorSetLayout(m_device, &ci, nullptr, &m_rcasLayout) != VK_SUCCESS) {
            return false;
        }
        if (vkCreateDescriptorSetLayout(m_device, &ci, nullptr, &m_lpmLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPipelineLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        ci.setLayoutCount = 1;
        ci.pSetLayouts = &m_casLayout;
        if (vkCreatePipelineLayout(m_device, &ci, nullptr, &m_casPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPipelineLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        ci.setLayoutCount = 1;
        ci.pSetLayouts = &m_easuLayout;
        if (vkCreatePipelineLayout(m_device, &ci, nullptr, &m_easuPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPipelineLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        ci.setLayoutCount = 1;
        ci.pSetLayouts = &m_rcasLayout;
        if (vkCreatePipelineLayout(m_device, &ci, nullptr, &m_rcasPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPipelineLayoutCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        ci.setLayoutCount = 1;
        ci.pSetLayouts = &m_lpmLayout;
        if (vkCreatePipelineLayout(m_device, &ci, nullptr, &m_lpmPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}
auto PostProcess::loadModule(const char* path) -> VkShaderModule {
    auto code = loadSpvFile(path);
    if (code.empty()) {
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = code.size() * 4;
    ci.pCode = code.data();
    VkShaderModule m{};
    vkCreateShaderModule(m_device, &ci, nullptr, &m);
    return m;
}
auto PostProcess::createPipelines() -> bool {
    auto mk = [&](VkShaderModule mod, VkPipelineLayout layout, VkPipeline* out) -> bool {
        VkPipelineShaderStageCreateInfo st{};
        st.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        st.module = mod;
        st.pName = "main";
        VkComputePipelineCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        ci.stage = st;
        ci.layout = layout;
        return vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &ci, nullptr, out) == VK_SUCCESS;
    };
    VkShaderModule m0 = loadModule((onora::EngineCfg::shaderDir / "ffx" / "ffx_cas.spv").string().c_str());
    VkShaderModule m1 = loadModule((onora::EngineCfg::shaderDir / "ffx" / "ffx_fsr_easu.spv").string().c_str());
    VkShaderModule m2 = loadModule((onora::EngineCfg::shaderDir / "ffx" / "ffx_fsr_rcas.spv").string().c_str());
    VkShaderModule m3 = loadModule((onora::EngineCfg::shaderDir / "ffx" / "ffx_lpm.spv").string().c_str());
    bool ok = true;
    if (m0) {
        ok &= mk(m0, m_casPipeLayout, &m_casPipeline);
        vkDestroyShaderModule(m_device, m0, nullptr);
    } else {
        ok = false;
    }
    if (m1) {
        ok &= mk(m1, m_easuPipeLayout, &m_easuPipeline);
        vkDestroyShaderModule(m_device, m1, nullptr);
    } else {
        ok = false;
    }
    if (m2) {
        ok &= mk(m2, m_rcasPipeLayout, &m_rcasPipeline);
        vkDestroyShaderModule(m_device, m2, nullptr);
    } else {
        ok = false;
    }
    if (m3) {
        ok &= mk(m3, m_lpmPipeLayout, &m_lpmPipeline);
        vkDestroyShaderModule(m_device, m3, nullptr);
    } else {
        ok = false;
    }
    if (!ok) {
        std::println(stderr, "FFX: pipeline creation failed");
    } else {
        std::println("FFX: pipelines created CAS={} EASU={} RCAS={} LPM={}", reinterpret_cast<void*>(m_casPipeline),
                     reinterpret_cast<void*>(m_easuPipeline), reinterpret_cast<void*>(m_rcasPipeline),
                     reinterpret_cast<void*>(m_lpmPipeline));
    }
    return ok;
}
void PostProcess::dispatchCAS(VkCommandBuffer cmd, uint32_t frame, VkImageView inView, VkImageView outView,
                              VkExtent2D inExtent, VkExtent2D outExtent, float sharpness) {
    if (!m_casPipeline) {
        return;
    }
    FfxUInt32x4 c0{}, c1{};
    ffxCasSetup(c0, c1, sharpness, static_cast<float>(inExtent.width), static_cast<float>(inExtent.height),
                static_cast<float>(outExtent.width), static_cast<float>(outExtent.height));
    void* p = nullptr;
    vmaMapMemory(m_alloc, m_casUbo.alloc, &p);
    memcpy(p, c0, sizeof(c0));
    memcpy(static_cast<char*>(p) + 16, c1, sizeof(c1));
    vmaUnmapMemory(m_alloc, m_casUbo.alloc);
    VkDescriptorSet set{};
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = m_pools[frame % FRAMES];
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &m_casLayout;
    vkAllocateDescriptorSets(m_device, &ai, &set);
    VkDescriptorImageInfo inInfo{};
    inInfo.imageView = inView;
    inInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorImageInfo sampInfo{};
    sampInfo.sampler = m_sampler;
    VkDescriptorImageInfo outInfo{};
    outInfo.imageView = outView;
    outInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorBufferInfo bufInfo{};
    bufInfo.buffer = m_casUbo.buf;
    bufInfo.range = 32;
    VkWriteDescriptorSet w[4]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    w[0].pImageInfo = &inInfo;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = set;
    w[1].dstBinding = 1000;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    w[1].pImageInfo = &sampInfo;
    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = set;
    w[2].dstBinding = 2000;
    w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[2].pImageInfo = &outInfo;
    w[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[3].dstSet = set;
    w[3].dstBinding = 3000;
    w[3].descriptorCount = 1;
    w[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[3].pBufferInfo = &bufInfo;
    vkUpdateDescriptorSets(m_device, 4, w, 0, nullptr);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_casPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_casPipeLayout, 0, 1, &set, 0, nullptr);
    uint32_t dx = (outExtent.width + 15) / 16, dy = (outExtent.height + 15) / 16;
    vkCmdDispatch(cmd, dx, dy, 1);
}
void PostProcess::dispatchFsrEasu(VkCommandBuffer cmd, uint32_t frame, VkImageView inView, VkImageView outView,
                                  VkExtent2D inExtent, VkExtent2D outExtent) {
    if (!m_easuPipeline) {
        return;
    }
    FfxUInt32x4 c0{}, c1{}, c2{}, c3{};
    ffxFsrPopulateEasuConstants(c0, c1, c2, c3, static_cast<float>(inExtent.width), static_cast<float>(inExtent.height),
                                static_cast<float>(outExtent.width), static_cast<float>(outExtent.height),
                                static_cast<float>(outExtent.width), static_cast<float>(outExtent.height));
    struct {
        FfxUInt32x4 c0, c1, c2, c3, s;
    } consts{};
    memcpy(consts.c0, c0, sizeof(c0));
    memcpy(consts.c1, c1, sizeof(c1));
    memcpy(consts.c2, c2, sizeof(c2));
    memcpy(consts.c3, c3, sizeof(c3));
    consts.s[0] = 0;
    consts.s[1] = 0;
    consts.s[2] = 0;
    consts.s[3] = 0;
    void* p = nullptr;
    vmaMapMemory(m_alloc, m_fsrEasuUbo.alloc, &p);
    memcpy(p, &consts, sizeof(consts));
    vmaUnmapMemory(m_alloc, m_fsrEasuUbo.alloc);
    VkDescriptorSet set{};
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = m_pools[frame % FRAMES];
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &m_easuLayout;
    vkAllocateDescriptorSets(m_device, &ai, &set);
    VkDescriptorImageInfo inInfo{};
    inInfo.imageView = inView;
    inInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorImageInfo sampInfo{};
    sampInfo.sampler = m_sampler;
    VkDescriptorImageInfo outInfo{};
    outInfo.imageView = outView;
    outInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorImageInfo dummyOut{};
    dummyOut.imageView = outView;
    dummyOut.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorBufferInfo bufInfo{};
    bufInfo.buffer = m_fsrEasuUbo.buf;
    bufInfo.range = 80;
    VkWriteDescriptorSet w[5]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    w[0].pImageInfo = &inInfo;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = set;
    w[1].dstBinding = 1000;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    w[1].pImageInfo = &sampInfo;
    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = set;
    w[2].dstBinding = 2000;
    w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[2].pImageInfo = &outInfo;
    w[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[3].dstSet = set;
    w[3].dstBinding = 2001;
    w[3].descriptorCount = 1;
    w[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[3].pImageInfo = &dummyOut;
    w[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[4].dstSet = set;
    w[4].dstBinding = 3000;
    w[4].descriptorCount = 1;
    w[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[4].pBufferInfo = &bufInfo;
    vkUpdateDescriptorSets(m_device, 5, w, 0, nullptr);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_easuPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_easuPipeLayout, 0, 1, &set, 0, nullptr);
    uint32_t dx = (outExtent.width + 15) / 16, dy = (outExtent.height + 15) / 16;
    vkCmdDispatch(cmd, dx, dy, 1);
}
void PostProcess::dispatchFsrRcas(VkCommandBuffer cmd, uint32_t frame, VkImageView inView, VkImageView outView,
                                  VkExtent2D extent, float sharpness) {
    if (!m_rcasPipeline) {
        return;
    }
    FfxUInt32x4 con{};
    float s = (-2.0f * sharpness) + 2.0f;
    FsrRcasCon(con, s);
    struct {
        FfxUInt32x4 c0, c1, c2, c3, s;
    } consts{};
    memcpy(consts.c0, con, sizeof(con));
    consts.s[0] = 0;
    void* p = nullptr;
    vmaMapMemory(m_alloc, m_fsrRcasUbo.alloc, &p);
    memcpy(p, &consts, sizeof(consts));
    vmaUnmapMemory(m_alloc, m_fsrRcasUbo.alloc);
    VkDescriptorSet set{};
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = m_pools[frame % FRAMES];
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &m_rcasLayout;
    vkAllocateDescriptorSets(m_device, &ai, &set);
    VkDescriptorImageInfo inInfo{};
    inInfo.imageView = inView;
    inInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorImageInfo outInfo{};
    outInfo.imageView = outView;
    outInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorBufferInfo bufInfo{};
    bufInfo.buffer = m_fsrRcasUbo.buf;
    bufInfo.range = 80;
    VkWriteDescriptorSet w[3]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    w[0].pImageInfo = &inInfo;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = set;
    w[1].dstBinding = 2000;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[1].pImageInfo = &outInfo;
    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = set;
    w[2].dstBinding = 3000;
    w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[2].pBufferInfo = &bufInfo;
    vkUpdateDescriptorSets(m_device, 3, w, 0, nullptr);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_rcasPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_rcasPipeLayout, 0, 1, &set, 0, nullptr);
    uint32_t dx = (extent.width + 15) / 16, dy = (extent.height + 15) / 16;
    vkCmdDispatch(cmd, dx, dy, 1);
}
void PostProcess::dispatchLPM(VkCommandBuffer cmd, uint32_t frame, VkImageView inView, VkImageView outView,
                              VkExtent2D extent) {
    if (!m_lpmPipeline) {
        return;
    }
    for (auto& ctl : _ffx_lpmCtl) {
        ctl = 0;
    }
    FfxFloat32x2 r = {0.64f, 0.33f}, g = {0.30f, 0.60f}, b = {0.15f, 0.06f}, wp = {0.3127f, 0.3290f};
    FfxFloat32x2 rO, gO, bO, wO, rC, gC, bC, wC;
    memcpy(rO, r, sizeof(r));
    memcpy(gO, g, sizeof(g));
    memcpy(bO, b, sizeof(b));
    memcpy(wO, wp, sizeof(wp));
    memcpy(rC, r, sizeof(r));
    memcpy(gC, g, sizeof(g));
    memcpy(bC, b, sizeof(b));
    memcpy(wC, wp, sizeof(wp));
    float sc = 1.0f;
    FfxFloat32x3 sat = {1.0f, 1.0f, 1.0f}, cross = {0.5f, 0.5f, 0.5f};
    FfxCalculateLpmConsts(true, false, false, false, false, false, r, g, b, wp, rO, gO, bO, wO, rC, gC, bC, wC, sc,
                          0.0f, 6.0f, 1.0f, 1.0f, 1.0f, sat, cross);
    uint32_t con = 0, soft = 0, con2 = 0, clip = 0, scaleOnly = 0;
    struct {
        uint32_t ctl[96];
        uint32_t shoulder, con, soft, con2, clip, scaleOnly, displayMode, pad;
    } data{};
    memcpy(data.ctl, _ffx_lpmCtl, sizeof(_ffx_lpmCtl));
    data.shoulder = 1;
    data.con = con;
    data.soft = soft;
    data.con2 = con2;
    data.clip = clip;
    data.scaleOnly = scaleOnly;
    data.displayMode = 0;
    void* p = nullptr;
    vmaMapMemory(m_alloc, m_lpmUbo.alloc, &p);
    memcpy(p, &data, sizeof(data));
    vmaUnmapMemory(m_alloc, m_lpmUbo.alloc);
    VkDescriptorSet set{};
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = m_pools[frame % FRAMES];
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &m_lpmLayout;
    vkAllocateDescriptorSets(m_device, &ai, &set);
    VkDescriptorImageInfo inInfo{};
    inInfo.imageView = inView;
    inInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorImageInfo outInfo{};
    outInfo.imageView = outView;
    outInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorBufferInfo bufInfo{};
    bufInfo.buffer = m_lpmUbo.buf;
    bufInfo.range = 416;
    VkWriteDescriptorSet wr[3]{};
    wr[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wr[0].dstSet = set;
    wr[0].dstBinding = 0;
    wr[0].descriptorCount = 1;
    wr[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    wr[0].pImageInfo = &inInfo;
    wr[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wr[1].dstSet = set;
    wr[1].dstBinding = 2000;
    wr[1].descriptorCount = 1;
    wr[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    wr[1].pImageInfo = &outInfo;
    wr[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wr[2].dstSet = set;
    wr[2].dstBinding = 3000;
    wr[2].descriptorCount = 1;
    wr[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    wr[2].pBufferInfo = &bufInfo;
    vkUpdateDescriptorSets(m_device, 3, wr, 0, nullptr);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_lpmPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_lpmPipeLayout, 0, 1, &set, 0, nullptr);
    uint32_t dx = (extent.width + 15) / 16, dy = (extent.height + 15) / 16;
    vkCmdDispatch(cmd, dx, dy, 1);
}
