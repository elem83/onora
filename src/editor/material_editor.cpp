#include "editor/material_editor.hpp"
#include "editor/editor_theme.hpp"
#include "editor/gpu_preview.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <blutmond.hpp>
#include <glm/glm.hpp>
#include <imgui.h>
#include <imgui_node_editor.h>
#include <stb_image.h>

#ifdef BLUTMOND_BACKEND_VULKAN
#include "gfx/backend/vulkan/context_vulkan.hpp"
#include "gfx/backend/vulkan/mapping.hpp"
#include <imgui_impl_vulkan.h>
#endif

#include "runtime/materials/expressions.hpp"
#include "runtime/materials/serialization.hpp"
#include "runtime/runtime.hpp"

namespace ed = ax::NodeEditor;

namespace onora::editor {

namespace {

constexpr const char* kMaterialEditorTitle = "MATERIAL EDITOR";
constexpr uint64_t kPinStride = 256ULL;
constexpr uint64_t kOutputPinOffset = 128ULL;
constexpr uint64_t kNodeIdBase = 1ULL;
constexpr uint64_t kPinIdBase = 100000ULL;
constexpr uint64_t kLinkIdBase = 100000000ULL;
constexpr uint32_t kPreviewSize = 256U;
constexpr uint32_t kThumbSize = 96U;
constexpr float kPi = 3.14159265359F;

auto makeNodeId(const uint64_t guid) -> ed::NodeId {
    return ed::NodeId{kNodeIdBase + guid};
}

auto decodeNodeGuid(const ed::NodeId id) -> uint64_t {
    const uintptr_t raw = id.Get();
    return raw >= kNodeIdBase ? static_cast<uint64_t>(raw - kNodeIdBase) : 0ULL;
}

auto makeInputPinId(const uint64_t guid, const size_t pinIndex) -> ed::PinId {
    return ed::PinId{kPinIdBase + guid * kPinStride + static_cast<uint64_t>(pinIndex)};
}

auto makeOutputPinId(const uint64_t guid, const size_t pinIndex) -> ed::PinId {
    return ed::PinId{kPinIdBase + guid * kPinStride + kOutputPinOffset + static_cast<uint64_t>(pinIndex)};
}

auto makeLinkId(const size_t edgeIndex) -> ed::LinkId {
    return ed::LinkId{kLinkIdBase + static_cast<uint64_t>(edgeIndex)};
}

auto pinColor(const materials::PinType type) -> ImVec4 {
    switch (type) {
        case materials::PinType::Float: return ImVec4{0.58F, 0.84F, 0.56F, 1.0F};
        case materials::PinType::Float2: return ImVec4{0.48F, 0.80F, 0.96F, 1.0F};
        case materials::PinType::Float3: return ImVec4{0.96F, 0.82F, 0.34F, 1.0F};
        case materials::PinType::Float4: return ImVec4{0.94F, 0.56F, 0.84F, 1.0F};
        case materials::PinType::Texture2D: return ImVec4{0.36F, 0.68F, 0.98F, 1.0F};
        case materials::PinType::TextureCube: return ImVec4{0.74F, 0.52F, 0.98F, 1.0F};
    }
    return ImVec4{0.8F, 0.8F, 0.8F, 1.0F};
}

auto exprHeaderColor(const uint32_t abgr) -> ImVec4 {
    const float r = static_cast<float>(abgr & 0xFFU) / 255.0F;
    const float g = static_cast<float>((abgr >> 8U) & 0xFFU) / 255.0F;
    const float b = static_cast<float>((abgr >> 16U) & 0xFFU) / 255.0F;
    return ImVec4{r, g, b, 0.95F};
}

auto toLower(std::string_view s) -> std::string {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

auto pinsCompatible(const materials::PinType fromType, const materials::PinType toType) -> bool {
    if (materials::isTexturePin(fromType) || materials::isTexturePin(toType)) {
        return fromType == toType;
    }
    return true;
}

auto srgbToLinear(const float s) -> float {
    return s <= 0.04045F ? s / 12.92F : std::pow((s + 0.055F) / 1.055F, 2.4F);
}

auto linearToSrgb(const float c) -> uint8_t {
    const float cl = std::clamp(c, 0.0F, 1.0F);
    const float s = cl <= 0.0031308F ? cl * 12.92F : 1.055F * std::pow(cl, 1.0F / 2.4F) - 0.055F;
    return static_cast<uint8_t>(std::clamp(s * 255.0F + 0.5F, 0.0F, 255.0F));
}

void drawPinSocket(const ImVec4 color, const bool connected) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float r = 4.5F;
    const ImVec2 center{pos.x + r + 1.0F, pos.y + ImGui::GetTextLineHeight() * 0.5F};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
    if (connected) {
        dl->AddCircleFilled(center, r, col, 12);
    } else {
        dl->AddCircleFilled(center, r, IM_COL32(12, 12, 13, 255), 12);
        dl->AddCircle(center, r, col, 12, 1.7F);
    }
    ImGui::Dummy(ImVec2{r * 2.0F + 3.0F, ImGui::GetTextLineHeight()});
}

struct ResolvedPin {
    uint64_t guid = 0;
    std::string name;
    materials::PinType type = materials::PinType::Float;
    bool isOutput = false;
};

auto resolvePinId(const materials::MaterialGraph& graph, const ed::PinId id, ResolvedPin& out) -> bool {
    const uintptr_t raw = id.Get();
    if (raw < kPinIdBase) {
        return false;
    }
    const uint64_t rel = static_cast<uint64_t>(raw - kPinIdBase);
    const uint64_t guid = rel / kPinStride;
    const uint64_t slot = rel % kPinStride;
    const bool isOutput = slot >= kOutputPinOffset;
    const size_t pinIndex = static_cast<size_t>(isOutput ? slot - kOutputPinOffset : slot);

    const materials::ExprDesc* desc = nullptr;
    if (guid == materials::kMainNodeGuid) {
        desc = materials::expressionDesc(materials::kMainNodeType);
    } else {
        for (const materials::GraphNode& node : graph.nodes) {
            if (node.guid == guid) {
                desc = materials::expressionDesc(node.typeId);
                break;
            }
        }
    }
    if (desc == nullptr) {
        return false;
    }
    const auto& pins = isOutput ? desc->outputs : desc->inputs;
    if (pinIndex >= pins.size()) {
        return false;
    }
    out.guid = guid;
    out.name = pins[pinIndex].name;
    out.type = pins[pinIndex].type;
    out.isOutput = isOutput;
    return true;
}

auto findPinIndex(const std::vector<materials::PinDesc>& pins, const std::string_view name) -> int {
    for (size_t i = 0; i < pins.size(); ++i) {
        if (pins[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

auto defaultComponentCount(const std::string_view typeId) -> int {
    if (typeId == "Constant" || typeId == "ScalarParameter" || typeId == "Time") {
        return 1;
    }
    if (typeId == "Constant2Vector") {
        return 2;
    }
    if (typeId == "Constant3Vector" || typeId == "VectorParameter" || typeId == "Vector3Parameter") {
        return 3;
    }
    if (typeId == "Constant4Vector") {
        return 4;
    }
    return 0;
}

auto copyToBuf(char* buf, const size_t bufSize, const std::string_view value) -> void {
    if (bufSize == 0) {
        return;
    }
    const size_t n = std::min(bufSize - 1, value.size());
    std::memcpy(buf, value.data(), n);
    buf[n] = '\0';
}

auto mainPinDefaultValues(const std::string_view pin) -> std::vector<float> {
    if (pin == "BaseColor" || pin == "EmissiveColor" || pin == "Normal" || pin == "Tangent" ||
        pin == "WorldPositionOffset") {
        return {0.0F, 0.0F, 0.0F};
    }
    return {0.0F};
}

auto findInstanceParam(SceneMaterialInstance& instance, const std::string_view name) -> SceneShaderParam* {
    for (SceneShaderParam& p : instance.params) {
        if (p.name == name) {
            return &p;
        }
    }
    return nullptr;
}

auto findInstanceFeature(SceneMaterialInstance& instance, const std::string_view name) -> SceneShaderFeature* {
    for (SceneShaderFeature& f : instance.features) {
        if (f.name == name) {
            return &f;
        }
    }
    return nullptr;
}

auto findInstanceTexture(SceneMaterialInstance& instance, const std::string_view name) -> SceneShaderTexture* {
    for (SceneShaderTexture& t : instance.textures) {
        if (t.uniform == name) {
            return &t;
        }
    }
    return nullptr;
}

struct CachedTexture {
    int width = 0;
    int height = 0;
    bool valid = false;
    bool gpuAttempted = false;
    std::vector<uint8_t> rgba;
    blutmond::Image thumbImage{};
#ifdef BLUTMOND_BACKEND_VULKAN
    VkDescriptorSet thumbDescriptor = VK_NULL_HANDLE;
#endif

    auto sample(const glm::vec2 uv, const bool srgb) const -> glm::vec4 {
        if (!valid || width <= 0 || height <= 0 || rgba.empty()) {
            return glm::vec4{1.0F, 0.0F, 1.0F, 1.0F};
        }
        float u = std::fmod(uv.x, 1.0F);
        float v = std::fmod(uv.y, 1.0F);
        if (u < 0.0F) {
            u += 1.0F;
        }
        if (v < 0.0F) {
            v += 1.0F;
        }
        const float fx = u * static_cast<float>(width - 1);
        const float fy = (1.0F - v) * static_cast<float>(height - 1);
        const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, width - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, height - 1);
        const int x1 = std::min(x0 + 1, width - 1);
        const int y1 = std::min(y0 + 1, height - 1);
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);

        auto fetch = [&](const int px, const int py) -> glm::vec4 {
            const size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)) * 4U;
            float r = static_cast<float>(rgba[idx + 0]) / 255.0F;
            float g = static_cast<float>(rgba[idx + 1]) / 255.0F;
            float b = static_cast<float>(rgba[idx + 2]) / 255.0F;
            const float a = static_cast<float>(rgba[idx + 3]) / 255.0F;
            if (srgb) {
                r = srgbToLinear(r);
                g = srgbToLinear(g);
                b = srgbToLinear(b);
            }
            return glm::vec4{r, g, b, a};
        };

        const glm::vec4 c00 = fetch(x0, y0);
        const glm::vec4 c10 = fetch(x1, y0);
        const glm::vec4 c01 = fetch(x0, y1);
        const glm::vec4 c11 = fetch(x1, y1);
        return glm::mix(glm::mix(c00, c10, tx), glm::mix(c01, c11, tx), ty);
    }

    auto thumbId() const -> ImTextureID {
#ifdef BLUTMOND_BACKEND_VULKAN
        if (thumbDescriptor != VK_NULL_HANDLE) {
            return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(thumbDescriptor));
        }
#endif
        return 0;
    }
};

}

struct MaterialEditorWindow::TextureCache {
    std::unordered_map<std::string, CachedTexture> entries;

    auto get(const std::string& path) -> CachedTexture* {
        if (path.empty()) {
            return nullptr;
        }
        auto it = entries.find(path);
        if (it != entries.end()) {
            return &it->second;
        }
        CachedTexture tex;
        int w = 0;
        int h = 0;
        int ch = 0;
        stbi_uc* data = stbi_load(path.c_str(), &w, &h, &ch, 4);
        if (data != nullptr && w > 0 && h > 0) {
            tex.width = w;
            tex.height = h;
            tex.valid = true;
            const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4U;
            tex.rgba.assign(data, data + bytes);
            stbi_image_free(data);
        }
        auto [inserted, ok] = entries.emplace(path, std::move(tex));
        return &inserted->second;
    }

    auto ensureThumb(Runtime& runtime, const std::string& path) -> ImTextureID {
        CachedTexture* tex = get(path);
        if (tex == nullptr || !tex->valid) {
            return 0;
        }
        if (!tex->gpuAttempted) {
            tex->gpuAttempted = true;
            std::vector<uint8_t> thumb(static_cast<size_t>(kThumbSize) * kThumbSize * 4U, 255U);
            for (uint32_t y = 0; y < kThumbSize; ++y) {
                const int sy = std::clamp(static_cast<int>(y) * tex->height / static_cast<int>(kThumbSize), 0,
                                          tex->height - 1);
                for (uint32_t x = 0; x < kThumbSize; ++x) {
                    const int sx = std::clamp(static_cast<int>(x) * tex->width / static_cast<int>(kThumbSize), 0,
                                              tex->width - 1);
                    const size_t srcIdx =
                        (static_cast<size_t>(sy) * static_cast<size_t>(tex->width) + static_cast<size_t>(sx)) * 4U;
                    const size_t dstIdx = (static_cast<size_t>(y) * kThumbSize + x) * 4U;
                    thumb[dstIdx + 0] = tex->rgba[srcIdx + 0];
                    thumb[dstIdx + 1] = tex->rgba[srcIdx + 1];
                    thumb[dstIdx + 2] = tex->rgba[srcIdx + 2];
                    thumb[dstIdx + 3] = tex->rgba[srcIdx + 3];
                }
            }
            tex->thumbImage = blutmond::createImage(
                runtime.context(),
                blutmond::ImageDesc{
                    .format = gfx::Format::R8G8B8A8Unorm,
                    .extent = {.width = kThumbSize, .height = kThumbSize, .depth = 1},
                    .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst,
                });
            runtime.upload().uploadImage2D(
                tex->thumbImage, std::as_bytes(std::span<const uint8_t>{thumb.data(), thumb.size()}));
            runtime.upload().flush();
#ifdef BLUTMOND_BACKEND_VULKAN
            tex->thumbDescriptor = ImGui_ImplVulkan_AddTexture(
                gfx::backend::vulkan::vkImageView(tex->thumbImage.view),
                gfx::backend::vulkan::toVkImageState(gfx::ImageState::ShaderReadOnly));
#endif
        }
        return tex->thumbId();
    }
};

namespace {

struct EvalContext {
    const materials::MaterialGraph& graph;
    const SceneMaterialInstance* instanceOverride = nullptr;
    std::unordered_map<uint64_t, const CachedTexture*> nodeTextures;
    std::unordered_map<uint64_t, const materials::GraphNode*> nodeMap;
    glm::vec2 uv{0.0F};
    glm::vec3 worldPos{0.0F};
    glm::vec3 normalWS{0.0F, 1.0F, 0.0F};
    glm::vec3 viewDir{0.0F, 0.0F, 1.0F};
    glm::vec3 cameraPos{0.0F, 0.0F, 2.5F};
    float time = 0.0F;

    EvalContext(const materials::MaterialGraph& g, const SceneMaterialInstance* inst)
        : graph(g), instanceOverride(inst) {
        for (const materials::GraphNode& n : g.nodes) {
            nodeMap[n.guid] = &n;
        }
    }

    auto findIncoming(const uint64_t toGuid, const std::string_view toPin) const -> const materials::GraphEdge* {
        for (const materials::GraphEdge& e : graph.edges) {
            if (e.toGuid == toGuid && e.toPin == toPin) {
                return &e;
            }
        }
        return nullptr;
    }

    auto readParamValues(const materials::GraphNode& n) const -> const std::vector<float>& {
        if (instanceOverride != nullptr && !n.parameter.empty()) {
            for (const SceneShaderParam& p : instanceOverride->params) {
                if (p.name == n.parameter && !p.values.empty()) {
                    return p.values;
                }
            }
        }
        return n.values;
    }

    auto readSwitchValue(const materials::GraphNode& n) const -> bool {
        if (instanceOverride != nullptr && !n.parameter.empty()) {
            for (const SceneShaderFeature& f : instanceOverride->features) {
                if (f.name == n.parameter) {
                    return f.value;
                }
            }
        }
        return !n.values.empty() && n.values[0] > 0.5F;
    }

    auto evalInput(const uint64_t toGuid, const std::string_view toPin, const glm::vec4 fallback, const int depth) const
        -> glm::vec4 {
        if (depth > 24) {
            return fallback;
        }
        const materials::GraphEdge* e = findIncoming(toGuid, toPin);
        if (e == nullptr) {
            if (toGuid == materials::kMainNodeGuid) {
                for (const materials::MainPinConstant& c : graph.mainConstants) {
                    if (c.pin == toPin) {
                        glm::vec4 v = fallback;
                        if (c.values.size() == 1) {
                            v = glm::vec4{c.values[0], c.values[0], c.values[0], c.values[0]};
                        } else {
                            for (size_t i = 0; i < std::min<size_t>(4, c.values.size()); ++i) {
                                v[static_cast<int>(i)] = c.values[i];
                            }
                        }
                        return v;
                    }
                }
            }
            return fallback;
        }
        return evalNode(e->fromGuid, e->fromPin, depth + 1);
    }

    auto evalNode(const uint64_t guid, const std::string_view pin, const int depth) const -> glm::vec4 {
        if (depth > 24) {
            return glm::vec4{0.0F};
        }
        const auto it = nodeMap.find(guid);
        if (it == nodeMap.end()) {
            return glm::vec4{0.0F};
        }
        const materials::GraphNode& n = *it->second;
        const std::string_view t = n.typeId;
        const std::vector<float>& vals = readParamValues(n);

        if (t == "Constant" || t == "ScalarParameter") {
            const float x = vals.empty() ? 0.0F : vals[0];
            return glm::vec4{x, x, x, x};
        }
        if (t == "Constant2Vector") {
            const float x = vals.size() > 0 ? vals[0] : 0.0F;
            const float y = vals.size() > 1 ? vals[1] : 0.0F;
            return glm::vec4{x, y, 0.0F, 1.0F};
        }
        if (t == "Constant3Vector" || t == "VectorParameter" || t == "Vector3Parameter") {
            const float x = vals.size() > 0 ? vals[0] : 0.0F;
            const float y = vals.size() > 1 ? vals[1] : 0.0F;
            const float z = vals.size() > 2 ? vals[2] : 0.0F;
            return glm::vec4{x, y, z, 1.0F};
        }
        if (t == "Constant4Vector") {
            const float x = vals.size() > 0 ? vals[0] : 0.0F;
            const float y = vals.size() > 1 ? vals[1] : 0.0F;
            const float z = vals.size() > 2 ? vals[2] : 0.0F;
            const float w = vals.size() > 3 ? vals[3] : 1.0F;
            return glm::vec4{x, y, z, w};
        }
        if (t == "Time") {
            return glm::vec4{time};
        }
        if (t == "TextureCoordinate" || t == "TexCoord") {
            return glm::vec4{uv.x, uv.y, 0.0F, 0.0F};
        }
        if (t == "Panner") {
            const glm::vec2 coord{evalInput(guid, "Coordinate", glm::vec4{uv.x, uv.y, 0.0F, 0.0F}, depth + 1)};
            const glm::vec2 speed{evalInput(guid, "Speed", glm::vec4{0.2F, 0.0F, 0.0F, 0.0F}, depth + 1)};
            return glm::vec4{coord + speed * time, 0.0F, 0.0F};
        }
        if (t == "VertexNormalWS" || t == "PixelNormalWS") {
            return glm::vec4{normalWS, 1.0F};
        }
        if (t == "WorldPosition") {
            return glm::vec4{worldPos, 1.0F};
        }
        if (t == "CameraPositionWS") {
            return glm::vec4{cameraPos, 1.0F};
        }
        if (t == "VertexColor") {
            return glm::vec4{1.0F};
        }
        if (t == "TextureSample" || t == "TextureSampleParameter2D" || t == "TextureSampleParameterCube") {
            const glm::vec2 coord{evalInput(guid, "UVs", glm::vec4{uv.x, uv.y, 0.0F, 0.0F}, depth + 1)};
            glm::vec4 sampled{0.0F};
            const auto texIt = nodeTextures.find(guid);
            if (texIt != nodeTextures.end() && texIt->second != nullptr && texIt->second->valid) {
                sampled = texIt->second->sample(coord, n.srgb);
            } else {
                const int cx = static_cast<int>(std::floor(coord.x * 6.0F));
                const int cy = static_cast<int>(std::floor(coord.y * 6.0F));
                const float checker = ((cx + cy) & 1) == 0 ? 0.72F : 0.36F;
                sampled = glm::vec4{checker, checker * 0.96F, checker * 0.92F, 1.0F};
            }
            if (pin == "R") {
                return glm::vec4{sampled.r};
            }
            if (pin == "G") {
                return glm::vec4{sampled.g};
            }
            if (pin == "B") {
                return glm::vec4{sampled.b};
            }
            if (pin == "A") {
                return glm::vec4{sampled.a};
            }
            return sampled;
        }
        if (t == "Add") {
            return evalInput(guid, "A", glm::vec4{0.0F}, depth + 1) + evalInput(guid, "B", glm::vec4{0.0F}, depth + 1);
        }
        if (t == "Subtract") {
            return evalInput(guid, "A", glm::vec4{0.0F}, depth + 1) - evalInput(guid, "B", glm::vec4{0.0F}, depth + 1);
        }
        if (t == "Multiply") {
            return evalInput(guid, "A", glm::vec4{1.0F}, depth + 1) * evalInput(guid, "B", glm::vec4{1.0F}, depth + 1);
        }
        if (t == "Divide") {
            const glm::vec4 a = evalInput(guid, "A", glm::vec4{0.0F}, depth + 1);
            const glm::vec4 b = evalInput(guid, "B", glm::vec4{1.0F}, depth + 1);
            return glm::vec4{
                std::abs(b.x) > 1e-5F ? a.x / b.x : 0.0F,
                std::abs(b.y) > 1e-5F ? a.y / b.y : 0.0F,
                std::abs(b.z) > 1e-5F ? a.z / b.z : 0.0F,
                std::abs(b.w) > 1e-5F ? a.w / b.w : 0.0F,
            };
        }
        if (t == "LinearInterpolate" || t == "Lerp") {
            const glm::vec4 a = evalInput(guid, "A", glm::vec4{0.0F}, depth + 1);
            const glm::vec4 b = evalInput(guid, "B", glm::vec4{1.0F}, depth + 1);
            const float alpha = evalInput(guid, "Alpha", glm::vec4{0.5F}, depth + 1).x;
            return glm::mix(a, b, alpha);
        }
        if (t == "Clamp") {
            const glm::vec4 x = evalInput(guid, "X", glm::vec4{0.0F}, depth + 1);
            const glm::vec4 mn = evalInput(guid, "Min", glm::vec4{0.0F}, depth + 1);
            const glm::vec4 mx = evalInput(guid, "Max", glm::vec4{1.0F}, depth + 1);
            return glm::clamp(x, mn, mx);
        }
        if (t == "Saturate") {
            return glm::clamp(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1), glm::vec4{0.0F}, glm::vec4{1.0F});
        }
        if (t == "OneMinus") {
            return glm::vec4{1.0F} - evalInput(guid, "X", glm::vec4{0.0F}, depth + 1);
        }
        if (t == "Abs") {
            return glm::abs(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1));
        }
        if (t == "Min") {
            return glm::min(evalInput(guid, "A", glm::vec4{0.0F}, depth + 1),
                            evalInput(guid, "B", glm::vec4{0.0F}, depth + 1));
        }
        if (t == "Max") {
            return glm::max(evalInput(guid, "A", glm::vec4{0.0F}, depth + 1),
                            evalInput(guid, "B", glm::vec4{0.0F}, depth + 1));
        }
        if (t == "Power") {
            const glm::vec4 base = glm::max(evalInput(guid, "Base", glm::vec4{0.0F}, depth + 1), glm::vec4{0.0F});
            const glm::vec4 expv = evalInput(guid, "Exp", glm::vec4{2.0F}, depth + 1);
            return glm::vec4{std::pow(base.x, expv.x), std::pow(base.y, expv.y), std::pow(base.z, expv.z),
                             std::pow(base.w, expv.w)};
        }
        if (t == "Sine") {
            return glm::sin(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1) * (2.0F * kPi));
        }
        if (t == "Cosine") {
            return glm::cos(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1) * (2.0F * kPi));
        }
        if (t == "Frac") {
            return glm::fract(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1));
        }
        if (t == "Floor") {
            return glm::floor(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1));
        }
        if (t == "Ceil") {
            return glm::ceil(evalInput(guid, "X", glm::vec4{0.0F}, depth + 1));
        }
        if (t == "Fresnel") {
            const float expv = evalInput(guid, "ExponentIn", glm::vec4{5.0F}, depth + 1).x;
            const float base = evalInput(guid, "BaseReflectFractionIn", glm::vec4{0.04F}, depth + 1).x;
            const float ndv = std::clamp(glm::dot(normalWS, viewDir), 0.0F, 1.0F);
            const float f = base + (1.0F - base) * std::pow(1.0F - ndv, std::max(expv, 0.01F));
            return glm::vec4{f};
        }
        if (t == "DotProduct") {
            const glm::vec3 a{evalInput(guid, "A", glm::vec4{0.0F}, depth + 1)};
            const glm::vec3 b{evalInput(guid, "B", glm::vec4{0.0F}, depth + 1)};
            return glm::vec4{glm::dot(a, b)};
        }
        if (t == "Normalize") {
            const glm::vec3 a{evalInput(guid, "X", glm::vec4{0.0F, 1.0F, 0.0F, 0.0F}, depth + 1)};
            const float len = glm::length(a);
            return len > 1e-5F ? glm::vec4{a / len, 0.0F} : glm::vec4{0.0F, 1.0F, 0.0F, 0.0F};
        }
        if (t == "AppendVector") {
            const glm::vec4 a = evalInput(guid, "A", glm::vec4{0.0F}, depth + 1);
            const glm::vec4 b = evalInput(guid, "B", glm::vec4{0.0F}, depth + 1);
            return glm::vec4{a.x, a.y, b.x, b.y};
        }
        if (t == "BreakOutFloat4Components") {
            const glm::vec4 v = evalInput(guid, "In", glm::vec4{0.0F}, depth + 1);
            if (pin == "G") {
                return glm::vec4{v.y};
            }
            if (pin == "B") {
                return glm::vec4{v.z};
            }
            if (pin == "A") {
                return glm::vec4{v.w};
            }
            return glm::vec4{v.x};
        }
        if (t == "StaticSwitch") {
            const bool val = readSwitchValue(n);
            return evalInput(guid, val ? "True" : "False", glm::vec4{0.0F}, depth + 1);
        }
        if (t == "BreakOutORM") {
            const glm::vec4 v = evalInput(guid, "ORM", glm::vec4{1.0F, 0.5F, 0.0F, 0.5F}, depth + 1);
            if (pin == "Roughness") {
                return glm::vec4{v.y};
            }
            if (pin == "Metallic") {
                return glm::vec4{v.z};
            }
            if (pin == "Height") {
                return glm::vec4{v.w};
            }
            return glm::vec4{v.x};
        }
        if (t == "HeightLerp") {
            const glm::vec4 a = evalInput(guid, "A", glm::vec4{0.0F}, depth + 1);
            const glm::vec4 b = evalInput(guid, "B", glm::vec4{1.0F}, depth + 1);
            const float h = evalInput(guid, "Height", glm::vec4{0.5F}, depth + 1).x;
            const float bl = evalInput(guid, "Blend", glm::vec4{0.5F}, depth + 1).x;
            const float ct = std::max(evalInput(guid, "Contrast", glm::vec4{0.15F}, depth + 1).x, 0.001F);
            const float mask = std::clamp((h + bl * 2.0F - 1.0F) / ct, 0.0F, 1.0F);
            if (pin == "Mask") {
                return glm::vec4{mask};
            }
            return glm::mix(a, b, mask);
        }
        if (t == "WorldAlignedBlend") {
            const float sh = std::max(evalInput(guid, "Sharpness", glm::vec4{4.0F}, depth + 1).x, 0.01F);
            const float bi = evalInput(guid, "Bias", glm::vec4{0.0F}, depth + 1).x;
            const float upDot = std::clamp(normalWS.y + bi, 0.0F, 1.0F);
            return glm::vec4{std::clamp(std::pow(upDot, sh), 0.0F, 1.0F)};
        }
        if (t == "WorldHeightMask") {
            const float st = evalInput(guid, "StartHeight", glm::vec4{0.0F}, depth + 1).x;
            const float en = evalInput(guid, "EndHeight", glm::vec4{1.0F}, depth + 1).x;
            const float ct = std::max(evalInput(guid, "Contrast", glm::vec4{1.0F}, depth + 1).x, 0.01F);
            const float norm = std::clamp((worldPos.y - st) / std::max(en - st, 0.001F), 0.0F, 1.0F);
            return glm::vec4{std::clamp(std::pow(norm, ct), 0.0F, 1.0F)};
        }
        if (t == "WetnessLayer") {
            const glm::vec3 bc{evalInput(guid, "BaseColor", glm::vec4{0.5F}, depth + 1)};
            const float rg = evalInput(guid, "Roughness", glm::vec4{0.6F}, depth + 1).x;
            const float wt = std::clamp(evalInput(guid, "Wetness", glm::vec4{0.0F}, depth + 1).x, 0.0F, 1.0F);
            if (pin == "Roughness") {
                return glm::vec4{glm::mix(rg, 0.06F, wt)};
            }
            return glm::vec4{glm::mix(bc, bc * 0.45F, wt), 1.0F};
        }
        if (t == "TriplanarUV") {
            const float scl = evalInput(guid, "Scale", glm::vec4{vals.size() > 0 ? vals[0] : 1.0F}, depth + 1).x;
            const glm::vec3 an = glm::abs(glm::normalize(normalWS));
            const glm::vec2 tuv = (an.x >= an.y && an.x >= an.z) ? glm::vec2{worldPos.z, worldPos.y}
                                  : (an.y >= an.z ? glm::vec2{worldPos.x, worldPos.z} : glm::vec2{worldPos.x, worldPos.y});
            return glm::vec4{tuv * scl, 0.0F, 1.0F};
        }
        if (t == "FBM") {
            const glm::vec3 pos{evalInput(guid, "Position", glm::vec4{worldPos, 1.0F}, depth + 1)};
            const float scl = evalInput(guid, "Scale", glm::vec4{vals.size() > 0 ? vals[0] : 1.0F}, depth + 1).x;
            auto h31 = [](const glm::vec3 p) {
                const float s = std::sin(glm::dot(p, glm::vec3{127.1F, 311.7F, 74.7F})) * 43758.5453F;
                return s - std::floor(s);
            };
            auto vn = [&](const glm::vec3 p) {
                const glm::vec3 i = glm::floor(p);
                glm::vec3 f = p - i;
                f = f * f * (3.0F - 2.0F * f);
                const float a = glm::mix(glm::mix(h31(i), h31(i + glm::vec3{1,0,0}), f.x),
                                         glm::mix(h31(i + glm::vec3{0,1,0}), h31(i + glm::vec3{1,1,0}), f.x), f.y);
                const float b = glm::mix(glm::mix(h31(i + glm::vec3{0,0,1}), h31(i + glm::vec3{1,0,1}), f.x),
                                         glm::mix(h31(i + glm::vec3{0,1,1}), h31(i + glm::vec3{1,1,1}), f.x), f.y);
                return glm::mix(a, b, f.z);
            };
            glm::vec3 p = pos * scl;
            float res = 0.0F;
            float amp = 0.5F;
            for (int k = 0; k < 4; ++k) {
                res += vn(p) * amp;
                p *= 2.03F;
                amp *= 0.5F;
            }
            return glm::vec4{res};
        }
        if (t == "GridSeam") {
            const glm::vec2 uvIn{evalInput(guid, "UV", glm::vec4{worldPos.x, worldPos.z, 0.0F, 1.0F}, depth + 1)};
            const float scl = evalInput(guid, "Scale", glm::vec4{vals.size() > 0 ? vals[0] : 0.72F}, depth + 1).x;
            const float wid = std::max(evalInput(guid, "Width", glm::vec4{vals.size() > 1 ? vals[1] : 0.03F}, depth + 1).x, 0.0005F);
            const glm::vec2 g = uvIn * scl;
            const glm::vec2 cell = glm::floor(g);
            const glm::vec2 fr = g - cell;
            const float d = std::min(std::min(fr.x, 1.0F - fr.x), std::min(fr.y, 1.0F - fr.y));
            const float tS = std::clamp(d / wid, 0.0F, 1.0F);
            const float seam = 1.0F - tS * tS * (3.0F - 2.0F * tS);
            if (pin == "Bevel") {
                const float tB = std::clamp((0.08F - d) / 0.08F, 0.0F, 1.0F);
                return glm::vec4{tB * tB * (3.0F - 2.0F * tB) * (1.0F - seam)};
            }
            if (pin == "CellHash") {
                const float s = std::sin(glm::dot(glm::vec3{cell, 4.3F}, glm::vec3{127.1F, 311.7F, 74.7F})) * 43758.5453F;
                return glm::vec4{s - std::floor(s)};
            }
            return glm::vec4{seam};
        }
        if (t == "VeinPattern") {
            const glm::vec3 pos{evalInput(guid, "Position", glm::vec4{worldPos, 1.0F}, depth + 1)};
            const float scl = evalInput(guid, "Scale", glm::vec4{vals.size() > 0 ? vals[0] : 3.2F}, depth + 1).x;
            const float wid = std::max(evalInput(guid, "Width", glm::vec4{vals.size() > 1 ? vals[1] : 0.055F}, depth + 1).x, 0.001F);
            const float spd = evalInput(guid, "Speed", glm::vec4{vals.size() > 2 ? vals[2] : 1.2F}, depth + 1).x;
            const float tt = time * spd;
            const float wave = 0.5F + 0.5F * std::sin(pos.x * scl + pos.y * scl * 1.3F - tt * 1.2F);
            const float ridge = std::abs(wave - 0.5F);
            const float vein = std::pow(1.0F - std::clamp(ridge / std::max(wid * 4.0F, 0.05F), 0.0F, 1.0F), 2.2F);
            if (pin == "Flow") {
                return glm::vec4{wave};
            }
            if (pin == "N1" || pin == "N2") {
                return glm::vec4{wave};
            }
            return glm::vec4{vein};
        }
        if (t == "ScanBand") {
            const glm::vec3 pos{evalInput(guid, "Position", glm::vec4{worldPos, 1.0F}, depth + 1)};
            const float den = evalInput(guid, "Density", glm::vec4{vals.size() > 0 ? vals[0] : 22.0F}, depth + 1).x;
            const float spd = evalInput(guid, "Speed", glm::vec4{vals.size() > 1 ? vals[1] : 1.1F}, depth + 1).x;
            const float v = pos.y * den - time * spd;
            const float band = v - std::floor(v);
            if (pin == "Line") {
                const float a = std::clamp((band - 0.78F) / 0.16F, 0.0F, 1.0F);
                const float b = 1.0F - std::clamp((band - 0.94F) / 0.06F, 0.0F, 1.0F);
                return glm::vec4{a * a * (3.0F - 2.0F * a) * b * b * (3.0F - 2.0F * b)};
            }
            return glm::vec4{band};
        }
        if (t == "Desaturation") {
            const glm::vec3 col{evalInput(guid, "X", glm::vec4{0.0F}, depth + 1)};
            const float frac = evalInput(guid, "Fraction", glm::vec4{0.0F}, depth + 1).x;
            const float luma = glm::dot(col, glm::vec3{0.2126F, 0.7152F, 0.0722F});
            return glm::vec4{glm::mix(col, glm::vec3{luma}, frac), 1.0F};
        }
        return glm::vec4{0.5F};
    }
};

auto hasTimeNode(const materials::MaterialGraph& graph) -> bool {
    for (const materials::GraphNode& n : graph.nodes) {
        if (n.typeId == "Time" || n.typeId == "Panner" || n.typeId == "VeinPattern" || n.typeId == "ScanBand") {
            return true;
        }
    }
    return false;
}

auto intersectSphere(const glm::vec3 ro, const glm::vec3 rd, float& tOut, glm::vec3& nOut, glm::vec2& uvOut) -> bool {
    constexpr float r = 0.85F;
    const float b = glm::dot(ro, rd);
    const float c = glm::dot(ro, ro) - r * r;
    const float disc = b * b - c;
    if (disc < 0.0F) {
        return false;
    }
    const float sd = std::sqrt(disc);
    float t = -b - sd;
    if (t < 0.0F) {
        t = -b + sd;
    }
    if (t < 0.0F) {
        return false;
    }
    tOut = t;
    const glm::vec3 p = ro + rd * t;
    nOut = glm::normalize(p);
    uvOut.x = 0.5F + std::atan2(nOut.z, nOut.x) / (2.0F * kPi);
    uvOut.y = 0.5F - std::asin(std::clamp(nOut.y, -1.0F, 1.0F)) / kPi;
    return true;
}

auto intersectCube(const glm::vec3 ro, const glm::vec3 rd, float& tOut, glm::vec3& nOut, glm::vec2& uvOut) -> bool {
    constexpr float h = 0.68F;
    const glm::vec3 invD{
        std::abs(rd.x) > 1e-6F ? 1.0F / rd.x : 1e6F,
        std::abs(rd.y) > 1e-6F ? 1.0F / rd.y : 1e6F,
        std::abs(rd.z) > 1e-6F ? 1.0F / rd.z : 1e6F,
    };
    const glm::vec3 t0 = (glm::vec3{-h} - ro) * invD;
    const glm::vec3 t1 = (glm::vec3{h} - ro) * invD;
    const glm::vec3 tminV = glm::min(t0, t1);
    const glm::vec3 tmaxV = glm::max(t0, t1);
    const float tmin = std::max({tminV.x, tminV.y, tminV.z});
    const float tmax = std::min({tmaxV.x, tmaxV.y, tmaxV.z});
    if (tmax < std::max(tmin, 0.0F)) {
        return false;
    }
    const float t = tmin >= 0.0F ? tmin : tmax;
    tOut = t;
    const glm::vec3 p = ro + rd * t;
    const glm::vec3 ap = glm::abs(p);
    if (ap.x > ap.y && ap.x > ap.z) {
        nOut = glm::vec3{p.x > 0.0F ? 1.0F : -1.0F, 0.0F, 0.0F};
        uvOut = glm::vec2{p.z / (2.0F * h) + 0.5F, p.y / (2.0F * h) + 0.5F};
    } else if (ap.y > ap.z) {
        nOut = glm::vec3{0.0F, p.y > 0.0F ? 1.0F : -1.0F, 0.0F};
        uvOut = glm::vec2{p.x / (2.0F * h) + 0.5F, p.z / (2.0F * h) + 0.5F};
    } else {
        nOut = glm::vec3{0.0F, 0.0F, p.z > 0.0F ? 1.0F : -1.0F};
        uvOut = glm::vec2{p.x / (2.0F * h) + 0.5F, p.y / (2.0F * h) + 0.5F};
    }
    return true;
}

auto intersectPlane(const glm::vec3 ro, const glm::vec3 rd, float& tOut, glm::vec3& nOut, glm::vec2& uvOut) -> bool {
    if (std::abs(rd.y) < 1e-5F) {
        return false;
    }
    const float t = -ro.y / rd.y;
    if (t < 0.0F) {
        return false;
    }
    const glm::vec3 p = ro + rd * t;
    if (std::abs(p.x) > 0.95F || std::abs(p.z) > 0.95F) {
        return false;
    }
    tOut = t;
    nOut = glm::vec3{0.0F, 1.0F, 0.0F};
    uvOut = glm::vec2{p.x / 1.9F + 0.5F, p.z / 1.9F + 0.5F};
    return true;
}

auto distributionGGX(const float ndh, const float roughness) -> float {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float denom = ndh * ndh * (a2 - 1.0F) + 1.0F;
    return a2 / std::max(kPi * denom * denom, 1e-6F);
}

auto geometrySchlickGGX(const float ndv, const float roughness) -> float {
    const float r = roughness + 1.0F;
    const float k = (r * r) / 8.0F;
    return ndv / std::max(ndv * (1.0F - k) + k, 1e-6F);
}

auto acesTonemap(const glm::vec3 x) -> glm::vec3 {
    const glm::vec3 num = x * (2.51F * x + 0.03F);
    const glm::vec3 den = x * (2.43F * x + 0.59F) + 0.14F;
    return glm::clamp(num / den, glm::vec3{0.0F}, glm::vec3{1.0F});
}

auto shadePbr(const glm::vec3 n, const glm::vec3 v, const glm::vec3 keyDir, const glm::vec3 baseColor,
              const float metallic, const float roughnessIn, const glm::vec3 emissive) -> glm::vec3 {
    const float roughness = std::clamp(roughnessIn, 0.04F, 1.0F);
    const glm::vec3 f0 = glm::mix(glm::vec3{0.04F}, baseColor, metallic);
    const float ndv = std::max(glm::dot(n, v), 0.001F);

    struct Light {
        glm::vec3 dir;
        glm::vec3 color;
    };
    const std::array<Light, 3> lights = {{
        {glm::normalize(keyDir), glm::vec3{2.9F, 2.75F, 2.5F}},
        {glm::normalize(glm::vec3{-0.7F, 0.25F, 0.3F}), glm::vec3{0.7F, 0.85F, 1.1F}},
        {glm::normalize(glm::vec3{0.0F, 0.3F, -0.9F}), glm::vec3{1.15F, 1.2F, 1.3F}},
    }};

    glm::vec3 lo = emissive;
    for (const Light& light : lights) {
        const glm::vec3 h = glm::normalize(v + light.dir);
        const float ndl = std::max(glm::dot(n, light.dir), 0.0F);
        if (ndl <= 0.0F) {
            continue;
        }
        const float ndh = std::max(glm::dot(n, h), 0.0F);
        const float hdv = std::max(glm::dot(h, v), 0.0F);
        const float d = distributionGGX(ndh, roughness);
        const float g = geometrySchlickGGX(ndv, roughness) * geometrySchlickGGX(ndl, roughness);
        const glm::vec3 f = f0 + (glm::vec3{1.0F} - f0) * std::pow(1.0F - hdv, 5.0F);
        const glm::vec3 spec = (d * g * f) / std::max(4.0F * ndv * ndl, 1e-4F);
        const glm::vec3 kd = (glm::vec3{1.0F} - f) * (1.0F - metallic);
        lo += (kd * baseColor / kPi + spec) * light.color * ndl;
    }

    const float hemi = 0.5F + 0.5F * n.y;
    const glm::vec3 irradiance = glm::mix(glm::vec3{0.08F, 0.08F, 0.10F}, glm::vec3{0.30F, 0.34F, 0.42F}, hemi);
    const glm::vec3 envDiff = irradiance * baseColor * (1.0F - metallic);
    const glm::vec3 r = glm::reflect(-v, n);
    const float specHemi = 0.5F + 0.5F * r.y;
    const glm::vec3 envSpecCol = glm::mix(glm::vec3{0.05F, 0.05F, 0.06F}, glm::vec3{0.70F, 0.78F, 0.90F}, specHemi);
    const glm::vec3 fresnelEnv = f0 + (glm::vec3{1.0F} - f0) * std::pow(1.0F - ndv, 5.0F);
    const glm::vec3 envSpec = envSpecCol * fresnelEnv * (1.0F - roughness * 0.75F);
    return lo + envDiff + envSpec;
}

}

struct MaterialEditorWindow::PreviewGpu {
    blutmond::Image image{};
    bool created = false;
#ifdef BLUTMOND_BACKEND_VULKAN
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
#endif
    std::vector<uint8_t> pixels;

    PreviewGpu() : pixels(static_cast<size_t>(kPreviewSize) * kPreviewSize * 4U, 255U) {}

    auto textureId() const -> ImTextureID {
#ifdef BLUTMOND_BACKEND_VULKAN
        if (descriptor != VK_NULL_HANDLE) {
            return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(descriptor));
        }
#endif
        return 0;
    }

    void ensureCreated(Runtime& runtime) {
        if (created) {
            return;
        }
        image = blutmond::createImage(
            runtime.context(),
            blutmond::ImageDesc{
                .format = gfx::Format::R8G8B8A8Unorm,
                .extent = {.width = kPreviewSize, .height = kPreviewSize, .depth = 1},
                .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst,
            });
#ifdef BLUTMOND_BACKEND_VULKAN
        descriptor = ImGui_ImplVulkan_AddTexture(
            gfx::backend::vulkan::vkImageView(image.view),
            gfx::backend::vulkan::toVkImageState(gfx::ImageState::ShaderReadOnly));
#endif
        created = true;
    }

    void upload(Runtime& runtime) {
        ensureCreated(runtime);
        runtime.upload().uploadImage2D(
            image, std::as_bytes(std::span<const uint8_t>{pixels.data(), pixels.size()}));
        runtime.upload().flush();
    }
};

MaterialEditorWindow::MaterialEditorWindow()
    : preview_(std::make_unique<PreviewGpu>()),
      gpuPreview_(std::make_unique<GpuMaterialPreview>()),
      texCache_(std::make_unique<TextureCache>()) {
    ed::Config cfg;
    cfg.SettingsFile = nullptr;
    context_ = ed::CreateEditor(&cfg);
    ed::SetCurrentEditor(context_);
    ed::Style& style = ed::GetStyle();
    style.NodeRounding = 4.0F;
    style.GroupRounding = 4.0F;
    style.NodeBorderWidth = 1.0F;
    style.HoveredNodeBorderWidth = 1.5F;
    style.SelectedNodeBorderWidth = 1.5F;
    style.Colors[ed::StyleColor_Bg] = ImColor(palette::kBgVoid);
    style.Colors[ed::StyleColor_Grid] = ImColor(255, 255, 255, 16);
    style.Colors[ed::StyleColor_NodeBg] = ImColor(palette::kBgPanel);
    style.Colors[ed::StyleColor_NodeBorder] = ImColor(255, 255, 255, 40);
    style.Colors[ed::StyleColor_HovNodeBorder] = ImColor(50, 176, 255, 255);
    style.Colors[ed::StyleColor_SelNodeBorder] = ImColor(120, 190, 255, 255);
    style.Colors[ed::StyleColor_NodeSelRect] = ImColor(5, 130, 255, 64);
    style.Colors[ed::StyleColor_NodeSelRectBorder] = ImColor(5, 130, 255, 128);
    style.Colors[ed::StyleColor_HovLinkBorder] = ImColor(50, 176, 255, 255);
    style.Colors[ed::StyleColor_SelLinkBorder] = ImColor(120, 190, 255, 255);
    style.Colors[ed::StyleColor_HighlightLinkBorder] = ImColor(90, 170, 255, 255);
    style.Colors[ed::StyleColor_LinkSelRect] = ImColor(5, 130, 255, 64);
    style.Colors[ed::StyleColor_LinkSelRectBorder] = ImColor(5, 130, 255, 128);
    style.Colors[ed::StyleColor_PinRect] = ImColor(60, 180, 255, 100);
    style.Colors[ed::StyleColor_PinRectBorder] = ImColor(60, 180, 255, 128);
    style.Colors[ed::StyleColor_Flow] = ImColor(120, 180, 255, 255);
    style.Colors[ed::StyleColor_FlowMarker] = ImColor(120, 180, 255, 255);
    style.Colors[ed::StyleColor_GroupBg] = ImColor(0, 0, 0, 160);
    style.Colors[ed::StyleColor_GroupBorder] = ImColor(255, 255, 255, 32);
}

MaterialEditorWindow::~MaterialEditorWindow() {
    if (context_ != nullptr) {
        ed::DestroyEditor(context_);
        context_ = nullptr;
    }
}

void MaterialEditorWindow::openAsset(Runtime& runtime, const std::string_view assetName) {
    loadAsset(runtime, assetName);
}

void MaterialEditorWindow::loadAsset(Runtime& runtime, const std::string_view assetName) {
    activeAssetName_ = std::string(assetName);
    instanceParentName_.clear();
    const SceneMaterialInstance* inst = runtime.findMaterialInstance(activeAssetName_);
    activeIsInstance_ = inst != nullptr;
    lastErrors_.clear();
    lastStatus_.clear();
    lastGeneratedSource_.clear();
    lastCompileOk_ = false;
    dirty_ = false;
    selectedNodeGuid_ = 0;
    previewNodeGuid_ = 0;
    hasPendingWire_ = false;
    previewDirty_ = true;

    const SceneMaterialAsset* asset = nullptr;
    if (activeIsInstance_) {
        instanceParentName_ = inst->parent;
        asset = runtime.findMaterialAsset(inst->parent);
    } else {
        asset = runtime.findMaterialAsset(activeAssetName_);
    }

    if (asset == nullptr) {
        graph_ = {};
        loaded_ = activeIsInstance_;
        lastStatus_ = "Parent asset not found";
        return;
    }

    graph_ = asset->graph;
    uint64_t maxGuid = 0;
    for (const materials::GraphNode& node : graph_.nodes) {
        maxGuid = std::max(maxGuid, node.guid);
    }
    nextGuid_ = maxGuid + 1ULL;
    pendingPositions_ = true;
    pendingFit_ = true;
    loaded_ = true;
    if (!activeIsInstance_) {
        compileCurrent(runtime, false);
    }
}

void MaterialEditorWindow::syncGraphToAsset(Runtime& runtime) const {
    if (activeIsInstance_) {
        return;
    }
    SceneMaterialAsset* asset = runtime.findMaterialAsset(activeAssetName_);
    if (asset == nullptr) {
        return;
    }
    asset->graph = graph_;
}

void MaterialEditorWindow::compileCurrent(Runtime& runtime, const bool applyToRuntime) {
    needsCompile_ = false;
    previewDirty_ = true;
    if (!loaded_ || activeIsInstance_) {
        return;
    }
    const auto result = materials::compileMaterialGraph(graph_);
    if (!result.has_value()) {
        lastErrors_ = result.error();
        lastCompileOk_ = false;
        lastStatus_ = std::to_string(lastErrors_.size()) + " compile error(s)";
        return;
    }
    lastErrors_.clear();
    lastStats_ = result->stats;
    lastGeneratedSource_ = result->source;
    lastCompiledParams_ = result->params;
    lastCompileOk_ = true;
    lastStatus_ = "Compiled OK";

    if (gpuPreview_) {
        const std::string gpuErr = gpuPreview_->compile(runtime, *result);
        if (!gpuErr.empty()) {
            lastStatus_ = "GPU preview compile error";
        }
    }

    if (applyToRuntime) {
        syncGraphToAsset(runtime);
        runtime.applyShaders();
        lastStatus_ = "Applied";
    }
}

void MaterialEditorWindow::saveCurrent(Runtime& runtime) {
    if (!loaded_) {
        return;
    }
    if (activeIsInstance_) {
        if (runtime.saveLibraryMaterialInstance(activeAssetName_)) {
            dirty_ = false;
            lastStatus_ = "Saved instance";
        } else {
            lastStatus_ = "Save failed";
        }
        return;
    }
    syncGraphToAsset(runtime);
    if (runtime.isLibraryMaterialAsset(activeAssetName_)) {
        if (runtime.saveLibraryMaterialAsset(activeAssetName_)) {
            dirty_ = false;
            lastStatus_ = "Saved asset";
        } else {
            lastStatus_ = "Save failed";
        }
    } else {
        lastStatus_ = "Scene asset synced";
    }
}

void MaterialEditorWindow::updatePreview(Runtime& runtime, const float dt) {
    if (!loaded_ || !preview_) {
        return;
    }
    if (previewAutoOrbit_) {
        previewYaw_ += dt * 0.65F;
        previewDirty_ = true;
    }
    if (realtime_ && (hasTimeNode(graph_) || lastGeneratedSource_.find("TIME") != std::string::npos)) {
        previewTime_ += dt;
        previewDirty_ = true;
    }
    if (!previewDirty_) {
        return;
    }
    previewDirty_ = false;

    const float cp = std::cos(previewPitch_);
    const glm::vec3 camPos{
        previewDist_ * cp * std::sin(previewYaw_),
        previewDist_ * std::sin(previewPitch_),
        previewDist_ * cp * std::cos(previewYaw_),
    };
    const glm::vec3 fwd = glm::normalize(-camPos);
    const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3{0.0F, 1.0F, 0.0F}));
    const glm::vec3 up = glm::normalize(glm::cross(right, fwd));

    const float lcp = std::cos(previewLightPitch_);
    const glm::vec3 keyLightDir{
        lcp * std::sin(previewLightYaw_),
        std::sin(previewLightPitch_),
        lcp * std::cos(previewLightYaw_),
    };

    const SceneMaterialInstance* instPtr =
        activeIsInstance_ ? runtime.findMaterialInstance(activeAssetName_) : nullptr;

    if (previewNodeGuid_ == 0 && gpuPreview_ && gpuPreview_->ready()) {
        std::vector<SceneShaderParam> liveParams;
        liveParams.reserve(graph_.nodes.size());
        for (const materials::GraphNode& n : graph_.nodes) {
            if (n.parameter.empty() || n.values.empty()) {
                continue;
            }
            std::vector<float> vals = n.values;
            if (instPtr != nullptr) {
                for (const SceneShaderParam& ip : instPtr->params) {
                    if (ip.name == n.parameter && !ip.values.empty()) {
                        vals = ip.values;
                        break;
                    }
                }
            }
            liveParams.push_back(SceneShaderParam{.name = n.parameter, .values = std::move(vals)});
        }
        GpuPreviewFrame frame;
        frame.camPos = camPos;
        frame.camRight = right;
        frame.camUp = up;
        frame.camFwd = fwd;
        frame.keyLightDir = keyLightDir;
        frame.time = previewTime_;
        frame.meshType = static_cast<uint32_t>(previewMeshIndex_);
        frame.blendMode = static_cast<uint32_t>(graph_.props.blendMode);
        frame.shadingModel = static_cast<uint32_t>(graph_.props.shadingModel);
        frame.twoSided = graph_.props.twoSided ? 1U : 0U;
        frame.showGrid = previewShowGrid_ ? 1U : 0U;
        if (gpuPreview_->render(runtime, frame, liveParams)) {
            return;
        }
    }
    EvalContext eval{graph_, instPtr};
    eval.cameraPos = camPos;
    eval.time = previewTime_;

    for (const materials::GraphNode& n : graph_.nodes) {
        if (n.typeId.find("Texture") != std::string::npos) {
            std::string path = n.texture;
            if (instPtr != nullptr && !n.parameter.empty()) {
                for (const SceneShaderTexture& t : instPtr->textures) {
                    if (t.uniform == n.parameter && !t.path.empty()) {
                        path = t.path;
                        break;
                    }
                }
            }
            if (!path.empty() && texCache_) {
                eval.nodeTextures[n.guid] = texCache_->get(path);
            }
        }
    }

    for (uint32_t y = 0; y < kPreviewSize; ++y) {
        const float ny = 1.0F - 2.0F * (static_cast<float>(y) + 0.5F) / static_cast<float>(kPreviewSize);
        for (uint32_t x = 0; x < kPreviewSize; ++x) {
            const float nx = 2.0F * (static_cast<float>(x) + 0.5F) / static_cast<float>(kPreviewSize) - 1.0F;
            const glm::vec3 rd = glm::normalize(fwd + right * (nx * 0.55F) + up * (ny * 0.55F));

            glm::vec3 col{0.085F, 0.088F, 0.095F};
            if (previewShowGrid_) {
                const uint32_t cell = ((x / 16U) + (y / 16U)) & 1U;
                const float bgBase = cell == 0U ? 0.070F : 0.105F;
                col = glm::vec3{bgBase, bgBase, bgBase * 1.06F};
            }

            float tHit = 0.0F;
            glm::vec3 nHit{0.0F, 1.0F, 0.0F};
            glm::vec2 uvHit{0.0F};
            bool hit = false;
            if (previewMeshIndex_ == 0) {
                hit = intersectSphere(camPos, rd, tHit, nHit, uvHit);
            } else if (previewMeshIndex_ == 1) {
                hit = intersectCube(camPos, rd, tHit, nHit, uvHit);
            } else {
                hit = intersectPlane(camPos, rd, tHit, nHit, uvHit);
            }

            if (hit) {
                if (graph_.props.twoSided && glm::dot(nHit, -rd) < 0.0F) {
                    nHit = -nHit;
                }
                eval.worldPos = camPos + rd * tHit;
                eval.normalWS = nHit;
                eval.viewDir = -rd;
                eval.uv = uvHit;

                if (previewNodeGuid_ != 0) {
                    const glm::vec4 nodeVal = eval.evalNode(previewNodeGuid_, "", 0);
                    col = glm::clamp(glm::vec3{nodeVal}, glm::vec3{0.0F}, glm::vec3{4.0F});
                } else {
                    const glm::vec3 baseColor =
                        glm::clamp(glm::vec3{eval.evalInput(0, "BaseColor", glm::vec4{0.5F, 0.5F, 0.5F, 1.0F}, 0)},
                                   glm::vec3{0.0F}, glm::vec3{1.0F});
                    const float metallic =
                        std::clamp(eval.evalInput(0, "Metallic", glm::vec4{0.0F}, 0).x, 0.0F, 1.0F);
                    const float roughness =
                        std::clamp(eval.evalInput(0, "Roughness", glm::vec4{0.5F}, 0).x, 0.04F, 1.0F);
                    const glm::vec3 emissive =
                        glm::max(glm::vec3{eval.evalInput(0, "EmissiveColor", glm::vec4{0.0F}, 0)}, glm::vec3{0.0F});
                    const float opacity =
                        std::clamp(eval.evalInput(0, "Opacity", glm::vec4{1.0F}, 0).x, 0.0F, 1.0F);
                    const float opacityMask = eval.evalInput(0, "OpacityMask", glm::vec4{1.0F}, 0).x;

                    const bool maskedOut =
                        graph_.props.blendMode == materials::BlendMode::Masked && opacityMask < 0.333F;
                    if (!maskedOut) {
                        glm::vec3 shaded =
                            graph_.props.shadingModel == materials::ShadingModel::Unlit
                                ? (baseColor + emissive)
                                : shadePbr(nHit, -rd, keyLightDir, baseColor, metallic, roughness, emissive);
                        if (graph_.props.blendMode == materials::BlendMode::Translucent) {
                            col = glm::mix(col, shaded, opacity);
                        } else if (graph_.props.blendMode == materials::BlendMode::Additive) {
                            col = col + shaded * opacity;
                        } else {
                            col = shaded;
                        }
                    }
                }
            }

            const glm::vec3 mapped = acesTonemap(col);
            const size_t idx = (static_cast<size_t>(y) * kPreviewSize + x) * 4U;
            preview_->pixels[idx + 0] = linearToSrgb(mapped.r);
            preview_->pixels[idx + 1] = linearToSrgb(mapped.g);
            preview_->pixels[idx + 2] = linearToSrgb(mapped.b);
            preview_->pixels[idx + 3] = 255U;
        }
    }

    preview_->upload(runtime);
}

auto MaterialEditorWindow::nextGuid() -> uint64_t {
    return nextGuid_++;
}

auto MaterialEditorWindow::findNode(const uint64_t guid) -> materials::GraphNode* {
    for (materials::GraphNode& node : graph_.nodes) {
        if (node.guid == guid) {
            return &node;
        }
    }
    return nullptr;
}

auto MaterialEditorWindow::isInputPinConnected(const uint64_t guid, const std::string_view pin) const -> bool {
    for (const materials::GraphEdge& e : graph_.edges) {
        if (e.toGuid == guid && e.toPin == pin) {
            return true;
        }
    }
    return false;
}

auto MaterialEditorWindow::isOutputPinConnected(const uint64_t guid, const std::string_view pin) const -> bool {
    for (const materials::GraphEdge& e : graph_.edges) {
        if (e.fromGuid == guid && e.fromPin == pin) {
            return true;
        }
    }
    return false;
}

auto MaterialEditorWindow::hasErrorForNode(const uint64_t guid) const -> bool {
    for (const materials::CompileError& err : lastErrors_) {
        if (err.guid == guid) {
            return true;
        }
    }
    return false;
}

auto MaterialEditorWindow::firstErrorForNode(const uint64_t guid) const -> std::string {
    for (const materials::CompileError& err : lastErrors_) {
        if (err.guid == guid) {
            return err.message;
        }
    }
    return {};
}

auto MaterialEditorWindow::spawnNode(const std::string_view typeId, const float x, const float y) -> uint64_t {
    const materials::ExprDesc* desc = materials::expressionDesc(typeId);
    if (desc == nullptr || typeId == materials::kMainNodeType) {
        return 0;
    }
    materials::GraphNode node;
    node.guid = nextGuid();
    node.typeId = std::string(typeId);
    node.x = x;
    node.y = y;
    const int comps = defaultComponentCount(typeId);
    if (comps > 0) {
        node.values.assign(static_cast<size_t>(comps), typeId == "ScalarParameter" ? 0.5F : 0.0F);
        if (typeId == "Constant3Vector" || typeId == "VectorParameter" || typeId == "Constant4Vector") {
            node.values[0] = 0.8F;
            node.values[1] = 0.8F;
            node.values[2] = 0.8F;
            if (node.values.size() == 4) {
                node.values[3] = 1.0F;
            }
        }
    }
    if (typeId == "ScalarParameter" || typeId == "VectorParameter" || typeId == "Vector3Parameter" ||
        typeId == "TextureSampleParameter2D" || typeId == "TextureSampleParameterCube" ||
        typeId == "StaticSwitch") {
        node.parameter = std::string(typeId) + "_" + std::to_string(node.guid);
    }
    const uint64_t newGuid = node.guid;
    graph_.nodes.push_back(std::move(node));
    ed::SetNodePosition(makeNodeId(newGuid), ImVec2{x, y});
    selectedNodeGuid_ = newGuid;
    dirty_ = true;
    previewDirty_ = true;
    needsCompile_ = realtime_;
    return newGuid;
}

void MaterialEditorWindow::duplicateNode(const uint64_t guid) {
    const materials::GraphNode* src = findNode(guid);
    if (src == nullptr) {
        return;
    }
    materials::GraphNode copy = *src;
    copy.guid = nextGuid();
    copy.x += 40.0F;
    copy.y += 40.0F;
    if (!copy.parameter.empty()) {
        copy.parameter += "_" + std::to_string(copy.guid);
    }
    const uint64_t newGuid = copy.guid;
    graph_.nodes.push_back(std::move(copy));
    ed::SetNodePosition(makeNodeId(newGuid), ImVec2{graph_.nodes.back().x, graph_.nodes.back().y});
    selectedNodeGuid_ = newGuid;
    dirty_ = true;
    previewDirty_ = true;
    needsCompile_ = realtime_;
}

void MaterialEditorWindow::convertNodeToParameter(const uint64_t guid) {
    materials::GraphNode* node = findNode(guid);
    if (node == nullptr) {
        return;
    }
    if (node->typeId == "Constant") {
        node->typeId = "ScalarParameter";
        node->parameter = "Scalar_" + std::to_string(node->guid);
    } else if (node->typeId == "Constant3Vector") {
        node->typeId = "VectorParameter";
        node->parameter = "Vector_" + std::to_string(node->guid);
    } else if (node->typeId == "TextureSample") {
        node->typeId = "TextureSampleParameter2D";
        node->parameter = "Texture_" + std::to_string(node->guid);
    } else {
        return;
    }
    dirty_ = true;
    previewDirty_ = true;
    needsCompile_ = realtime_;
}

void MaterialEditorWindow::alignSelectedNodes() {
    const int count = ed::GetSelectedObjectCount();
    if (count < 2) {
        return;
    }
    std::vector<ed::NodeId> sel(static_cast<size_t>(count));
    const int n = ed::GetSelectedNodes(sel.data(), count);
    if (n < 2) {
        return;
    }
    float avgY = 0.0F;
    for (int i = 0; i < n; ++i) {
        avgY += ed::GetNodePosition(sel[static_cast<size_t>(i)]).y;
    }
    avgY /= static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
        const ImVec2 pos = ed::GetNodePosition(sel[static_cast<size_t>(i)]);
        ed::SetNodePosition(sel[static_cast<size_t>(i)], ImVec2{pos.x, avgY});
        const uint64_t guid = decodeNodeGuid(sel[static_cast<size_t>(i)]);
        if (materials::GraphNode* node = findNode(guid)) {
            node->y = avgY;
        }
    }
    dirty_ = true;
}

void MaterialEditorWindow::handleCanvasShortcuts() {
    if (ImGui::GetIO().WantTextInput || !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const char* spawnType = nullptr;
        if (ImGui::IsKeyDown(ImGuiKey_1)) {
            spawnType = "Constant";
        } else if (ImGui::IsKeyDown(ImGuiKey_2)) {
            spawnType = "Constant2Vector";
        } else if (ImGui::IsKeyDown(ImGuiKey_3)) {
            spawnType = "Constant3Vector";
        } else if (ImGui::IsKeyDown(ImGuiKey_4)) {
            spawnType = "Constant4Vector";
        } else if (ImGui::IsKeyDown(ImGuiKey_S)) {
            spawnType = "ScalarParameter";
        } else if (ImGui::IsKeyDown(ImGuiKey_V)) {
            spawnType = "VectorParameter";
        } else if (ImGui::IsKeyDown(ImGuiKey_T)) {
            spawnType = "TextureSample";
        } else if (ImGui::IsKeyDown(ImGuiKey_U)) {
            spawnType = "TextureCoordinate";
        } else if (ImGui::IsKeyDown(ImGuiKey_M)) {
            spawnType = "Multiply";
        } else if (ImGui::IsKeyDown(ImGuiKey_A)) {
            spawnType = "Add";
        } else if (ImGui::IsKeyDown(ImGuiKey_D) && !io.KeyCtrl) {
            spawnType = "Divide";
        } else if (ImGui::IsKeyDown(ImGuiKey_L)) {
            spawnType = "Lerp";
        } else if (ImGui::IsKeyDown(ImGuiKey_O)) {
            spawnType = "OneMinus";
        } else if (ImGui::IsKeyDown(ImGuiKey_E)) {
            spawnType = "Power";
        } else if (ImGui::IsKeyDown(ImGuiKey_P)) {
            spawnType = "Panner";
        }
        if (spawnType != nullptr) {
            const ImVec2 canvasPos = ed::ScreenToCanvas(ImGui::GetMousePos());
            (void)spawnNode(spawnType, canvasPos.x, canvasPos.y);
        }
    }

    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        if (ed::GetSelectedObjectCount() > 0) {
            ed::NavigateToSelection();
        } else {
            ed::NavigateToContent();
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) {
        alignSelectedNodes();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_P, false) && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        selectedNodeGuid_ != materials::kMainNodeGuid) {
        previewNodeGuid_ = previewNodeGuid_ == selectedNodeGuid_ ? 0 : selectedNodeGuid_;
        previewDirty_ = true;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false) && selectedNodeGuid_ != materials::kMainNodeGuid) {
        duplicateNode(selectedNodeGuid_);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
        paletteSpawnX_ = ImGui::GetMousePos().x;
        paletteSpawnY_ = ImGui::GetMousePos().y;
        hasPendingWire_ = false;
        focusPaletteSearch_ = true;
        ed::Suspend();
        ImGui::OpenPopup("MatNodePalette");
        ed::Resume();
    }
}

void MaterialEditorWindow::drawToolbar(Runtime& runtime) {
    const auto names = runtime.materialAssetNames();
    ImGui::SetNextItemWidth(220.0F);
    const char* comboPreview = activeAssetName_.empty() ? "Select material..." : activeAssetName_.c_str();
    if (ImGui::BeginCombo("##MatAsset", comboPreview)) {
        for (const std::string& name : names) {
            const bool selected = name == activeAssetName_;
            const bool isInst = runtime.findMaterialInstance(name) != nullptr;
            const std::string label = (isInst ? "[MI] " : "[MAT] ") + name;
            if (ImGui::Selectable(label.c_str(), selected)) {
                loadAsset(runtime, name);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    if (actionButton("Save") && loaded_) {
        saveCurrent(runtime);
    }
    ImGui::SameLine();
    if (actionButton("Apply") && loaded_) {
        if (activeIsInstance_) {
            runtime.applyShaders();
            lastStatus_ = "Instance applied";
        } else {
            compileCurrent(runtime, true);
        }
    }
    ImGui::SameLine();
    ImGui::Checkbox("Realtime", &realtime_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(86.0F);
    const char* meshes[] = {"Sphere", "Cube", "Plane"};
    if (ImGui::Combo("##PreviewMesh", &previewMeshIndex_, meshes, 3)) {
        previewDirty_ = true;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Orbit", &previewAutoOrbit_);
    ImGui::SameLine();
    if (ImGui::Checkbox("Grid", &previewShowGrid_)) {
        previewDirty_ = true;
    }
    if (!activeIsInstance_ && loaded_) {
        ImGui::SameLine();
        if (actionButton("Frame")) {
            pendingFit_ = true;
        }
        ImGui::SameLine();
        if (actionButton("Shader Code")) {
            compileCurrent(runtime, false);
            showShaderCode_ = true;
        }
    }

    if (loaded_ && !activeIsInstance_) {
        ImGui::SameLine();
        ImGui::TextDisabled("nodes:%u emit:%u ubo:%uB tex:%u %.2fms",
                            lastStats_.nodeCount,
                            lastStats_.emittedNodeCount,
                            lastStats_.uniformBytes,
                            lastStats_.textureSamples,
                            lastStats_.compileMs);
    }
    if (!lastStatus_.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(lastCompileOk_ ? ImColor(palette::kPlayGreen).Value
                                          : ImColor(palette::kStopRed).Value,
                           "%s",
                           lastStatus_.c_str());
    }
    if (dirty_) {
        ImGui::SameLine();
        ImGui::TextDisabled("*");
    }
}

void MaterialEditorWindow::drawPreviewPane(Runtime& runtime, const float width, const float height) {
    ImGui::BeginChild("##MatPreviewPane", ImVec2{width, height}, true, ImGuiWindowFlags_NoScrollbar);
    if (!loaded_) {
        ImGui::TextDisabled("No material loaded");
        ImGui::EndChild();
        return;
    }
    updatePreview(runtime, ImGui::GetIO().DeltaTime);
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float side = std::max(64.0F, std::min(avail.x, avail.y - 2.0F));
    const float offsetX = (avail.x - side) * 0.5F;
    if (offsetX > 0.0F) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offsetX);
    }
    const ImTextureID gpuTex =
        (previewNodeGuid_ == 0 && gpuPreview_ && gpuPreview_->ready())
            ? reinterpret_cast<ImTextureID>(gpuPreview_->descriptor())
            : 0;
    const ImTextureID tex = gpuTex != 0 ? gpuTex : (preview_ ? preview_->textureId() : 0);
    if (tex != 0) {
        ImGui::Image(tex, ImVec2{side, side});
        if (ImGui::IsItemHovered()) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                const ImVec2 delta = ImGui::GetIO().MouseDelta;
                if (ImGui::IsKeyDown(ImGuiKey_L)) {
                    previewLightYaw_ += delta.x * 0.015F;
                    previewLightPitch_ = std::clamp(previewLightPitch_ - delta.y * 0.015F, -0.5F, 1.4F);
                } else {
                    previewYaw_ -= delta.x * 0.012F;
                    previewPitch_ = std::clamp(previewPitch_ + delta.y * 0.012F, -1.2F, 1.2F);
                    previewAutoOrbit_ = false;
                }
                previewDirty_ = true;
            }
            const float wheel = ImGui::GetIO().MouseWheel;
            if (std::abs(wheel) > 0.001F) {
                previewDist_ = std::clamp(previewDist_ - wheel * 0.2F, 1.4F, 5.5F);
                previewDirty_ = true;
            }
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                previewYaw_ = 0.65F;
                previewPitch_ = 0.35F;
                previewDist_ = 2.65F;
                previewLightYaw_ = 0.65F;
                previewLightPitch_ = 0.80F;
                previewDirty_ = true;
            }
        }
    } else {
        ImGui::TextDisabled("Preview unavailable");
    }
    if (previewNodeGuid_ != 0) {
        ImGui::SetCursorPos(ImVec2{8.0F, 8.0F});
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.18F, 0.34F, 0.54F, 0.92F});
        std::string label = "PREVIEWING #" + std::to_string(previewNodeGuid_) + " [Stop]";
        if (actionButton(label.c_str())) {
            previewNodeGuid_ = 0;
            previewDirty_ = true;
        }
        ImGui::PopStyleColor();
    } else if (!lastErrors_.empty()) {
        ImGui::SetCursorPos(ImVec2{8.0F, 8.0F});
        ImGui::TextColored(ImColor(palette::kStopRed).Value, "%zu compile error(s)", lastErrors_.size());
    }
    ImGui::EndChild();
}

void MaterialEditorWindow::drawNodeContextPalette() {
    ed::Suspend();
    if (ed::ShowBackgroundContextMenu()) {
        paletteSpawnX_ = ImGui::GetMousePos().x;
        paletteSpawnY_ = ImGui::GetMousePos().y;
        hasPendingWire_ = false;
        focusPaletteSearch_ = true;
        ImGui::OpenPopup("MatNodePalette");
    }
    if (ImGui::BeginPopup("MatNodePalette")) {
        ImGui::SetNextItemWidth(240.0F);
        if (focusPaletteSearch_) {
            ImGui::SetKeyboardFocusHere();
            focusPaletteSearch_ = false;
        }
        ImGui::InputTextWithHint("##PaletteSearch", "Search expressions...", paletteSearch_.data(),
                                 paletteSearch_.size());
        const std::string query = toLower(paletteSearch_.data());
        ImGui::Separator();
        ImGui::BeginChild("##PaletteList", ImVec2{280.0F, 320.0F});

        std::map<std::string, std::vector<const materials::ExprDesc*>> grouped;
        for (const materials::ExprDesc& desc : materials::expressionCatalog()) {
            if (std::string_view{desc.typeId} == materials::kMainNodeType) {
                continue;
            }
            if (hasPendingWire_) {
                if (pendingWireIsOutput_ && desc.inputs.empty()) {
                    continue;
                }
                if (!pendingWireIsOutput_ && desc.outputs.empty()) {
                    continue;
                }
            }
            if (!query.empty()) {
                const std::string haystack =
                    toLower(std::string(desc.title) + " " + desc.category + " " + desc.keywords + " " + desc.typeId);
                if (haystack.find(query) == std::string::npos) {
                    continue;
                }
            }
            grouped[desc.category].push_back(&desc);
        }

        for (const auto& [cat, items] : grouped) {
            const ImGuiTreeNodeFlags flags = query.empty() && !hasPendingWire_ ? ImGuiTreeNodeFlags_None
                                                                               : ImGuiTreeNodeFlags_DefaultOpen;
            if (ImGui::TreeNodeEx(cat.c_str(), flags)) {
                for (const materials::ExprDesc* desc : items) {
                    ImGui::PushID(desc->typeId);
                    if (ImGui::Selectable(desc->title)) {
                        const ImVec2 canvasPos = ed::ScreenToCanvas(ImVec2{paletteSpawnX_, paletteSpawnY_});
                        const uint64_t newGuid = spawnNode(desc->typeId, canvasPos.x, canvasPos.y);
                        if (hasPendingWire_ && newGuid != 0) {
                            if (pendingWireIsOutput_ && !desc->inputs.empty()) {
                                graph_.edges.push_back(materials::GraphEdge{
                                    .fromGuid = pendingWireGuid_,
                                    .fromPin = pendingWirePin_,
                                    .toGuid = newGuid,
                                    .toPin = desc->inputs[0].name,
                                });
                            } else if (!pendingWireIsOutput_ && !desc->outputs.empty()) {
                                std::erase_if(graph_.edges, [&](const materials::GraphEdge& e) {
                                    return e.toGuid == pendingWireGuid_ && e.toPin == pendingWirePin_;
                                });
                                graph_.edges.push_back(materials::GraphEdge{
                                    .fromGuid = newGuid,
                                    .fromPin = desc->outputs[0].name,
                                    .toGuid = pendingWireGuid_,
                                    .toPin = pendingWirePin_,
                                });
                            }
                            dirty_ = true;
                            previewDirty_ = true;
                            needsCompile_ = realtime_;
                        }
                        hasPendingWire_ = false;
                        paletteSearch_[0] = '\0';
                        ImGui::CloseCurrentPopup();
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", desc->typeId);
                    }
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    ed::Resume();
}

void MaterialEditorWindow::drawNodeAndLinkContextMenus() {
    ed::Suspend();
    ed::NodeId ctxNode;
    if (ed::ShowNodeContextMenu(&ctxNode)) {
        contextNodeGuid_ = decodeNodeGuid(ctxNode);
        ImGui::OpenPopup("MatNodeCtx");
    }
    if (ImGui::BeginPopup("MatNodeCtx")) {
        if (contextNodeGuid_ != materials::kMainNodeGuid) {
            const bool isPreviewing = previewNodeGuid_ == contextNodeGuid_;
            if (ImGui::MenuItem(isPreviewing ? "Stop Previewing Node (P)" : "Start Previewing Node (P)")) {
                previewNodeGuid_ = isPreviewing ? 0 : contextNodeGuid_;
                previewDirty_ = true;
            }
            if (const materials::GraphNode* n = findNode(contextNodeGuid_)) {
                if (n->typeId == "Constant" || n->typeId == "Constant3Vector" || n->typeId == "TextureSample") {
                    if (ImGui::MenuItem("Convert to Parameter")) {
                        convertNodeToParameter(contextNodeGuid_);
                    }
                }
            }
            if (ImGui::MenuItem("Duplicate Node (Ctrl+D)")) {
                duplicateNode(contextNodeGuid_);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete Node (Del)")) {
                const uint64_t guid = contextNodeGuid_;
                std::erase_if(graph_.nodes, [guid](const materials::GraphNode& n) { return n.guid == guid; });
                std::erase_if(graph_.edges, [guid](const materials::GraphEdge& e) {
                    return e.fromGuid == guid || e.toGuid == guid;
                });
                if (previewNodeGuid_ == guid) {
                    previewNodeGuid_ = 0;
                }
                if (selectedNodeGuid_ == guid) {
                    selectedNodeGuid_ = 0;
                }
                dirty_ = true;
                previewDirty_ = true;
                needsCompile_ = realtime_;
            }
        } else {
            if (ImGui::MenuItem("Stop Node Preview", nullptr, false, previewNodeGuid_ != 0)) {
                previewNodeGuid_ = 0;
                previewDirty_ = true;
            }
        }
        ImGui::EndPopup();
    }

    ed::LinkId ctxLink;
    if (ed::ShowLinkContextMenu(&ctxLink)) {
        const uintptr_t raw = ctxLink.Get();
        if (raw >= kLinkIdBase) {
            contextLinkIndex_ = static_cast<size_t>(raw - kLinkIdBase);
            hasContextLink_ = contextLinkIndex_ < graph_.edges.size();
            if (hasContextLink_) {
                ImGui::OpenPopup("MatLinkCtx");
            }
        }
    }
    if (ImGui::BeginPopup("MatLinkCtx")) {
        if (hasContextLink_ && ImGui::MenuItem("Break Link")) {
            if (contextLinkIndex_ < graph_.edges.size()) {
                graph_.edges.erase(graph_.edges.begin() + static_cast<std::ptrdiff_t>(contextLinkIndex_));
                dirty_ = true;
                previewDirty_ = true;
                needsCompile_ = realtime_;
            }
            hasContextLink_ = false;
        }
        ImGui::EndPopup();
    }
    ed::Resume();
}

void MaterialEditorWindow::drawShaderCodeModal() {
    if (!showShaderCode_) {
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{760.0F, 520.0F}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Generated Slang Shader", &showShaderCode_)) {
        if (actionButton("Copy to Clipboard")) {
            ImGui::SetClipboardText(lastGeneratedSource_.c_str());
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu bytes", lastGeneratedSource_.size());
        ImGui::Separator();
        ImGui::BeginChild("##SlangSourceScroll", ImVec2{0.0F, 0.0F}, false, ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::TextUnformatted(lastGeneratedSource_.empty() ? "(no compiled source)" : lastGeneratedSource_.c_str());
        ImGui::EndChild();
    }
    ImGui::End();
}

void MaterialEditorWindow::drawCanvas(Runtime& runtime) {
    if (context_ == nullptr) {
        return;
    }
    ed::SetCurrentEditor(context_);
    ed::Begin("MaterialGraphCanvas");

    if (pendingPositions_) {
        ed::SetNodePosition(makeNodeId(materials::kMainNodeGuid), ImVec2{560.0F, 80.0F});
        for (const materials::GraphNode& node : graph_.nodes) {
            ed::SetNodePosition(makeNodeId(node.guid), ImVec2{node.x, node.y});
        }
        pendingPositions_ = false;
    }
    if (pendingFit_) {
        ed::NavigateToContent(0.0F);
        pendingFit_ = false;
    }

    const materials::ExprDesc* mainDesc = materials::expressionDesc(materials::kMainNodeType);
    if (mainDesc != nullptr) {
        const bool mainErr = hasErrorForNode(materials::kMainNodeGuid);
        if (mainErr) {
            ed::PushStyleColor(ed::StyleColor_NodeBorder, ImVec4{0.95F, 0.25F, 0.25F, 1.0F});
        }
        ImGui::PushID(0);
        ed::BeginNode(makeNodeId(materials::kMainNodeGuid));
        ImGui::TextColored(exprHeaderColor(mainDesc->color), "%s", mainDesc->title);
        ImGui::Dummy(ImVec2{160.0F, 2.0F});
        for (size_t i = 0; i < mainDesc->inputs.size(); ++i) {
            const materials::PinDesc& pin = mainDesc->inputs[i];
            const bool conn = isInputPinConnected(materials::kMainNodeGuid, pin.name);
            ed::BeginPin(makeInputPinId(materials::kMainNodeGuid, i), ed::PinKind::Input);
            drawPinSocket(pinColor(pin.type), conn);
            ImGui::SameLine(0.0F, 5.0F);
            ImGui::TextColored(conn ? pinColor(pin.type) : ImVec4{0.72F, 0.72F, 0.76F, 1.0F}, "%s", pin.name);
            ed::EndPin();
        }
        ed::EndNode();
        ImGui::PopID();
        if (mainErr) {
            ed::PopStyleColor();
        }
    }

    for (materials::GraphNode& node : graph_.nodes) {
        const materials::ExprDesc* desc = materials::expressionDesc(node.typeId);
        const bool nodeErr = hasErrorForNode(node.guid);
        const bool isPreviewing = previewNodeGuid_ == node.guid;
        if (nodeErr) {
            ed::PushStyleColor(ed::StyleColor_NodeBorder, ImVec4{0.95F, 0.25F, 0.25F, 1.0F});
        } else if (isPreviewing) {
            ed::PushStyleColor(ed::StyleColor_NodeBorder, ImVec4{0.35F, 0.70F, 1.0F, 1.0F});
        }
        ImGui::PushID(static_cast<int>(node.guid));
        ed::BeginNode(makeNodeId(node.guid));
        if (desc != nullptr) {
            const std::string title = node.parameter.empty() ? std::string(desc->title) : node.parameter;
            ImGui::TextColored(exprHeaderColor(desc->color), "%s", title.c_str());
            if (isPreviewing) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{0.35F, 0.70F, 1.0F, 1.0F}, "[P]");
            }

            if (node.values.size() == 1 && (node.typeId == "Constant" || node.typeId == "ScalarParameter")) {
                ImGui::SetNextItemWidth(116.0F);
                bool ch = false;
                if (node.hasRange) {
                    ch = ImGui::SliderFloat("##val", node.values.data(), node.minValue, node.maxValue);
                } else {
                    ch = ImGui::DragFloat("##val", node.values.data(), 0.01F);
                }
                if (ch) {
                    dirty_ = true;
                    previewDirty_ = true;
                    needsCompile_ = realtime_;
                }
            } else if (node.values.size() == 2 && node.typeId == "Constant2Vector") {
                ImGui::SetNextItemWidth(124.0F);
                if (ImGui::DragFloat2("##val", node.values.data(), 0.01F)) {
                    dirty_ = true;
                    previewDirty_ = true;
                    needsCompile_ = realtime_;
                }
            } else if (node.values.size() == 3 &&
                       (node.typeId == "Constant3Vector" || node.typeId == "VectorParameter" || node.typeId == "Vector3Parameter")) {
                ImGui::SetNextItemWidth(176.0F);
                if (ImGui::ColorEdit3("##val", node.values.data(),
                                      ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel)) {
                    dirty_ = true;
                    previewDirty_ = true;
                    needsCompile_ = realtime_;
                }
                ImGui::SameLine(0.0F, 6.0F);
                ImGui::TextDisabled("%.2f %.2f %.2f", node.values[0], node.values[1], node.values[2]);
            } else if (node.values.size() == 4 && node.typeId == "Constant4Vector") {
                ImGui::SetNextItemWidth(124.0F);
                if (ImGui::ColorEdit4("##val", node.values.data(),
                                      ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel)) {
                    dirty_ = true;
                    previewDirty_ = true;
                    needsCompile_ = realtime_;
                }
            } else if (node.typeId == "StaticSwitch") {
                bool sw = !node.values.empty() && node.values[0] > 0.5F;
                if (ImGui::Checkbox("Enabled", &sw)) {
                    node.values = {sw ? 1.0F : 0.0F};
                    dirty_ = true;
                    previewDirty_ = true;
                    needsCompile_ = realtime_;
                }
            } else if (node.typeId.find("Texture") != std::string::npos) {
                const ImTextureID thumb = texCache_ ? texCache_->ensureThumb(runtime, node.texture) : 0;
                if (thumb != 0) {
                    ImGui::Image(thumb, ImVec2{static_cast<float>(kThumbSize), static_cast<float>(kThumbSize)});
                } else {
                    ImGui::Button("Drop TEX here", ImVec2{static_cast<float>(kThumbSize), 52.0F});
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ONORA_TEXTURE_ASSET")) {
                        node.texture = static_cast<const char*>(payload->Data);
                        dirty_ = true;
                        previewDirty_ = true;
                        needsCompile_ = realtime_;
                    }
                    ImGui::EndDragDropTarget();
                }
                if (!node.texture.empty()) {
                    const std::string fname = std::filesystem::path(node.texture).filename().string();
                    ImGui::TextDisabled("%s", fname.c_str());
                }
            }

            const float nodeBodyW = 176.0F;
            const ImVec2 rowStart = ImGui::GetCursorScreenPos();
            const size_t rows = std::max(desc->inputs.size(), desc->outputs.size());
            const float rowH = ImGui::GetTextLineHeight() + 4.0F;
            for (size_t i = 0; i < rows; ++i) {
                const float y = rowStart.y + static_cast<float>(i) * rowH;
                if (i < desc->inputs.size()) {
                    const materials::PinDesc& pin = desc->inputs[i];
                    const bool conn = isInputPinConnected(node.guid, pin.name);
                    ImGui::SetCursorScreenPos(ImVec2{rowStart.x, y});
                    ed::BeginPin(makeInputPinId(node.guid, i), ed::PinKind::Input);
                    drawPinSocket(pinColor(pin.type), conn);
                    ImGui::SameLine(0.0F, 4.0F);
                    ImGui::TextColored(pinColor(pin.type), "%s", pin.name);
                    ed::EndPin();
                }
                if (i < desc->outputs.size()) {
                    const materials::PinDesc& pin = desc->outputs[i];
                    const bool conn = isOutputPinConnected(node.guid, pin.name);
                    const float textW = ImGui::CalcTextSize(pin.name).x;
                    const float pinW = textW + 16.0F;
                    ImGui::SetCursorScreenPos(ImVec2{rowStart.x + nodeBodyW - pinW, y});
                    ed::BeginPin(makeOutputPinId(node.guid, i), ed::PinKind::Output);
                    ImGui::TextColored(pinColor(pin.type), "%s", pin.name);
                    ImGui::SameLine(0.0F, 4.0F);
                    drawPinSocket(pinColor(pin.type), conn);
                    ed::EndPin();
                }
            }
            ImGui::SetCursorScreenPos(ImVec2{rowStart.x, rowStart.y + static_cast<float>(rows) * rowH});
            ImGui::Dummy(ImVec2{nodeBodyW, 1.0F});
        } else {
            ImGui::TextColored(ImVec4{0.95F, 0.3F, 0.3F, 1.0F}, "Unknown: %s", node.typeId.c_str());
        }
        ed::EndNode();
        ImGui::PopID();
        if (nodeErr || isPreviewing) {
            ed::PopStyleColor();
        }
        const ImVec2 pos = ed::GetNodePosition(makeNodeId(node.guid));
        node.x = pos.x;
        node.y = pos.y;
    }

    for (size_t i = 0; i < graph_.edges.size(); ++i) {
        const materials::GraphEdge& edge = graph_.edges[i];
        const materials::ExprDesc* fromDesc = edge.fromGuid == materials::kMainNodeGuid
                                                  ? materials::expressionDesc(materials::kMainNodeType)
                                                  : (findNode(edge.fromGuid) != nullptr
                                                         ? materials::expressionDesc(findNode(edge.fromGuid)->typeId)
                                                         : nullptr);
        const materials::ExprDesc* toDesc = edge.toGuid == materials::kMainNodeGuid
                                                ? materials::expressionDesc(materials::kMainNodeType)
                                                : (findNode(edge.toGuid) != nullptr
                                                       ? materials::expressionDesc(findNode(edge.toGuid)->typeId)
                                                       : nullptr);
        if (fromDesc == nullptr || toDesc == nullptr) {
            continue;
        }
        const int fromIdx = findPinIndex(fromDesc->outputs, edge.fromPin);
        const int toIdx = findPinIndex(toDesc->inputs, edge.toPin);
        if (fromIdx < 0 || toIdx < 0) {
            continue;
        }
        const ImVec4 color = pinColor(fromDesc->outputs[static_cast<size_t>(fromIdx)].type);
        ed::Link(makeLinkId(i),
                 makeOutputPinId(edge.fromGuid, static_cast<size_t>(fromIdx)),
                 makeInputPinId(edge.toGuid, static_cast<size_t>(toIdx)),
                 color,
                 2.2F);
    }

    if (ed::BeginCreate()) {
        ed::PinId a;
        ed::PinId b;
        if (ed::QueryNewLink(&a, &b)) {
            ResolvedPin pa;
            ResolvedPin pb;
            if (resolvePinId(graph_, a, pa) && resolvePinId(graph_, b, pb) &&
                pa.isOutput != pb.isOutput && pa.guid != pb.guid) {
                const ResolvedPin& outPin = pa.isOutput ? pa : pb;
                const ResolvedPin& inPin = pa.isOutput ? pb : pa;
                if (pinsCompatible(outPin.type, inPin.type)) {
                    if (ed::AcceptNewItem()) {
                        std::erase_if(graph_.edges, [&](const materials::GraphEdge& e) {
                            return e.toGuid == inPin.guid && e.toPin == inPin.name;
                        });
                        graph_.edges.push_back(materials::GraphEdge{
                            .fromGuid = outPin.guid,
                            .fromPin = outPin.name,
                            .toGuid = inPin.guid,
                            .toPin = inPin.name,
                        });
                        dirty_ = true;
                        previewDirty_ = true;
                        needsCompile_ = realtime_;
                    }
                } else {
                    ed::RejectNewItem(ImVec4{0.95F, 0.25F, 0.25F, 1.0F}, 2.0F);
                }
            }
        }
        ed::PinId dropPin;
        if (ed::QueryNewNode(&dropPin)) {
            ResolvedPin p;
            if (resolvePinId(graph_, dropPin, p) && ed::AcceptNewItem()) {
                pendingWireGuid_ = p.guid;
                pendingWirePin_ = p.name;
                pendingWireIsOutput_ = p.isOutput;
                hasPendingWire_ = true;
                paletteSpawnX_ = ImGui::GetMousePos().x;
                paletteSpawnY_ = ImGui::GetMousePos().y;
                focusPaletteSearch_ = true;
                ed::Suspend();
                ImGui::OpenPopup("MatNodePalette");
                ed::Resume();
            }
        }
    }
    ed::EndCreate();

    if (ed::BeginDelete()) {
        ed::LinkId linkId;
        while (ed::QueryDeletedLink(&linkId)) {
            if (ed::AcceptDeletedItem()) {
                const uintptr_t raw = linkId.Get();
                if (raw >= kLinkIdBase) {
                    const size_t idx = static_cast<size_t>(raw - kLinkIdBase);
                    if (idx < graph_.edges.size()) {
                        graph_.edges.erase(graph_.edges.begin() + static_cast<std::ptrdiff_t>(idx));
                        dirty_ = true;
                        previewDirty_ = true;
                        needsCompile_ = realtime_;
                    }
                }
            }
        }
        ed::NodeId nodeId;
        while (ed::QueryDeletedNode(&nodeId)) {
            const uint64_t guid = decodeNodeGuid(nodeId);
            if (guid == materials::kMainNodeGuid) {
                ed::RejectDeletedItem();
            } else if (ed::AcceptDeletedItem()) {
                std::erase_if(graph_.nodes, [guid](const materials::GraphNode& n) { return n.guid == guid; });
                std::erase_if(graph_.edges, [guid](const materials::GraphEdge& e) {
                    return e.fromGuid == guid || e.toGuid == guid;
                });
                if (previewNodeGuid_ == guid) {
                    previewNodeGuid_ = 0;
                }
                if (selectedNodeGuid_ == guid) {
                    selectedNodeGuid_ = 0;
                }
                dirty_ = true;
                previewDirty_ = true;
                needsCompile_ = realtime_;
            }
        }
    }
    ed::EndDelete();

    const int selectedCount = ed::GetSelectedObjectCount();
    if (selectedCount > 0) {
        std::vector<ed::NodeId> sel(static_cast<size_t>(selectedCount));
        const int n = ed::GetSelectedNodes(sel.data(), selectedCount);
        if (n > 0) {
            selectedNodeGuid_ = decodeNodeGuid(sel[0]);
        }
    }

    handleCanvasShortcuts();
    drawNodeContextPalette();
    drawNodeAndLinkContextMenus();
    ed::End();

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ONORA_TEXTURE_ASSET")) {
            const std::string path{static_cast<const char*>(payload->Data)};
            ed::SetCurrentEditor(context_);
            const ImVec2 canvasPos = ed::ScreenToCanvas(ImGui::GetMousePos());
            const uint64_t newGuid = spawnNode("TextureSample", canvasPos.x, canvasPos.y);
            if (materials::GraphNode* n = findNode(newGuid)) {
                n->texture = path;
            }
            dirty_ = true;
            previewDirty_ = true;
            needsCompile_ = realtime_;
        }
        ImGui::EndDragDropTarget();
    }
}

void MaterialEditorWindow::drawMainDetails() {
    ImGui::SeparatorText("Material Properties");
    const char* blendItems[] = {"Opaque", "Masked", "Translucent", "Additive"};
    int blendIdx = static_cast<int>(graph_.props.blendMode);
    ImGui::TextDisabled("Blend Mode");
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::Combo("##BlendMode", &blendIdx, blendItems, 4)) {
        graph_.props.blendMode = static_cast<materials::BlendMode>(blendIdx);
        dirty_ = true;
        previewDirty_ = true;
        needsCompile_ = realtime_;
    }

    const char* shadingItems[] = {"DefaultLit", "Unlit"};
    int shadingIdx = static_cast<int>(graph_.props.shadingModel);
    ImGui::TextDisabled("Shading Model");
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::Combo("##ShadingModel", &shadingIdx, shadingItems, 2)) {
        graph_.props.shadingModel = static_cast<materials::ShadingModel>(shadingIdx);
        dirty_ = true;
        previewDirty_ = true;
        needsCompile_ = realtime_;
    }

    if (ImGui::Checkbox("Two Sided", &graph_.props.twoSided)) {
        dirty_ = true;
        previewDirty_ = true;
        needsCompile_ = realtime_;
    }

    ImGui::SeparatorText("Main Pin Constants");
    const materials::ExprDesc* mainDesc = materials::expressionDesc(materials::kMainNodeType);
    if (mainDesc == nullptr) {
        return;
    }
    for (const materials::PinDesc& pin : mainDesc->inputs) {
        if (isInputPinConnected(materials::kMainNodeGuid, pin.name)) {
            continue;
        }
        auto it = std::ranges::find_if(graph_.mainConstants,
                                       [&pin](const materials::MainPinConstant& c) { return c.pin == pin.name; });
        ImGui::PushID(pin.name);
        if (it == graph_.mainConstants.end()) {
            if (actionButton("+", 24.0F)) {
                graph_.mainConstants.push_back(materials::MainPinConstant{
                    .pin = pin.name,
                    .values = mainPinDefaultValues(pin.name),
                });
                dirty_ = true;
                previewDirty_ = true;
                needsCompile_ = realtime_;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%s", pin.name);
        } else {
            bool changed = false;
            if (it->values.size() == 3) {
                changed = ImGui::ColorEdit3(pin.name, it->values.data());
            } else if (it->values.size() == 1) {
                changed = ImGui::DragFloat(pin.name, it->values.data(), 0.01F, 0.0F, 1.0F);
            }
            ImGui::SameLine();
            if (actionButton("x", 24.0F, true)) {
                graph_.mainConstants.erase(it);
                changed = true;
            }
            if (changed) {
                dirty_ = true;
                previewDirty_ = true;
                needsCompile_ = realtime_;
            }
        }
        ImGui::PopID();
    }
}

void MaterialEditorWindow::drawNodeDetails(materials::GraphNode& node) {
    ImGui::SeparatorText("Node");
    ImGui::TextDisabled("GUID: %llu  Type: %s", static_cast<unsigned long long>(node.guid), node.typeId.c_str());

    const bool isPreviewing = previewNodeGuid_ == node.guid;
    if (fullWidthButton(isPreviewing ? "Stop Previewing" : "Preview Node")) {
        previewNodeGuid_ = isPreviewing ? 0 : node.guid;
        previewDirty_ = true;
    }
    if ((node.typeId == "Constant" || node.typeId == "Constant3Vector" || node.typeId == "TextureSample") &&
        fullWidthButton("To Parameter")) {
        convertNodeToParameter(node.guid);
    }

    if (hasErrorForNode(node.guid)) {
        ImGui::TextColored(ImVec4{0.95F, 0.35F, 0.32F, 1.0F}, "%s", firstErrorForNode(node.guid).c_str());
    }

    std::array<char, 128> paramBuf{};
    copyToBuf(paramBuf.data(), paramBuf.size(), node.parameter);
    if (ImGui::InputText("Parameter", paramBuf.data(), paramBuf.size())) {
        node.parameter = paramBuf.data();
        dirty_ = true;
        needsCompile_ = realtime_;
    }

    std::array<char, 128> groupBuf{};
    copyToBuf(groupBuf.data(), groupBuf.size(), node.group);
    if (ImGui::InputText("Group", groupBuf.data(), groupBuf.size())) {
        node.group = groupBuf.data();
        dirty_ = true;
    }

    if (ImGui::DragFloat("Sort Priority", &node.sortPriority, 0.5F)) {
        dirty_ = true;
    }

    if (ImGui::Checkbox("Has Range", &node.hasRange)) {
        dirty_ = true;
    }
    if (node.hasRange) {
        if (ImGui::DragFloat("Min", &node.minValue, 0.01F)) {
            dirty_ = true;
        }
        if (ImGui::DragFloat("Max", &node.maxValue, 0.01F)) {
            dirty_ = true;
        }
    }

    if (!node.values.empty()) {
        ImGui::SeparatorText("Value");
        bool changed = false;
        if (node.values.size() == 1) {
            if (node.hasRange) {
                changed = ImGui::SliderFloat("X", node.values.data(), node.minValue, node.maxValue);
            } else {
                changed = ImGui::DragFloat("X", node.values.data(), 0.01F);
            }
        } else if (node.values.size() == 2) {
            changed = ImGui::DragFloat2("XY", node.values.data(), 0.01F);
        } else if (node.values.size() == 3) {
            changed = ImGui::ColorEdit3("RGB", node.values.data());
        } else if (node.values.size() == 4) {
            changed = ImGui::ColorEdit4("RGBA", node.values.data());
        }
        if (changed) {
            dirty_ = true;
            previewDirty_ = true;
            needsCompile_ = realtime_;
        }
    }

    if (node.typeId.find("Texture") != std::string::npos) {
        ImGui::SeparatorText("Texture");
        std::array<char, 256> texBuf{};
        copyToBuf(texBuf.data(), texBuf.size(), node.texture);
        if (ImGui::InputText("Path", texBuf.data(), texBuf.size())) {
            node.texture = texBuf.data();
            dirty_ = true;
            previewDirty_ = true;
            needsCompile_ = realtime_;
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ONORA_TEXTURE_ASSET")) {
                node.texture = static_cast<const char*>(payload->Data);
                dirty_ = true;
                previewDirty_ = true;
                needsCompile_ = realtime_;
            }
            ImGui::EndDragDropTarget();
        }
        if (ImGui::Checkbox("sRGB", &node.srgb)) {
            dirty_ = true;
            previewDirty_ = true;
            needsCompile_ = realtime_;
        }
    }

    if (node.typeId == "Custom" || node.typeId == "HelperCode" || node.typeId == "CustomSurface" ||
        node.typeId == "CustomVertex" || node.typeId == "CustomAlpha") {
        ImGui::SeparatorText("Custom Slang Code");
        if (node.typeId == "Custom") {
            ImGui::TextDisabled("Inputs: a, b (float3), c (float). Return float3.");
        } else if (node.typeId == "HelperCode") {
            ImGui::TextDisabled("Shared Slang helper functions (all stages).");
        } else if (node.typeId == "CustomSurface") {
            ImGui::TextDisabled("Body of void surface(inout Surface s, in Fragment f).");
        } else if (node.typeId == "CustomVertex") {
            ImGui::TextDisabled("Body of void vertex(inout Vertex v).");
        } else if (node.typeId == "CustomAlpha") {
            ImGui::TextDisabled("Body of void alpha(inout Alpha a, Fragment f).");
        }
        std::array<char, 16384> codeBuf{};
        copyToBuf(codeBuf.data(), codeBuf.size(), node.code);
        if (ImGui::InputTextMultiline("##CustomCode", codeBuf.data(), codeBuf.size(), ImVec2{-1.0F, 260.0F},
                                      ImGuiInputTextFlags_AllowTabInput)) {
            node.code = codeBuf.data();
            dirty_ = true;
            needsCompile_ = realtime_;
        }
        if (fullWidthButton("Apply Code")) {
            needsCompile_ = true;
            previewDirty_ = true;
        }
    }
}

void MaterialEditorWindow::drawInstanceDetails(Runtime& runtime) {
    SceneMaterialInstance* instance = runtime.findMaterialInstance(activeAssetName_);
    if (instance == nullptr) {
        ImGui::TextDisabled("Instance missing");
        return;
    }
    ImGui::SeparatorText("Material Instance");
    ImGui::TextDisabled("Parent: %s", instance->parent.c_str());
    if (fullWidthButton("Open Parent Material")) {
        loadAsset(runtime, instance->parent);
        return;
    }

    std::map<std::string, std::vector<const materials::GraphNode*>> groups;
    for (const materials::GraphNode& node : graph_.nodes) {
        if (node.parameter.empty()) {
            continue;
        }
        const std::string gname = node.group.empty() ? "General" : node.group;
        groups[gname].push_back(&node);
    }

    for (auto& [groupName, nodes] : groups) {
        std::ranges::sort(nodes, [](const materials::GraphNode* a, const materials::GraphNode* b) {
            if (a->sortPriority != b->sortPriority) {
                return a->sortPriority < b->sortPriority;
            }
            return a->parameter < b->parameter;
        });
        if (!ImGui::CollapsingHeader(groupName.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            continue;
        }
        for (const materials::GraphNode* node : nodes) {
            ImGui::PushID(node->parameter.c_str());
            if (node->typeId == "StaticSwitch") {
                SceneShaderFeature* feat = findInstanceFeature(*instance, node->parameter);
                bool overridden = feat != nullptr;
                if (ImGui::Checkbox("##ovr", &overridden)) {
                    if (overridden) {
                        instance->features.push_back(SceneShaderFeature{
                            .name = node->parameter,
                            .value = !node->values.empty() && node->values[0] > 0.5F,
                        });
                    } else {
                        std::erase_if(instance->features, [&](const SceneShaderFeature& f) {
                            return f.name == node->parameter;
                        });
                    }
                    dirty_ = true;
                    previewDirty_ = true;
                    feat = findInstanceFeature(*instance, node->parameter);
                }
                ImGui::SameLine();
                bool val = feat != nullptr ? feat->value : (!node->values.empty() && node->values[0] > 0.5F);
                ImGui::BeginDisabled(feat == nullptr);
                if (ImGui::Checkbox(node->parameter.c_str(), &val) && feat != nullptr) {
                    feat->value = val;
                    dirty_ = true;
                    previewDirty_ = true;
                }
                ImGui::EndDisabled();
            } else if (node->typeId.find("Texture") != std::string::npos) {
                SceneShaderTexture* tex = findInstanceTexture(*instance, node->parameter);
                bool overridden = tex != nullptr;
                if (ImGui::Checkbox("##ovr", &overridden)) {
                    if (overridden) {
                        instance->textures.push_back(SceneShaderTexture{
                            .uniform = node->parameter,
                            .path = node->texture,
                            .srgb = node->srgb,
                        });
                    } else {
                        std::erase_if(instance->textures, [&](const SceneShaderTexture& t) {
                            return t.uniform == node->parameter;
                        });
                    }
                    dirty_ = true;
                    previewDirty_ = true;
                    tex = findInstanceTexture(*instance, node->parameter);
                }
                ImGui::SameLine();
                std::array<char, 256> texBuf{};
                copyToBuf(texBuf.data(), texBuf.size(), tex != nullptr ? tex->path : node->texture);
                ImGui::BeginDisabled(tex == nullptr);
                if (ImGui::InputText(node->parameter.c_str(), texBuf.data(), texBuf.size()) && tex != nullptr) {
                    tex->path = texBuf.data();
                    dirty_ = true;
                    previewDirty_ = true;
                }
                ImGui::EndDisabled();
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ONORA_TEXTURE_ASSET")) {
                        const std::string p{static_cast<const char*>(payload->Data)};
                        if (tex == nullptr) {
                            instance->textures.push_back(SceneShaderTexture{
                                .uniform = node->parameter,
                                .path = p,
                                .srgb = node->srgb,
                            });
                        } else {
                            tex->path = p;
                        }
                        dirty_ = true;
                        previewDirty_ = true;
                    }
                    ImGui::EndDragDropTarget();
                }
            } else {
                SceneShaderParam* param = findInstanceParam(*instance, node->parameter);
                bool overridden = param != nullptr;
                if (ImGui::Checkbox("##ovr", &overridden)) {
                    if (overridden) {
                        instance->params.push_back(SceneShaderParam{
                            .name = node->parameter,
                            .values = node->values,
                        });
                    } else {
                        std::erase_if(instance->params, [&](const SceneShaderParam& p) {
                            return p.name == node->parameter;
                        });
                    }
                    dirty_ = true;
                    previewDirty_ = true;
                    param = findInstanceParam(*instance, node->parameter);
                }
                ImGui::SameLine();
                std::vector<float> tmp = param != nullptr ? param->values : node->values;
                ImGui::BeginDisabled(param == nullptr);
                bool changed = false;
                if (tmp.size() == 1) {
                    if (node->hasRange) {
                        changed = ImGui::SliderFloat(node->parameter.c_str(), tmp.data(), node->minValue,
                                                     node->maxValue);
                    } else {
                        changed = ImGui::DragFloat(node->parameter.c_str(), tmp.data(), 0.01F);
                    }
                } else if (tmp.size() == 2) {
                    changed = ImGui::DragFloat2(node->parameter.c_str(), tmp.data(), 0.01F);
                } else if (tmp.size() == 3) {
                    changed = ImGui::ColorEdit3(node->parameter.c_str(), tmp.data());
                } else if (tmp.size() == 4) {
                    changed = ImGui::ColorEdit4(node->parameter.c_str(), tmp.data());
                }
                if (changed && param != nullptr) {
                    param->values = tmp;
                    dirty_ = true;
                    previewDirty_ = true;
                }
                ImGui::EndDisabled();
                if (param != nullptr) {
                    ImGui::SameLine();
                    if (actionButton("R", 24.0F, true)) {
                        std::erase_if(instance->params, [&](const SceneShaderParam& p) {
                            return p.name == node->parameter;
                        });
                        dirty_ = true;
                        previewDirty_ = true;
                    }
                }
            }
            ImGui::PopID();
        }
    }

    if (groups.empty() && !instance->params.empty()) {
        ImGui::SeparatorText("Instance Overrides");
        for (SceneShaderParam& param : instance->params) {
            ImGui::PushID(param.name.c_str());
            if (param.values.size() == 1) {
                if (ImGui::DragFloat(param.name.c_str(), param.values.data(), 0.01F)) {
                    dirty_ = true;
                }
            } else if (param.values.size() == 3) {
                if (ImGui::ColorEdit3(param.name.c_str(), param.values.data())) {
                    dirty_ = true;
                }
            }
            ImGui::PopID();
        }
    }
}

void MaterialEditorWindow::drawDetailsPanel(Runtime& runtime) {
    if (!loaded_) {
        ImGui::TextDisabled("Select a material asset to edit.");
        return;
    }
    if (activeIsInstance_) {
        drawInstanceDetails(runtime);
        return;
    }
    if (selectedNodeGuid_ != materials::kMainNodeGuid) {
        if (materials::GraphNode* node = findNode(selectedNodeGuid_)) {
            drawNodeDetails(*node);
        } else {
            drawMainDetails();
        }
    } else {
        drawMainDetails();
    }

    if (!lastErrors_.empty()) {
        ImGui::SeparatorText("Errors");
        for (const materials::CompileError& err : lastErrors_) {
            ImGui::TextColored(ImVec4{0.95F, 0.35F, 0.32F, 1.0F},
                               "[%llu] %s",
                               static_cast<unsigned long long>(err.guid),
                               err.message.c_str());
        }
    }
}

void MaterialEditorWindow::draw(Runtime& runtime, bool* open) {
    if (open != nullptr && !*open) {
        return;
    }
    if (!loaded_) {
        const auto names = runtime.materialAssetNames();
        for (const std::string& name : names) {
            const SceneMaterialAsset* asset = runtime.findMaterialAsset(name);
            if (asset != nullptr && !asset->graph.nodes.empty()) {
                loadAsset(runtime, name);
                break;
            }
        }
    }

    ImGui::SetNextWindowSize(ImVec2{1280.0F, 760.0F}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(kMaterialEditorTitle, open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    drawToolbar(runtime);
    ImGui::Separator();

    if (needsCompile_ && realtime_ && loaded_ && !activeIsInstance_) {
        compileCurrent(runtime, false);
    }

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if (activeIsInstance_) {
        const float leftWidth = std::clamp(avail.x * 0.42F, 280.0F, 480.0F);
        drawPreviewPane(runtime, leftWidth, avail.y);
        ImGui::SameLine();
        ImGui::BeginChild("##MatInstanceDetailsPane", ImVec2{avail.x - leftWidth - 6.0F, avail.y}, true);
        drawDetailsPanel(runtime);
        ImGui::EndChild();
    } else {
        const float leftWidth = std::clamp(avail.x * 0.25F, 260.0F, 340.0F);
        const float previewHeight = std::clamp(avail.y * 0.44F, 210.0F, 340.0F);

        ImGui::BeginChild("##MatLeftColumn", ImVec2{leftWidth, avail.y}, false, ImGuiWindowFlags_NoScrollbar);
        drawPreviewPane(runtime, leftWidth, previewHeight);
        ImGui::BeginChild("##MatDetailsPane", ImVec2{leftWidth, avail.y - previewHeight - 4.0F}, true);
        drawDetailsPanel(runtime);
        ImGui::EndChild();
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##MatCanvasPane", ImVec2{avail.x - leftWidth - 6.0F, avail.y}, false);
        drawCanvas(runtime);
        ImGui::EndChild();
    }

    ImGui::End();
    drawShaderCodeModal();
}

}
