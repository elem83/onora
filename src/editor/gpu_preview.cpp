#include "editor/gpu_preview.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <regex>
#include <sstream>

#include <backends/imgui_impl_vulkan.h>
#include <dlfcn.h>
#include <stb_image.h>
#include <volk.h>

#include "gfx/backend/vulkan/context_vulkan.hpp"

namespace onora::editor {

namespace {

struct VkFns {
    PFN_vkGetDeviceProcAddr getDeviceProcAddr = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties getPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkCreateCommandPool createCommandPool = nullptr;
    PFN_vkDestroyCommandPool destroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers allocateCommandBuffers = nullptr;
    PFN_vkFreeCommandBuffers freeCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer beginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer endCommandBuffer = nullptr;
    PFN_vkCreateFence createFence = nullptr;
    PFN_vkDestroyFence destroyFence = nullptr;
    PFN_vkResetFences resetFences = nullptr;
    PFN_vkWaitForFences waitForFences = nullptr;
    PFN_vkQueueSubmit queueSubmit = nullptr;
    PFN_vkDeviceWaitIdle deviceWaitIdle = nullptr;
    PFN_vkCreateImage createImage = nullptr;
    PFN_vkDestroyImage destroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements getImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory bindImageMemory = nullptr;
    PFN_vkCreateImageView createImageView = nullptr;
    PFN_vkDestroyImageView destroyImageView = nullptr;
    PFN_vkCreateSampler createSampler = nullptr;
    PFN_vkDestroySampler destroySampler = nullptr;
    PFN_vkCreateBuffer createBuffer = nullptr;
    PFN_vkDestroyBuffer destroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements getBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory bindBufferMemory = nullptr;
    PFN_vkAllocateMemory allocateMemory = nullptr;
    PFN_vkFreeMemory freeMemory = nullptr;
    PFN_vkMapMemory mapMemory = nullptr;
    PFN_vkUnmapMemory unmapMemory = nullptr;
    PFN_vkCreateDescriptorSetLayout createDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout destroyDescriptorSetLayout = nullptr;
    PFN_vkCreateDescriptorPool createDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool destroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets allocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets updateDescriptorSets = nullptr;
    PFN_vkCreatePipelineLayout createPipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout destroyPipelineLayout = nullptr;
    PFN_vkCreateShaderModule createShaderModule = nullptr;
    PFN_vkDestroyShaderModule destroyShaderModule = nullptr;
    PFN_vkCreateComputePipelines createComputePipelines = nullptr;
    PFN_vkDestroyPipeline destroyPipeline = nullptr;
    PFN_vkCmdPipelineBarrier cmdPipelineBarrier = nullptr;
    PFN_vkCmdClearColorImage cmdClearColorImage = nullptr;
    PFN_vkCmdCopyBufferToImage cmdCopyBufferToImage = nullptr;
    PFN_vkCmdBindPipeline cmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets cmdBindDescriptorSets = nullptr;
    PFN_vkCmdDispatch cmdDispatch = nullptr;

    auto load(const VkInstance instance, const VkDevice device) -> bool {
        void* vkLib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (vkLib == nullptr) {
            return false;
        }
        auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(vkLib, "vkGetInstanceProcAddr"));
        if (gipa == nullptr) {
            return false;
        }
        getPhysicalDeviceMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
            gipa(instance, "vkGetPhysicalDeviceMemoryProperties"));
        getDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
            gipa(instance, "vkGetDeviceProcAddr"));
        if (getDeviceProcAddr == nullptr || getPhysicalDeviceMemoryProperties == nullptr) {
            return false;
        }
        auto dp = [&](const char* name) { return getDeviceProcAddr(device, name); };
        createCommandPool = reinterpret_cast<PFN_vkCreateCommandPool>(dp("vkCreateCommandPool"));
        destroyCommandPool = reinterpret_cast<PFN_vkDestroyCommandPool>(dp("vkDestroyCommandPool"));
        allocateCommandBuffers = reinterpret_cast<PFN_vkAllocateCommandBuffers>(dp("vkAllocateCommandBuffers"));
        freeCommandBuffers = reinterpret_cast<PFN_vkFreeCommandBuffers>(dp("vkFreeCommandBuffers"));
        beginCommandBuffer = reinterpret_cast<PFN_vkBeginCommandBuffer>(dp("vkBeginCommandBuffer"));
        endCommandBuffer = reinterpret_cast<PFN_vkEndCommandBuffer>(dp("vkEndCommandBuffer"));
        createFence = reinterpret_cast<PFN_vkCreateFence>(dp("vkCreateFence"));
        destroyFence = reinterpret_cast<PFN_vkDestroyFence>(dp("vkDestroyFence"));
        resetFences = reinterpret_cast<PFN_vkResetFences>(dp("vkResetFences"));
        waitForFences = reinterpret_cast<PFN_vkWaitForFences>(dp("vkWaitForFences"));
        queueSubmit = reinterpret_cast<PFN_vkQueueSubmit>(dp("vkQueueSubmit"));
        deviceWaitIdle = reinterpret_cast<PFN_vkDeviceWaitIdle>(dp("vkDeviceWaitIdle"));
        createImage = reinterpret_cast<PFN_vkCreateImage>(dp("vkCreateImage"));
        destroyImage = reinterpret_cast<PFN_vkDestroyImage>(dp("vkDestroyImage"));
        getImageMemoryRequirements = reinterpret_cast<PFN_vkGetImageMemoryRequirements>(dp("vkGetImageMemoryRequirements"));
        bindImageMemory = reinterpret_cast<PFN_vkBindImageMemory>(dp("vkBindImageMemory"));
        createImageView = reinterpret_cast<PFN_vkCreateImageView>(dp("vkCreateImageView"));
        destroyImageView = reinterpret_cast<PFN_vkDestroyImageView>(dp("vkDestroyImageView"));
        createSampler = reinterpret_cast<PFN_vkCreateSampler>(dp("vkCreateSampler"));
        destroySampler = reinterpret_cast<PFN_vkDestroySampler>(dp("vkDestroySampler"));
        createBuffer = reinterpret_cast<PFN_vkCreateBuffer>(dp("vkCreateBuffer"));
        destroyBuffer = reinterpret_cast<PFN_vkDestroyBuffer>(dp("vkDestroyBuffer"));
        getBufferMemoryRequirements = reinterpret_cast<PFN_vkGetBufferMemoryRequirements>(dp("vkGetBufferMemoryRequirements"));
        bindBufferMemory = reinterpret_cast<PFN_vkBindBufferMemory>(dp("vkBindBufferMemory"));
        allocateMemory = reinterpret_cast<PFN_vkAllocateMemory>(dp("vkAllocateMemory"));
        freeMemory = reinterpret_cast<PFN_vkFreeMemory>(dp("vkFreeMemory"));
        mapMemory = reinterpret_cast<PFN_vkMapMemory>(dp("vkMapMemory"));
        unmapMemory = reinterpret_cast<PFN_vkUnmapMemory>(dp("vkUnmapMemory"));
        createDescriptorSetLayout = reinterpret_cast<PFN_vkCreateDescriptorSetLayout>(dp("vkCreateDescriptorSetLayout"));
        destroyDescriptorSetLayout = reinterpret_cast<PFN_vkDestroyDescriptorSetLayout>(dp("vkDestroyDescriptorSetLayout"));
        createDescriptorPool = reinterpret_cast<PFN_vkCreateDescriptorPool>(dp("vkCreateDescriptorPool"));
        destroyDescriptorPool = reinterpret_cast<PFN_vkDestroyDescriptorPool>(dp("vkDestroyDescriptorPool"));
        allocateDescriptorSets = reinterpret_cast<PFN_vkAllocateDescriptorSets>(dp("vkAllocateDescriptorSets"));
        updateDescriptorSets = reinterpret_cast<PFN_vkUpdateDescriptorSets>(dp("vkUpdateDescriptorSets"));
        createPipelineLayout = reinterpret_cast<PFN_vkCreatePipelineLayout>(dp("vkCreatePipelineLayout"));
        destroyPipelineLayout = reinterpret_cast<PFN_vkDestroyPipelineLayout>(dp("vkDestroyPipelineLayout"));
        createShaderModule = reinterpret_cast<PFN_vkCreateShaderModule>(dp("vkCreateShaderModule"));
        destroyShaderModule = reinterpret_cast<PFN_vkDestroyShaderModule>(dp("vkDestroyShaderModule"));
        createComputePipelines = reinterpret_cast<PFN_vkCreateComputePipelines>(dp("vkCreateComputePipelines"));
        destroyPipeline = reinterpret_cast<PFN_vkDestroyPipeline>(dp("vkDestroyPipeline"));
        cmdPipelineBarrier = reinterpret_cast<PFN_vkCmdPipelineBarrier>(dp("vkCmdPipelineBarrier"));
        cmdClearColorImage = reinterpret_cast<PFN_vkCmdClearColorImage>(dp("vkCmdClearColorImage"));
        cmdCopyBufferToImage = reinterpret_cast<PFN_vkCmdCopyBufferToImage>(dp("vkCmdCopyBufferToImage"));
        cmdBindPipeline = reinterpret_cast<PFN_vkCmdBindPipeline>(dp("vkCmdBindPipeline"));
        cmdBindDescriptorSets = reinterpret_cast<PFN_vkCmdBindDescriptorSets>(dp("vkCmdBindDescriptorSets"));
        cmdDispatch = reinterpret_cast<PFN_vkCmdDispatch>(dp("vkCmdDispatch"));
        return createCommandPool != nullptr && createComputePipelines != nullptr && cmdDispatch != nullptr;
    }
};

VkFns gVk;

constexpr uint32_t kParamFloatBudget = 256U;
constexpr uint32_t kFrameFloatCount = 32U;
constexpr uint32_t kTotalUboFloats = kFrameFloatCount + kParamFloatBudget;

auto findMemoryType(const VkPhysicalDevice phys, const uint32_t filter, const VkMemoryPropertyFlags props) -> uint32_t {
    VkPhysicalDeviceMemoryProperties memProps{};
    gVk.getPhysicalDeviceMemoryProperties(phys, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((filter & (1U << i)) != 0U && (memProps.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

auto readFileBytes(const std::filesystem::path& path) -> std::vector<uint8_t> {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const auto sz = in.tellg();
    if (sz <= 0) {
        return {};
    }
    std::vector<uint8_t> out(static_cast<size_t>(sz));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(out.data()), sz);
    return out;
}

auto hashBytes(const std::string_view s) -> uint64_t {
    uint64_t h = 1469598103934665603ULL;
    for (const char ch : s) {
        h ^= static_cast<unsigned char>(ch);
        h *= 1099511628211ULL;
    }
    return h;
}

struct ParsedUniform {
    std::string kind;
    std::string name;
    std::string initExpr;
    uint32_t components = 1;
};

struct TransformedShader {
    std::string slangSource;
    std::vector<ParsedUniform> uniforms;
    std::vector<std::string> samplers;
    bool hasVertex = false;
    bool hasAlpha = false;
};

auto buildComputeSource(const std::string& matSource,
                        const std::vector<SceneShaderTexture>& textures,
                        const std::vector<SceneShaderFeature>& features) -> TransformedShader {
    TransformedShader res;
    std::istringstream iss(matSource);
    std::string line;
    std::string body;

    static const std::regex kFloatRe(R"(^\s*uniform\s+float\s+(\w+)\s*(?::\s*\w+)?\s*(?:=\s*([^;]+))?;)");
    static const std::regex kVec3Re(R"(^\s*uniform\s+vec3\s+(\w+)\s*(?::\s*\w+)?\s*(?:=\s*([^;]+))?;)");
    static const std::regex kVec4Re(R"(^\s*uniform\s+vec4\s+(\w+)\s*(?::\s*\w+)?\s*(?:=\s*([^;]+))?;)");
    static const std::regex kSamplerRe(R"(^\s*uniform\s+sampler2D\s+(\w+)\s*;)");
    static const std::regex kFeatureRe(R"(^\s*feature\s+(\w+)\s*=\s*(true|false)\s*;)");

    while (std::getline(iss, line)) {
        if (line.find("shader_type ") != std::string::npos || line.find("render_mode ") != std::string::npos) {
            continue;
        }
        std::smatch m;
        if (std::regex_search(line, m, kFeatureRe)) {
            const std::string fname = m[1].str();
            bool val = m[2].str() == "true";
            for (const SceneShaderFeature& f : features) {
                if (f.name == fname) {
                    val = f.value;
                    break;
                }
            }
            body += std::format("static const bool {} = {};\n", fname, val ? "true" : "false");
            continue;
        }
        if (std::regex_search(line, m, kSamplerRe)) {
            res.samplers.push_back(m[1].str());
            continue;
        }
        if (std::regex_search(line, m, kFloatRe)) {
            res.uniforms.push_back(ParsedUniform{.kind = "float", .name = m[1].str(), .initExpr = m[2].str(), .components = 1});
            continue;
        }
        if (std::regex_search(line, m, kVec3Re)) {
            res.uniforms.push_back(ParsedUniform{.kind = "vec3", .name = m[1].str(), .initExpr = m[2].str(), .components = 3});
            continue;
        }
        if (std::regex_search(line, m, kVec4Re)) {
            res.uniforms.push_back(ParsedUniform{.kind = "vec4", .name = m[1].str(), .initExpr = m[2].str(), .components = 4});
            continue;
        }
        if (line.find("void vertex(") != std::string::npos) {
            res.hasVertex = true;
        }
        if (line.find("void alpha(") != std::string::npos) {
            res.hasAlpha = true;
        }
        body += line + "\n";
    }

    (void)textures;
    std::string hdr;
    hdr += "typedef float2 vec2;\n";
    hdr += "typedef float3 vec3;\n";
    hdr += "typedef float4 vec4;\n";
    hdr += "float mix(float a, float b, float t) { return lerp(a, b, t); }\n";
    hdr += "float2 mix(float2 a, float2 b, float t) { return lerp(a, b, t); }\n";
    hdr += "float3 mix(float3 a, float3 b, float t) { return lerp(a, b, t); }\n";
    hdr += "float3 mix(float3 a, float3 b, float3 t) { return lerp(a, b, t); }\n";
    hdr += "float4 mix(float4 a, float4 b, float t) { return lerp(a, b, t); }\n\n";

    hdr += "struct PreviewParams {\n";
    hdr += "    float4 camPosTime;\n";
    hdr += "    float4 camRightMesh;\n";
    hdr += "    float4 camUpBlend;\n";
    hdr += "    float4 camFwdShade;\n";
    hdr += "    float4 lightGrid;\n";
    hdr += "    float4 twoSidedPad;\n";
    hdr += "    float4 pad6;\n";
    hdr += "    float4 pad7;\n";
    hdr += "    float4 data[64];\n";
    hdr += "};\n\n";

    hdr += "[[vk::binding(0, 0)]] RWTexture2D<float4> gOut;\n";
    hdr += "[[vk::binding(1, 0)]] ConstantBuffer<PreviewParams> gParams;\n";
    hdr += "[[vk::binding(2, 0)]] SamplerState gSamp;\n";
    for (uint32_t i = 0; i < GpuMaterialPreview::kMaxTextures; ++i) {
        hdr += std::format("[[vk::binding({}, 0)]] Texture2D<float4> gTex{};\n", 3U + i, i);
    }
    hdr += "\nstatic float TIME;\n";

    hdr += "struct Vertex { float3 world_pos; float3 local_pos; float3 normal; float2 uv; };\n";
    hdr += "struct Fragment { float3 world_pos; float3 normal; float3 geometric_normal; float3 view_dir; float2 uv; float2 uv_ddx; float2 uv_ddy; float pixel_world_size; };\n";
    hdr += "struct Alpha { float alpha; };\n";
    hdr += "struct Surface { float3 albedo; float3 normal; float roughness; float metalness; float specular_factor; float3 specular_color; float clearcoat; float clearcoat_roughness; float3 emission; float ambient_occlusion; float ior; float alpha; };\n\n";

    uint32_t floatCursor = 0;
    for (const ParsedUniform& u : res.uniforms) {
        const uint32_t vecIdx = floatCursor / 4U;
        const uint32_t lane = floatCursor % 4U;
        if (u.components == 1) {
            static constexpr char kSwiz[4] = {'x', 'y', 'z', 'w'};
            hdr += std::format("static float {} = gParams.data[{}].{};\n", u.name, vecIdx, kSwiz[lane]);
            floatCursor += 1U;
        } else if (u.components == 3) {
            const uint32_t v3 = (floatCursor + 3U) & ~3U;
            const uint32_t idx = v3 / 4U;
            hdr += std::format("static float3 {} = gParams.data[{}].xyz;\n", u.name, idx);
            floatCursor = v3 + 4U;
        } else {
            const uint32_t v4 = (floatCursor + 3U) & ~3U;
            const uint32_t idx = v4 / 4U;
            hdr += std::format("static float4 {} = gParams.data[{}];\n", u.name, idx);
            floatCursor = v4 + 4U;
        }
    }

    for (uint32_t i = 0; i < res.samplers.size() && i < GpuMaterialPreview::kMaxTextures; ++i) {
        hdr += std::format("static const uint {} = {}u;\n", res.samplers[i], i);
    }
    hdr += "float4 texture_lod(uint texIdx, float2 uv, float lod) {\n";
    hdr += "    switch (texIdx) {\n";
    for (uint32_t i = 0; i < GpuMaterialPreview::kMaxTextures; ++i) {
        hdr += std::format("        case {}u: return gTex{}.SampleLevel(gSamp, uv, lod);\n", i, i);
    }
    hdr += "        default: return float4(1.0, 1.0, 1.0, 1.0);\n";
    hdr += "    }\n";
    hdr += "}\n\n";

    hdr += body + "\n";

    hdr += "bool isSphere(float3 ro, float3 rd, out float tOut, out float3 nOut, out float2 uvOut) {\n";
    hdr += "    float r = 0.85;\n";
    hdr += "    float b = dot(ro, rd);\n";
    hdr += "    float c = dot(ro, ro) - r * r;\n";
    hdr += "    float disc = b * b - c;\n";
    hdr += "    if (disc < 0.0) { tOut = 0.0; nOut = float3(0,1,0); uvOut = float2(0,0); return false; }\n";
    hdr += "    float sd = sqrt(disc);\n";
    hdr += "    float t = -b - sd;\n";
    hdr += "    if (t < 0.0) t = -b + sd;\n";
    hdr += "    if (t < 0.0) { tOut = 0.0; nOut = float3(0,1,0); uvOut = float2(0,0); return false; }\n";
    hdr += "    tOut = t;\n";
    hdr += "    nOut = normalize(ro + rd * t);\n";
    hdr += "    uvOut = float2(0.5 + atan2(nOut.z, nOut.x) / 6.2831853, 0.5 - asin(clamp(nOut.y, -1.0, 1.0)) / 3.14159265);\n";
    hdr += "    return true;\n";
    hdr += "}\n";

    hdr += "bool isCube(float3 ro, float3 rd, out float tOut, out float3 nOut, out float2 uvOut) {\n";
    hdr += "    float3 invD = 1.0 / (abs(rd) > 1e-6 ? rd : float3(1e-6, 1e-6, 1e-6));\n";
    hdr += "    float3 t0 = (float3(-0.68, -0.68, -0.68) - ro) * invD;\n";
    hdr += "    float3 t1 = (float3(0.68, 0.68, 0.68) - ro) * invD;\n";
    hdr += "    float3 tminV = min(t0, t1);\n";
    hdr += "    float3 tmaxV = max(t0, t1);\n";
    hdr += "    float tmin = max(max(tminV.x, tminV.y), tminV.z);\n";
    hdr += "    float tmax = min(min(tmaxV.x, tmaxV.y), tmaxV.z);\n";
    hdr += "    if (tmax < max(tmin, 0.0)) { tOut = 0.0; nOut = float3(0,1,0); uvOut = float2(0,0); return false; }\n";
    hdr += "    float t = tmin >= 0.0 ? tmin : tmax;\n";
    hdr += "    tOut = t;\n";
    hdr += "    float3 p = ro + rd * t;\n";
    hdr += "    float3 ap = abs(p);\n";
    hdr += "    if (ap.x > ap.y && ap.x > ap.z) { nOut = float3(p.x > 0.0 ? 1.0 : -1.0, 0.0, 0.0); uvOut = (p.zy / 1.36) + 0.5; }\n";
    hdr += "    else if (ap.y > ap.z) { nOut = float3(0.0, p.y > 0.0 ? 1.0 : -1.0, 0.0); uvOut = (p.xz / 1.36) + 0.5; }\n";
    hdr += "    else { nOut = float3(0.0, 0.0, p.z > 0.0 ? 1.0 : -1.0); uvOut = (p.xy / 1.36) + 0.5; }\n";
    hdr += "    return true;\n";
    hdr += "}\n";

    hdr += "bool isPlane(float3 ro, float3 rd, out float tOut, out float3 nOut, out float2 uvOut) {\n";
    hdr += "    if (abs(rd.z) < 1e-5) { tOut = 0.0; nOut = float3(0,0,1); uvOut = float2(0,0); return false; }\n";
    hdr += "    float t = -ro.z / rd.z;\n";
    hdr += "    if (t < 0.0) { tOut = 0.0; nOut = float3(0,0,1); uvOut = float2(0,0); return false; }\n";
    hdr += "    float3 p = ro + rd * t;\n";
    hdr += "    if (abs(p.x) > 0.95 || abs(p.y) > 0.95) { tOut = 0.0; nOut = float3(0,0,1); uvOut = float2(0,0); return false; }\n";
    hdr += "    tOut = t; nOut = float3(0.0, 0.0, 1.0); uvOut = (p.xy / 1.9) + 0.5; return true;\n";
    hdr += "}\n";

    hdr += "float3 shadePreview(float3 N, float3 V, float3 L, Surface s) {\n";
    hdr += "    float3 albedo = clamp(s.albedo, 0.0, 1.0);\n";
    hdr += "    float metallic = clamp(s.metalness, 0.0, 1.0);\n";
    hdr += "    float rough = clamp(s.roughness, 0.04, 1.0);\n";
    hdr += "    float3 H = normalize(V + L);\n";
    hdr += "    float ndl = max(dot(N, L), 0.0);\n";
    hdr += "    float ndv = max(dot(N, V), 0.001);\n";
    hdr += "    float ndh = max(dot(N, H), 0.0);\n";
    hdr += "    float hdv = max(dot(H, V), 0.0);\n";
    hdr += "    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);\n";
    hdr += "    float3 F = F0 + (1.0 - F0) * pow(1.0 - hdv, 5.0);\n";
    hdr += "    float a = rough * rough; float a2 = a * a;\n";
    hdr += "    float denom = ndh * ndh * (a2 - 1.0) + 1.0;\n";
    hdr += "    float D = a2 / max(3.14159265 * denom * denom, 0.0001);\n";
    hdr += "    float k = (rough + 1.0) * (rough + 1.0) * 0.125;\n";
    hdr += "    float G = (ndv / (ndv * (1.0 - k) + k)) * (ndl / (ndl * (1.0 - k) + k));\n";
    hdr += "    float3 spec = (D * G * F) / max(4.0 * ndv * ndl, 0.001);\n";
    hdr += "    float3 kd = (1.0 - F) * (1.0 - metallic);\n";
    hdr += "    float3 diff = kd * albedo * 0.31830989;\n";
    hdr += "    float3 col = (diff + spec) * float3(2.8, 2.75, 2.65) * ndl;\n";
    hdr += "    float3 fillDir = normalize(float3(-0.7, -0.25, -0.5));\n";
    hdr += "    col += albedo * (1.0 - metallic) * 0.22 * max(dot(N, fillDir), 0.0) * float3(0.55, 0.72, 0.98);\n";
    hdr += "    float coat = clamp(s.clearcoat, 0.0, 1.0);\n";
    hdr += "    if (coat > 0.001) {\n";
    hdr += "        float cr = clamp(s.clearcoat_roughness, 0.04, 1.0);\n";
    hdr += "        float ca = cr * cr; float ca2 = ca * ca;\n";
    hdr += "        float cd = ndh * ndh * (ca2 - 1.0) + 1.0;\n";
    hdr += "        float cD = ca2 / max(3.14159265 * cd * cd, 0.0001);\n";
    hdr += "        float cF = 0.04 + 0.96 * pow(1.0 - hdv, 5.0);\n";
    hdr += "        col += float3(1.0, 1.0, 1.0) * cD * cF * coat * ndl * 0.45;\n";
    hdr += "    }\n";
    hdr += "    float ao = clamp(s.ambient_occlusion, 0.0, 1.0);\n";
    hdr += "    float hemi = 0.5 + 0.5 * N.y;\n";
    hdr += "    col += albedo * lerp(float3(0.10, 0.11, 0.14), float3(0.26, 0.28, 0.32), hemi) * ao * (1.0 - metallic * 0.65);\n";
    hdr += "    col += max(s.emission, 0.0);\n";
    hdr += "    return col;\n";
    hdr += "}\n";

    hdr += "float3 aces(float3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }\n";
    hdr += "float3 toSrgb(float3 c) { return pow(clamp(c, 0.0, 1.0), 1.0 / 2.2); }\n\n";

    hdr += "[numthreads(8, 8, 1)]\n";
    hdr += "void main(uint3 tid : SV_DispatchThreadID) {\n";
    hdr += "    if (tid.x >= 256u || tid.y >= 256u) return;\n";
    hdr += "    TIME = gParams.camPosTime.w;\n";
    hdr += "    float nx = 2.0 * (float(tid.x) + 0.5) / 256.0 - 1.0;\n";
    hdr += "    float ny = 1.0 - 2.0 * (float(tid.y) + 0.5) / 256.0;\n";
    hdr += "    float3 ro = gParams.camPosTime.xyz;\n";
    hdr += "    float3 rd = normalize(gParams.camFwdShade.xyz + gParams.camRightMesh.xyz * (nx * 0.55) + gParams.camUpBlend.xyz * (ny * 0.55));\n";
    hdr += "    float3 col = float3(0.085, 0.088, 0.095);\n";
    hdr += "    if (gParams.lightGrid.w > 0.5) {\n";
    hdr += "        uint cell = ((tid.x / 16u) + (tid.y / 16u)) & 1u;\n";
    hdr += "        float bg = cell == 0u ? 0.070 : 0.105;\n";
    hdr += "        col = float3(bg, bg, bg * 1.06);\n";
    hdr += "    }\n";
    hdr += "    float tHit = 0.0; float3 nHit = float3(0,1,0); float2 uvHit = float2(0,0); bool hit = false;\n";
    hdr += "    uint meshType = uint(gParams.camRightMesh.w + 0.5);\n";
    hdr += "    if (meshType == 0u) hit = isSphere(ro, rd, tHit, nHit, uvHit);\n";
    hdr += "    else if (meshType == 1u) hit = isCube(ro, rd, tHit, nHit, uvHit);\n";
    hdr += "    else hit = isPlane(ro, rd, tHit, nHit, uvHit);\n";
    hdr += "    if (hit) {\n";
    hdr += "        if (gParams.twoSidedPad.x > 0.5 && dot(nHit, -rd) < 0.0) nHit = -nHit;\n";
    hdr += "        float3 wp = ro + rd * tHit;\n";
    hdr += "        Vertex v;\n";
    hdr += "        v.world_pos = wp; v.local_pos = wp; v.normal = nHit; v.uv = uvHit;\n";
    if (res.hasVertex) {
        hdr += "        vertex(v);\n";
    }
    hdr += "        Fragment f;\n";
    hdr += "        f.world_pos = v.world_pos; f.normal = normalize(v.normal); f.geometric_normal = nHit; f.view_dir = -rd; f.uv = v.uv; f.uv_ddx = float2(0.002, 0.0); f.uv_ddy = float2(0.0, 0.002); f.pixel_world_size = 0.004;\n";
    hdr += "        Alpha a; a.alpha = 1.0;\n";
    if (res.hasAlpha) {
        hdr += "        alpha(a, f);\n";
    }
    hdr += "        uint blend = uint(gParams.camUpBlend.w + 0.5);\n";
    hdr += "        bool cut = (blend == 1u && a.alpha < 0.333);\n";
    if (res.hasAlpha) {
        hdr += "        cut = cut || (a.alpha < 0.5);\n";
    }
    hdr += "        if (!cut) {\n";
    hdr += "            Surface s;\n";
    hdr += "            s.albedo = float3(0.5, 0.5, 0.5); s.normal = f.normal; s.roughness = 0.5; s.metalness = 0.0;\n";
    hdr += "            s.specular_factor = 0.5; s.specular_color = float3(1.0, 1.0, 1.0); s.clearcoat = 0.0; s.clearcoat_roughness = 0.1;\n";
    hdr += "            s.emission = float3(0.0, 0.0, 0.0); s.ambient_occlusion = 1.0; s.ior = 1.5; s.alpha = 1.0;\n";
    hdr += "            surface(s, f);\n";
    hdr += "            uint shading = uint(gParams.camFwdShade.w + 0.5);\n";
    hdr += "            float3 shaded = shading == 1u ? (s.albedo + s.emission) : shadePreview(normalize(s.normal), -rd, normalize(gParams.lightGrid.xyz), s);\n";
    hdr += "            if (blend == 2u) col = lerp(col, shaded, clamp(s.alpha, 0.0, 1.0));\n";
    hdr += "            else if (blend == 3u) col = col + shaded * clamp(s.alpha, 0.0, 1.0);\n";
    hdr += "            else col = shaded;\n";
    hdr += "        }\n";
    hdr += "    }\n";
    hdr += "    gOut[tid.xy] = float4(toSrgb(aces(col)), 1.0);\n";
    hdr += "}\n";

    res.slangSource = std::move(hdr);
    return res;
}

}

GpuMaterialPreview::~GpuMaterialPreview() {
    destroy();
}

auto GpuMaterialPreview::findSlangc() const -> std::filesystem::path {
#ifdef SLANGC_EXE
    if (std::filesystem::exists(SLANGC_EXE)) {
        return SLANGC_EXE;
    }
#endif
    std::error_code ec;
    const std::filesystem::path toolsDir = "build/_tools";
    if (std::filesystem::is_directory(toolsDir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(toolsDir, ec)) {
            const auto candidate = entry.path() / "bin" / "slangc";
            if (std::filesystem::exists(candidate, ec)) {
                return candidate;
            }
        }
    }
    return "slangc";
}

auto GpuMaterialPreview::init(Runtime& runtime) -> bool {
    if (initialized_) {
        return true;
    }
    auto& vk = gfx::vulkanImpl(runtime.context());
    device_ = vk.device.get();
    queueFamily_ = vk.queueFamily;
    const VkPhysicalDevice phys = vk.phys;
    if (!gVk.load(vk.instance.get(), device_)) {
        return false;
    }

    VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                     .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                     .queueFamilyIndex = queueFamily_};
    if (gVk.createCommandPool(device_, &poolInfo, nullptr, &cmdPool_) != VK_SUCCESS) {
        return false;
    }
    VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (gVk.createFence(device_, &fenceInfo, nullptr, &fence_) != VK_SUCCESS) {
        return false;
    }

    VkImageCreateInfo imgInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {kSize, kSize, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (gVk.createImage(device_, &imgInfo, nullptr, &image_) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements memReq{};
    gVk.getImageMemoryRequirements(device_, image_, &memReq);
    VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memReq.size,
        .memoryTypeIndex = findMemoryType(phys, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    if (gVk.allocateMemory(device_, &allocInfo, nullptr, &imageMem_) != VK_SUCCESS) {
        return false;
    }
    gVk.bindImageMemory(device_, image_, imageMem_, 0);

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image_,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    if (gVk.createImageView(device_, &viewInfo, nullptr, &imageView_) != VK_SUCCESS) {
        return false;
    }

    VkSamplerCreateInfo sampInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
    };
    if (gVk.createSampler(device_, &sampInfo, nullptr, &sampler_) != VK_SUCCESS) {
        return false;
    }

    VkBufferCreateInfo bufInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = kTotalUboFloats * sizeof(float),
        .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (gVk.createBuffer(device_, &bufInfo, nullptr, &ubo_) != VK_SUCCESS) {
        return false;
    }
    gVk.getBufferMemoryRequirements(device_, ubo_, &memReq);
    VkMemoryAllocateInfo bufAlloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memReq.size,
        .memoryTypeIndex = findMemoryType(phys, memReq.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    if (gVk.allocateMemory(device_, &bufAlloc, nullptr, &uboMem_) != VK_SUCCESS) {
        return false;
    }
    gVk.bindBufferMemory(device_, ubo_, uboMem_, 0);
    gVk.mapMemory(device_, uboMem_, 0, VK_WHOLE_SIZE, 0, &uboMapped_);
    std::memset(uboMapped_, 0, kTotalUboFloats * sizeof(float));

    VkImageCreateInfo fbInfo = imgInfo;
    fbInfo.extent = {1, 1, 1};
    fbInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    gVk.createImage(device_, &fbInfo, nullptr, &fallbackImage_);
    gVk.getImageMemoryRequirements(device_, fallbackImage_, &memReq);
    VkMemoryAllocateInfo fbAlloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memReq.size,
        .memoryTypeIndex = findMemoryType(phys, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    gVk.allocateMemory(device_, &fbAlloc, nullptr, &fallbackMem_);
    gVk.bindImageMemory(device_, fallbackImage_, fallbackMem_, 0);
    VkImageViewCreateInfo fbView = viewInfo;
    fbView.image = fallbackImage_;
    gVk.createImageView(device_, &fbView, nullptr, &fallbackView_);

    std::array<VkDescriptorSetLayoutBinding, 3 + kMaxTextures> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (uint32_t i = 0; i < kMaxTextures; ++i) {
        bindings[3 + i] = {3 + i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo setLayoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(bindings.size()),
        .pBindings = bindings.data(),
    };
    if (gVk.createDescriptorSetLayout(device_, &setLayoutInfo, nullptr, &setLayout_) != VK_SUCCESS) {
        return false;
    }

    std::array<VkDescriptorPoolSize, 4> poolSizes{{
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 1},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kMaxTextures},
    }};
    VkDescriptorPoolCreateInfo dpInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = static_cast<uint32_t>(poolSizes.size()),
        .pPoolSizes = poolSizes.data(),
    };
    if (gVk.createDescriptorPool(device_, &dpInfo, nullptr, &descPool_) != VK_SUCCESS) {
        return false;
    }
    VkDescriptorSetAllocateInfo dsAlloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descPool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    if (gVk.allocateDescriptorSets(device_, &dsAlloc, &descSet_) != VK_SUCCESS) {
        return false;
    }

    VkPipelineLayoutCreateInfo plInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &setLayout_,
    };
    if (gVk.createPipelineLayout(device_, &plInfo, nullptr, &pipeLayout_) != VK_SUCCESS) {
        return false;
    }

    VkCommandBufferAllocateInfo cbAlloc{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = cmdPool_,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cb = VK_NULL_HANDLE;
    gVk.allocateCommandBuffers(device_, &cbAlloc, &cb);
    VkCommandBufferBeginInfo beg{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                 .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    gVk.beginCommandBuffer(cb, &beg);
    VkImageMemoryBarrier fbBar{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .image = fallbackImage_,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    gVk.cmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &fbBar);
    VkClearColorValue white{{1.0F, 1.0F, 1.0F, 1.0F}};
    VkImageSubresourceRange rng{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    gVk.cmdClearColorImage(cb, fallbackImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &rng);
    fbBar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    fbBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    fbBar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    fbBar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    gVk.cmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &fbBar);
    gVk.endCommandBuffer(cb);
    VkSubmitInfo sub{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
    gVk.resetFences(device_, 1, &fence_);
    gVk.queueSubmit(vk.queue, 1, &sub, fence_);
    gVk.waitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
    gVk.freeCommandBuffers(device_, cmdPool_, 1, &cb);

    imguiDescriptor_ = ImGui_ImplVulkan_AddTexture(imageView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    initialized_ = true;
    return true;
}

void GpuMaterialPreview::destroyPipeline() {
    if (device_ == nullptr) {
        return;
    }
    if (pipeline_ != nullptr) {
        gVk.deviceWaitIdle(device_);
        gVk.destroyPipeline(device_, pipeline_, nullptr);
        pipeline_ = nullptr;
    }
}

void GpuMaterialPreview::destroyTextures() {
    if (device_ == nullptr) {
        return;
    }
    gVk.deviceWaitIdle(device_);
    for (uint32_t i = 0; i < kMaxTextures; ++i) {
        if (texViews_[i] != nullptr) {
            gVk.destroyImageView(device_, texViews_[i], nullptr);
            texViews_[i] = nullptr;
        }
        if (texImages_[i] != nullptr) {
            gVk.destroyImage(device_, texImages_[i], nullptr);
            texImages_[i] = nullptr;
        }
        if (texMems_[i] != nullptr) {
            gVk.freeMemory(device_, texMems_[i], nullptr);
            texMems_[i] = nullptr;
        }
    }
}

void GpuMaterialPreview::destroy() {
    if (!initialized_ || device_ == nullptr) {
        return;
    }
    gVk.deviceWaitIdle(device_);
    if (imguiDescriptor_ != nullptr) {
        ImGui_ImplVulkan_RemoveTexture(static_cast<VkDescriptorSet>(imguiDescriptor_));
        imguiDescriptor_ = nullptr;
    }
    destroyPipeline();
    destroyTextures();
    if (fallbackView_ != nullptr) gVk.destroyImageView(device_, fallbackView_, nullptr);
    if (fallbackImage_ != nullptr) gVk.destroyImage(device_, fallbackImage_, nullptr);
    if (fallbackMem_ != nullptr) gVk.freeMemory(device_, fallbackMem_, nullptr);
    if (pipeLayout_ != nullptr) gVk.destroyPipelineLayout(device_, pipeLayout_, nullptr);
    if (descPool_ != nullptr) gVk.destroyDescriptorPool(device_, descPool_, nullptr);
    if (setLayout_ != nullptr) gVk.destroyDescriptorSetLayout(device_, setLayout_, nullptr);
    if (uboMapped_ != nullptr) {
        gVk.unmapMemory(device_, uboMem_);
        uboMapped_ = nullptr;
    }
    if (ubo_ != nullptr) gVk.destroyBuffer(device_, ubo_, nullptr);
    if (uboMem_ != nullptr) gVk.freeMemory(device_, uboMem_, nullptr);
    if (sampler_ != nullptr) gVk.destroySampler(device_, sampler_, nullptr);
    if (imageView_ != nullptr) gVk.destroyImageView(device_, imageView_, nullptr);
    if (image_ != nullptr) gVk.destroyImage(device_, image_, nullptr);
    if (imageMem_ != nullptr) gVk.freeMemory(device_, imageMem_, nullptr);
    if (fence_ != nullptr) gVk.destroyFence(device_, fence_, nullptr);
    if (cmdPool_ != nullptr) gVk.destroyCommandPool(device_, cmdPool_, nullptr);
    fallbackView_ = nullptr;
    fallbackImage_ = nullptr;
    fallbackMem_ = nullptr;
    pipeLayout_ = nullptr;
    descPool_ = nullptr;
    setLayout_ = nullptr;
    ubo_ = nullptr;
    uboMem_ = nullptr;
    sampler_ = nullptr;
    imageView_ = nullptr;
    image_ = nullptr;
    imageMem_ = nullptr;
    fence_ = nullptr;
    cmdPool_ = nullptr;
    device_ = nullptr;
    initialized_ = false;
}

auto GpuMaterialPreview::uploadTexture2D(Runtime& runtime, const std::string& path, const bool srgb, const uint32_t slot) -> bool {
    if (slot >= kMaxTextures || path.empty()) {
        return false;
    }
    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc* pixels = stbi_load(path.c_str(), &w, &h, &comp, 4);
    if (pixels == nullptr || w <= 0 || h <= 0) {
        if (pixels != nullptr) {
            stbi_image_free(pixels);
        }
        return false;
    }
    auto& vk = gfx::vulkanImpl(runtime.context());
    const VkPhysicalDevice phys = vk.phys;
    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(w) * static_cast<VkDeviceSize>(h) * 4U;

    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    VkBufferCreateInfo sbInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = byteSize,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    gVk.createBuffer(device_, &sbInfo, nullptr, &staging);
    VkMemoryRequirements memReq{};
    gVk.getBufferMemoryRequirements(device_, staging, &memReq);
    VkMemoryAllocateInfo sbAlloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memReq.size,
        .memoryTypeIndex = findMemoryType(phys, memReq.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    gVk.allocateMemory(device_, &sbAlloc, nullptr, &stagingMem);
    gVk.bindBufferMemory(device_, staging, stagingMem, 0);
    void* dst = nullptr;
    gVk.mapMemory(device_, stagingMem, 0, byteSize, 0, &dst);
    std::memcpy(dst, pixels, static_cast<size_t>(byteSize));
    gVk.unmapMemory(device_, stagingMem);
    stbi_image_free(pixels);

    const VkFormat fmt = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    VkImageCreateInfo imgInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt,
        .extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    gVk.createImage(device_, &imgInfo, nullptr, &texImages_[slot]);
    gVk.getImageMemoryRequirements(device_, texImages_[slot], &memReq);
    VkMemoryAllocateInfo imAlloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memReq.size,
        .memoryTypeIndex = findMemoryType(phys, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    gVk.allocateMemory(device_, &imAlloc, nullptr, &texMems_[slot]);
    gVk.bindImageMemory(device_, texImages_[slot], texMems_[slot], 0);

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = texImages_[slot],
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = fmt,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    gVk.createImageView(device_, &viewInfo, nullptr, &texViews_[slot]);

    VkCommandBufferAllocateInfo cbAlloc{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = cmdPool_,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cb = VK_NULL_HANDLE;
    gVk.allocateCommandBuffers(device_, &cbAlloc, &cb);
    VkCommandBufferBeginInfo beg{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                 .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    gVk.beginCommandBuffer(cb, &beg);
    VkImageMemoryBarrier bar{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .image = texImages_[slot],
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    gVk.cmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &bar);
    VkBufferImageCopy region{
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1},
    };
    gVk.cmdCopyBufferToImage(cb, staging, texImages_[slot], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    bar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    gVk.cmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &bar);
    gVk.endCommandBuffer(cb);

    VkSubmitInfo sub{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
    gVk.resetFences(device_, 1, &fence_);
    gVk.queueSubmit(vk.queue, 1, &sub, fence_);
    gVk.waitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
    gVk.freeCommandBuffers(device_, cmdPool_, 1, &cb);
    gVk.destroyBuffer(device_, staging, nullptr);
    gVk.freeMemory(device_, stagingMem, nullptr);
    return true;
}

auto GpuMaterialPreview::compile(Runtime& runtime, const materials::CompiledVariant& variant) -> std::string {
    if (!initialized_ && !init(runtime)) {
        lastError_ = "GPU preview init failed";
        return lastError_;
    }
    const TransformedShader tx = buildComputeSource(variant.source, variant.textures, variant.features);
    const uint64_t h = hashBytes(tx.slangSource);
    if (h == activeHash_ && pipeline_ != nullptr) {
        lastError_.clear();
        return {};
    }

    std::error_code ec;
    const auto dir = std::filesystem::temp_directory_path(ec) / "onora_materials";
    std::filesystem::create_directories(dir, ec);
    const auto srcPath = dir / std::format("gpu_preview_{:016x}.slang", h);
    const auto spvPath = dir / std::format("gpu_preview_{:016x}.spv", h);
    const auto logPath = dir / std::format("gpu_preview_{:016x}.log", h);

    if (!std::filesystem::exists(spvPath, ec)) {
        std::ofstream out(srcPath, std::ios::binary | std::ios::trunc);
        out << tx.slangSource;
        out.close();
        const std::filesystem::path slangc = findSlangc();
        const std::string cmd = std::format("\"{}\" \"{}\" -target spirv -profile spirv_1_6 -entry main -stage compute -o \"{}\" > \"{}\" 2>&1",
                                            slangc.string(), srcPath.string(), spvPath.string(), logPath.string());
        const int rc = std::system(cmd.c_str());
        if (rc != 0) {
            std::ifstream logIn(logPath);
            std::string logText((std::istreambuf_iterator<char>(logIn)), std::istreambuf_iterator<char>());
            lastError_ = logText.empty() ? "slangc preview compile failed" : logText;
            destroyPipeline();
            activeHash_ = 0;
            return lastError_;
        }
    }

    const std::vector<uint8_t> spv = readFileBytes(spvPath);
    if (spv.empty() || (spv.size() % 4U) != 0U) {
        lastError_ = "GPU preview SPIR-V missing or corrupt";
        return lastError_;
    }

    destroyPipeline();
    VkShaderModule mod = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo modInfo{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = spv.size(),
        .pCode = reinterpret_cast<const uint32_t*>(spv.data()),
    };
    if (gVk.createShaderModule(device_, &modInfo, nullptr, &mod) != VK_SUCCESS) {
        lastError_ = "gVk.createShaderModule failed for GPU preview";
        return lastError_;
    }

    VkComputePipelineCreateInfo pipeInfo{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = mod,
            .pName = "main",
        },
        .layout = pipeLayout_,
    };
    const VkResult res = gVk.createComputePipelines(device_, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &pipeline_);
    gVk.destroyShaderModule(device_, mod, nullptr);
    if (res != VK_SUCCESS) {
        lastError_ = "gVk.createComputePipelines failed for GPU preview";
        return lastError_;
    }

    destroyTextures();
    for (uint32_t i = 0; i < tx.samplers.size() && i < kMaxTextures; ++i) {
        for (const SceneShaderTexture& tex : variant.textures) {
            if (tex.uniform == tx.samplers[i]) {
                (void)uploadTexture2D(runtime, tex.path, tex.srgb, i);
                break;
            }
        }
    }

    VkDescriptorImageInfo outInfo{.imageView = imageView_, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo bufInfo{.buffer = ubo_, .offset = 0, .range = kTotalUboFloats * sizeof(float)};
    VkDescriptorImageInfo sampInfo{.sampler = sampler_};
    std::array<VkDescriptorImageInfo, kMaxTextures> texInfos{};
    for (uint32_t i = 0; i < kMaxTextures; ++i) {
        texInfos[i] = {.imageView = texViews_[i] != nullptr ? texViews_[i] : fallbackView_,
                       .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }
    std::array<VkWriteDescriptorSet, 3 + kMaxTextures> writes{};
    writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet_, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outInfo, nullptr, nullptr};
    writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet_, 1, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bufInfo, nullptr};
    writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet_, 2, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &sampInfo, nullptr, nullptr};
    for (uint32_t i = 0; i < kMaxTextures; ++i) {
        writes[3 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet_, 3 + i, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &texInfos[i], nullptr, nullptr};
    }
    gVk.updateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

    paramSlots_.clear();
    uint32_t cursor = 0;
    for (const ParsedUniform& u : tx.uniforms) {
        if (u.components == 1) {
            paramSlots_.push_back(ParamSlot{.name = u.name, .floatOffset = cursor, .components = 1});
            cursor += 1U;
        } else {
            cursor = (cursor + 3U) & ~3U;
            paramSlots_.push_back(ParamSlot{.name = u.name, .floatOffset = cursor, .components = u.components});
            cursor += 4U;
        }
    }

    activeHash_ = h;
    lastError_.clear();
    return {};
}

auto GpuMaterialPreview::render(Runtime& runtime, const GpuPreviewFrame& frame, const std::vector<SceneShaderParam>& params) -> bool {
    if (!initialized_ || pipeline_ == nullptr) {
        return false;
    }
    std::array<float, kTotalUboFloats> data{};
    data[0] = frame.camPos.x; data[1] = frame.camPos.y; data[2] = frame.camPos.z; data[3] = frame.time;
    data[4] = frame.camRight.x; data[5] = frame.camRight.y; data[6] = frame.camRight.z; data[7] = static_cast<float>(frame.meshType);
    data[8] = frame.camUp.x; data[9] = frame.camUp.y; data[10] = frame.camUp.z; data[11] = static_cast<float>(frame.blendMode);
    data[12] = frame.camFwd.x; data[13] = frame.camFwd.y; data[14] = frame.camFwd.z; data[15] = static_cast<float>(frame.shadingModel);
    data[16] = frame.keyLightDir.x; data[17] = frame.keyLightDir.y; data[18] = frame.keyLightDir.z; data[19] = static_cast<float>(frame.showGrid);
    data[20] = static_cast<float>(frame.twoSided);

    for (const ParamSlot& slot : paramSlots_) {
        for (const SceneShaderParam& p : params) {
            if (p.name != slot.name) {
                continue;
            }
            const uint32_t base = kFrameFloatCount + slot.floatOffset;
            for (uint32_t c = 0; c < slot.components && c < p.values.size() && (base + c) < kTotalUboFloats; ++c) {
                data[base + c] = p.values[c];
            }
            break;
        }
    }
    std::memcpy(uboMapped_, data.data(), data.size() * sizeof(float));

    auto& vk = gfx::vulkanImpl(runtime.context());
    VkCommandBufferAllocateInfo cbAlloc{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = cmdPool_,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cb = VK_NULL_HANDLE;
    gVk.allocateCommandBuffers(device_, &cbAlloc, &cb);
    VkCommandBufferBeginInfo beg{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                 .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    gVk.beginCommandBuffer(cb, &beg);

    VkImageMemoryBarrier toGen{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = imageInShaderRead_ ? static_cast<VkAccessFlags>(VK_ACCESS_SHADER_READ_BIT) : 0U,
        .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .oldLayout = imageInShaderRead_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .image = image_,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    gVk.cmdPipelineBarrier(cb,
                         imageInShaderRead_ ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGen);

    gVk.cmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    gVk.cmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeLayout_, 0, 1, &descSet_, 0, nullptr);
    gVk.cmdDispatch(cb, (kSize + 7U) / 8U, (kSize + 7U) / 8U, 1U);

    VkImageMemoryBarrier toRead{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
        .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .image = image_,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    gVk.cmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toRead);
    gVk.endCommandBuffer(cb);

    VkSubmitInfo sub{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
    gVk.resetFences(device_, 1, &fence_);
    gVk.queueSubmit(vk.queue, 1, &sub, fence_);
    gVk.waitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
    gVk.freeCommandBuffers(device_, cmdPool_, 1, &cb);
    imageInShaderRead_ = true;
    return true;
}

}
