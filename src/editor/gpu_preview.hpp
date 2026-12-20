#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "runtime/materials/compiler.hpp"
#include "runtime/runtime.hpp"

struct VkDescriptorSetLayout_T;
struct VkDescriptorPool_T;
struct VkDescriptorSet_T;
struct VkPipelineLayout_T;
struct VkPipeline_T;
struct VkImage_T;
struct VkImageView_T;
struct VkSampler_T;
struct VkBuffer_T;
struct VkDeviceMemory_T;
struct VkCommandPool_T;
struct VkFence_T;
struct VkDevice_T;

namespace onora::editor {

struct GpuPreviewFrame {
    glm::vec3 camPos{0.0F, 0.35F, 2.35F};
    glm::vec3 camRight{1.0F, 0.0F, 0.0F};
    glm::vec3 camUp{0.0F, 1.0F, 0.0F};
    glm::vec3 camFwd{0.0F, 0.0F, -1.0F};
    glm::vec3 keyLightDir{0.577F, 0.577F, 0.577F};
    float time = 0.0F;
    uint32_t meshType = 0;
    uint32_t blendMode = 0;
    uint32_t shadingModel = 0;
    uint32_t twoSided = 0;
    uint32_t showGrid = 1;
};

class GpuMaterialPreview {
   public:
    GpuMaterialPreview() = default;
    ~GpuMaterialPreview();
    GpuMaterialPreview(const GpuMaterialPreview&) = delete;
    auto operator=(const GpuMaterialPreview&) -> GpuMaterialPreview& = delete;

    auto init(Runtime& runtime) -> bool;
    void destroy();

    auto compile(Runtime& runtime, const materials::CompiledVariant& variant) -> std::string;
    auto render(Runtime& runtime, const GpuPreviewFrame& frame, const std::vector<SceneShaderParam>& params) -> bool;

    [[nodiscard]] auto ready() const -> bool { return initialized_ && pipeline_ != nullptr; }
    [[nodiscard]] auto hasError() const -> bool { return !lastError_.empty(); }
    [[nodiscard]] auto lastError() const -> const std::string& { return lastError_; }
    [[nodiscard]] auto descriptor() const -> void* { return imguiDescriptor_; }
    [[nodiscard]] auto size() const -> uint32_t { return kSize; }

    static constexpr uint32_t kSize = 256U;
    static constexpr uint32_t kMaxTextures = 8U;

   private:
    struct ParamSlot {
        std::string name;
        uint32_t floatOffset = 0;
        uint32_t components = 0;
    };

    void destroyPipeline();
    void destroyTextures();
    auto findSlangc() const -> std::filesystem::path;
    auto uploadTexture2D(Runtime& runtime, const std::string& path, bool srgb, uint32_t slot) -> bool;

    bool initialized_ = false;
    VkDevice_T* device_ = nullptr;
    uint32_t queueFamily_ = 0;
    VkCommandPool_T* cmdPool_ = nullptr;
    VkFence_T* fence_ = nullptr;

    VkImage_T* image_ = nullptr;
    VkDeviceMemory_T* imageMem_ = nullptr;
    VkImageView_T* imageView_ = nullptr;
    VkSampler_T* sampler_ = nullptr;
    void* imguiDescriptor_ = nullptr;
    bool imageInShaderRead_ = false;

    VkBuffer_T* ubo_ = nullptr;
    VkDeviceMemory_T* uboMem_ = nullptr;
    void* uboMapped_ = nullptr;

    VkDescriptorSetLayout_T* setLayout_ = nullptr;
    VkDescriptorPool_T* descPool_ = nullptr;
    VkDescriptorSet_T* descSet_ = nullptr;
    VkPipelineLayout_T* pipeLayout_ = nullptr;
    VkPipeline_T* pipeline_ = nullptr;

    VkImage_T* texImages_[kMaxTextures]{};
    VkDeviceMemory_T* texMems_[kMaxTextures]{};
    VkImageView_T* texViews_[kMaxTextures]{};
    VkImage_T* fallbackImage_ = nullptr;
    VkDeviceMemory_T* fallbackMem_ = nullptr;
    VkImageView_T* fallbackView_ = nullptr;

    uint64_t activeHash_ = 0;
    std::vector<ParamSlot> paramSlots_;
    std::string lastError_;
};

}
