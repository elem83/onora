#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "editor/command_palette.hpp"
#include "editor/daemon_client.hpp"
#include "editor/editor_theme.hpp"
#include "editor/material_editor.hpp"
#include "editor/viewport_overlay.hpp"
#include "runtime/application.hpp"
#include "runtime/mesh_primitives.hpp"
#include "runtime/entrypoint.hpp"
#include "runtime/physics_bake.hpp"
#include <simdjson.h>

#include <GLFW/glfw3.h>
#define GLM_ENABLE_EXPERIMENTAL
#include <ImGuizmo.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>
#include <print>
#include <span>
#include <thread>
#include <unordered_map>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <memory>
#include <stb_image.h>
#include <string>
#include <string_view>
#include <vector>

#ifdef BLUTMOND_BACKEND_VULKAN
#include "gfx/backend/vulkan/context_vulkan.hpp"
#include "gfx/backend/vulkan/mapping.hpp"
#include <imgui_impl_vulkan.h>
#endif

namespace {

using onora::editor::SelectionKind;

enum class GizmoTool : uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
};

enum class ToolIcon : uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
};

enum class GreyboxShape : uint8_t {
    None,
    Box,
    Floor,
    Stairs,
    Ramp,
    DoorOpening,
    WindowOpening,
};

constexpr const char* kHierarchyTitle = "HIERARCHY";
constexpr const char* kViewportTitle = "VIEWPORT";
constexpr const char* kInspectorTitle = "INSPECTOR";
constexpr const char* kAssetsTitle = "ASSETS";
constexpr const char* kProfilerTitle = "PROFILER";

auto equalsIgnoreCase(const char a, const char b) -> bool {
    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
}

auto matchesSearch(const std::string_view name, const std::string_view query) -> bool {
    if (query.empty()) {
        return true;
    }
    const bool hasSpace = query.find(' ') != std::string_view::npos;
    if (hasSpace) {
        if (query.size() > name.size()) {
            return false;
        }
        for (size_t i = 0; i + query.size() <= name.size(); ++i) {
            bool ok = true;
            for (size_t j = 0; j < query.size(); ++j) {
                if (!equalsIgnoreCase(name[i + j], query[j])) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                return true;
            }
        }
        return false;
    }

    for (size_t i = 0; i < name.size(); ++i) {
        if (i != 0 && name[i - 1] != ' ') {
            continue;
        }
        if (i + query.size() > name.size()) {
            break;
        }
        bool ok = true;
        for (size_t j = 0; j < query.size(); ++j) {
            if (!equalsIgnoreCase(name[i + j], query[j])) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

void decomposeWorldMatrix(const glm::mat4& m, glm::vec3& position, glm::vec3& rotationDeg, glm::vec3& scale) {
    position = glm::vec3{m[3]};
    glm::vec3 col0{m[0]};
    glm::vec3 col1{m[1]};
    glm::vec3 col2{m[2]};
    scale = {glm::length(col0), glm::length(col1), glm::length(col2)};
    if (scale.x > 1e-5F) {
        col0 /= scale.x;
    }
    if (scale.y > 1e-5F) {
        col1 /= scale.y;
    }
    if (scale.z > 1e-5F) {
        col2 /= scale.z;
    }
    const glm::mat4 rotMat{
        glm::vec4{col0, 0.0F},
        glm::vec4{col1, 0.0F},
        glm::vec4{col2, 0.0F},
        glm::vec4{0.0F, 0.0F, 0.0F, 1.0F},
    };
    float ry = 0.0F;
    float rx = 0.0F;
    float rz = 0.0F;
    glm::extractEulerAngleYXZ(rotMat, ry, rx, rz);
    rotationDeg = glm::degrees(glm::vec3{rx, ry, rz});
}

void setConfigShaderParam(std::vector<onora::SceneShaderParam>& params, const std::string& name,
                          const std::vector<float>& values) {
    for (onora::SceneShaderParam& param : params) {
        if (param.name == name) {
            param.values = values;
            return;
        }
    }
    params.push_back(onora::SceneShaderParam{.name = name, .values = values});
}

auto drawShaderParams(blutmond::ShaderEffect* effect, std::vector<onora::SceneShaderParam>& configParams) -> bool {
    if (effect == nullptr) {
        return false;
    }
    bool changed = false;
    for (const blutmond::ShaderUniform& uniform : effect->uniforms()) {
        if (uniform.components == 0 || uniform.components > 4) {
            continue;
        }
        std::vector<float> values(uniform.components, 0.0F);
        (void)effect->getParam(uniform.name, values.data(), values.size());
        bool edited = false;
        if (uniform.components == 1) {
            edited = ImGui::DragFloat(uniform.name.c_str(), &values[0], 0.01F, 0.0F, 0.0F, "%.3f");
        } else if (uniform.components == 2) {
            edited = ImGui::DragFloat2(uniform.name.c_str(), values.data(), 0.01F, 0.0F, 0.0F, "%.3f");
        } else if (uniform.components == 3) {
            if (uniform.hint == "color") {
                edited = ImGui::ColorEdit3(uniform.name.c_str(), values.data());
            } else {
                edited = ImGui::DragFloat3(uniform.name.c_str(), values.data(), 0.01F, 0.0F, 0.0F, "%.3f");
            }
        } else {
            if (uniform.hint == "color") {
                edited = ImGui::ColorEdit4(uniform.name.c_str(), values.data());
            } else {
                edited = ImGui::DragFloat4(uniform.name.c_str(), values.data(), 0.01F, 0.0F, 0.0F, "%.3f");
            }
        }
        if (edited) {
            (void)effect->setParam(uniform.name, values.data(), values.size());
            setConfigShaderParam(configParams, uniform.name, values);
            changed = true;
        }
    }
    return changed;
}

auto splitParamName(const std::string& name) -> std::pair<std::string, std::string> {
    const size_t dot = name.find('.');
    if (dot == std::string::npos) {
        return {"Base", name};
    }
    return {name.substr(0, dot), name.substr(dot + 1)};
}

auto drawShaderParamsGrouped(blutmond::ShaderEffect* effect, std::vector<onora::SceneShaderParam>& configParams) -> bool {
    if (effect == nullptr) {
        return false;
    }
    std::vector<std::string> groups;
    for (const blutmond::ShaderUniform& uniform : effect->uniforms()) {
        if (uniform.components == 0 || uniform.components > 4) {
            continue;
        }
        const std::string group = splitParamName(uniform.name).first;
        if (std::find(groups.begin(), groups.end(), group) == groups.end()) {
            groups.push_back(group);
        }
    }
    bool changed = false;
    for (const std::string& group : groups) {
        ImGui::PushID(group.c_str());
        if (!ImGui::TreeNodeEx(group.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PopID();
            continue;
        }
        for (const blutmond::ShaderUniform& uniform : effect->uniforms()) {
            if (uniform.components == 0 || uniform.components > 4) {
                continue;
            }
            if (splitParamName(uniform.name).first != group) {
                continue;
            }
            const std::string label = splitParamName(uniform.name).second;
            std::vector<float> values(uniform.components, 0.0F);
            (void)effect->getParam(uniform.name, values.data(), values.size());
            ImGui::PushID(uniform.name.c_str());
            bool edited = false;
            if (uniform.components == 1) {
                edited = ImGui::DragFloat(label.c_str(), &values[0], 0.01F, 0.0F, 0.0F, "%.3f");
            } else if (uniform.components == 2) {
                edited = ImGui::DragFloat2(label.c_str(), values.data(), 0.01F, 0.0F, 0.0F, "%.3f");
            } else if (uniform.components == 3) {
                if (uniform.hint == "color") {
                    edited = ImGui::ColorEdit3(label.c_str(), values.data());
                } else {
                    edited = ImGui::DragFloat3(label.c_str(), values.data(), 0.01F, 0.0F, 0.0F, "%.3f");
                }
            } else {
                if (uniform.hint == "color") {
                    edited = ImGui::ColorEdit4(label.c_str(), values.data());
                } else {
                    edited = ImGui::DragFloat4(label.c_str(), values.data(), 0.01F, 0.0F, 0.0F, "%.3f");
                }
            }
            ImGui::PopID();
            if (edited) {
                (void)effect->setParam(uniform.name, values.data(), values.size());
                setConfigShaderParam(configParams, uniform.name, values);
                changed = true;
            }
        }
        ImGui::TreePop();
        ImGui::PopID();
    }
    return changed;
}

struct ShaderCatalog {
    std::vector<std::string> materialPaths;
    std::vector<std::string> postPaths;
    std::unordered_map<std::string, ShaderFileInfo> info;
};

auto shaderCatalog(const bool refresh = false) -> const ShaderCatalog& {
    static ShaderCatalog catalog;
    if (refresh || (catalog.materialPaths.empty() && catalog.postPaths.empty())) {
        catalog = ShaderCatalog{};
        std::error_code ec;
        const auto scan = [&](const std::filesystem::path& dir, const bool recursive) {
            if (!std::filesystem::is_directory(dir, ec)) {
                return;
            }
            auto handle = [&](const std::filesystem::directory_entry& entry) {
                if (!entry.is_regular_file() || entry.path().extension() != ".slang") {
                    return;
                }
                auto info = blutmond::ShaderSystem::inspectFile(entry.path());
                if (!info) {
                    return;
                }
                const std::string rel = entry.path().generic_string();
                catalog.info[rel] = *info;
                if (info->isMaterialLayer || info->isMaterialLayerBlend) {
                    return;
                }
                if (info->type == blutmond::ShaderType::Post && info->hasPost) {
                    catalog.postPaths.push_back(rel);
                }
                if (info->type == blutmond::ShaderType::Spatial &&
                    (info->hasVertex || info->hasSurface || info->hasAlpha)) {
                    catalog.materialPaths.push_back(rel);
                }
            };
            if (recursive) {
                for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
                    if (ec) {
                        break;
                    }
                    handle(entry);
                }
            } else {
                for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                    if (ec) {
                        break;
                    }
                    handle(entry);
                }
            }
        };
        scan("assets/shaders", false);
        std::ranges::sort(catalog.materialPaths);
        std::ranges::sort(catalog.postPaths);
    }
    return catalog;
}

auto bindingAppliesTo(const onora::SceneShaderBinding& binding, const std::string& entityName) -> bool {
    return std::find(binding.entities.begin(), binding.entities.end(), entityName) != binding.entities.end() ||
           std::find(binding.entities.begin(), binding.entities.end(), "*") != binding.entities.end();
}

auto shaderDisplayName(const std::string& path) -> std::string {
    return std::filesystem::path(path).filename().string();
}

auto drawBaseShaderCombo(std::string& shader, const ShaderCatalog& catalog) -> bool {
    bool changed = false;
    const std::string preview = shader.empty() ? "Built-in material" : shaderDisplayName(shader);
    if (ImGui::BeginCombo("Base Material", preview.c_str())) {
        {
            const bool selected = shader.empty();
            if (ImGui::Selectable("Built-in material", selected)) {
                if (!shader.empty()) {
                    shader.clear();
                    changed = true;
                }
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        for (const std::string& path : catalog.materialPaths) {
            const bool selected = path == shader;
            if (ImGui::Selectable(shaderDisplayName(path).c_str(), selected)) {
                if (shader != path) {
                    shader = path;
                    changed = true;
                }
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

auto drawFeatureToggles(blutmond::ShaderEffect* effect, std::vector<onora::SceneShaderFeature>& features) -> bool {
    if (effect == nullptr || effect->features().empty()) {
        return false;
    }
    bool changed = false;
    ImGui::SeparatorText("Features");
    for (const blutmond::ShaderFeature& feature : effect->features()) {
        bool value = feature.defaultValue;
        const auto it = std::find_if(features.begin(), features.end(),
                                     [&](const onora::SceneShaderFeature& item) { return item.name == feature.name; });
        if (it != features.end()) {
            value = it->value;
        }
        ImGui::PushID(feature.name.c_str());
        if (ImGui::Checkbox(feature.name.c_str(), &value)) {
            if (it != features.end()) {
                it->value = value;
            } else {
                features.push_back(onora::SceneShaderFeature{.name = feature.name, .value = value});
            }
            changed = true;
        }
        ImGui::PopID();
    }
    return changed;
}

auto uniqueAssetName(const onora::Runtime& runtime, const std::string& seed) -> std::string {
    std::string base = seed;
    if (base.empty()) {
        base = "material";
    }
    for (char& ch : base) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (std::isalnum(static_cast<unsigned char>(ch)) == 0 && ch != '_') {
            ch = '_';
        }
    }
    if (base.empty() || std::isdigit(static_cast<unsigned char>(base[0])) != 0) {
        base.insert(base.begin(), 'm');
        base.insert(base.begin() + 1, '_');
    }
    const std::vector<std::string> existing = runtime.materialAssetNames();
    const auto used = [&](const std::string& name) {
        return std::find(existing.begin(), existing.end(), name) != existing.end();
    };
    if (!used(base)) {
        return base;
    }
    for (int n = 2;; ++n) {
        const std::string candidate = base + "_" + std::to_string(n);
        if (!used(candidate)) {
            return candidate;
        }
    }
}

void drawMaterialShaderPanel(onora::Runtime& runtime, const onora::Entity entity,
                             std::string* openInMaterialEditor) {
    onora::editor::sectionLabel("MATERIAL SHADER");
    const onora::World& world = runtime.world();
    const auto* nameComp = world.tryGet<onora::NameComponent>(entity);
    if (nameComp == nullptr) {
        ImGui::TextDisabled("Entity has no name");
        return;
    }
    const std::string entityName = nameComp->name;
    onora::SceneShaders& config = runtime.shaderConfig();
    const ShaderCatalog& catalog = shaderCatalog();

    std::vector<size_t> matches;
    for (size_t i = 0; i < config.bindings.size(); ++i) {
        if (bindingAppliesTo(config.bindings[i], entityName)) {
            matches.push_back(i);
        }
    }

    int removeIdx = -1;
    for (size_t m = 0; m < matches.size(); ++m) {
        const size_t bi = matches[m];
        onora::SceneShaderBinding& binding = config.bindings[bi];
        ImGui::PushID(static_cast<int>(bi));
        bool bindingChanged = false;
        const std::string preview = !binding.materialAsset.empty()
                                        ? "Asset: " + binding.materialAsset
                                        : (binding.shader.empty() ? "Built-in material" : shaderDisplayName(binding.shader));
        if (ImGui::BeginCombo("Material", preview.c_str())) {
            {
                const bool selected = binding.materialAsset.empty();
                if (ImGui::Selectable("Inline material", selected)) {
                    if (!binding.materialAsset.empty()) {
                        onora::SceneMaterialAsset resolved;
                        if (runtime.resolveMaterialAsset(binding.materialAsset, resolved)) {
                            binding.shader = resolved.shader;
                            binding.params = resolved.params;
                            binding.textures = resolved.textures;
                            binding.features = resolved.features;
                        }
                        binding.materialAsset.clear();
                        bindingChanged = true;
                    }
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            for (const std::string& assetName : runtime.materialAssetNames()) {
                const bool selected = binding.materialAsset == assetName;
                if (ImGui::Selectable(assetName.c_str(), selected)) {
                    if (binding.materialAsset != assetName) {
                        binding.materialAsset = assetName;
                        binding.shader.clear();
                        binding.params.clear();
                        binding.textures.clear();
                        binding.features.clear();
                        bindingChanged = true;
                    }
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        blutmond::ShaderEffect* effect = runtime.entityShaderEffect(entity);
        if (!binding.materialAsset.empty()) {
            onora::SceneMaterialInstance* instance = runtime.findMaterialInstance(binding.materialAsset);
            onora::SceneMaterialAsset* assetPtr =
                instance != nullptr ? runtime.findMaterialAsset(instance->parent)
                                    : runtime.findMaterialAsset(binding.materialAsset);
            if (assetPtr == nullptr) {
                ImGui::TextDisabled("Missing material %s '%s'",
                                    instance != nullptr ? "parent for instance" : "asset",
                                    instance != nullptr ? instance->parent.c_str() : binding.materialAsset.c_str());
            } else if (instance != nullptr) {
                onora::SceneMaterialAsset& asset = *assetPtr;
                const bool libraryInstance = runtime.isLibraryMaterialAsset(instance->name);
                ImGui::SeparatorText("Material Instance");
                ImGui::TextDisabled("%s -> %s", instance->name.c_str(), asset.name.c_str());
                bool structuralChanged = false;
                structuralChanged |= drawBaseShaderCombo(asset.shader, catalog);
                structuralChanged |= drawFeatureToggles(effect, asset.features);
                if (structuralChanged) {
                    if (runtime.isLibraryMaterialAsset(asset.name)) {
                        (void)runtime.saveLibraryMaterialAsset(asset.name);
                    }
                    bindingChanged = true;
                }
                if (effect != nullptr) {
                    (void)drawShaderParamsGrouped(effect, instance->params);
                }
                if (libraryInstance && onora::editor::fullWidthButton("Save Material Instance File")) {
                    (void)runtime.saveLibraryMaterialInstance(instance->name);
                }
                if (libraryInstance && onora::editor::fullWidthButton("Save Parent Material File")) {
                    (void)runtime.saveLibraryMaterialAsset(asset.name);
                }
                if (openInMaterialEditor != nullptr && onora::editor::fullWidthButton("Open in Material Editor")) {
                    *openInMaterialEditor = instance->name;
                }
                if (openInMaterialEditor != nullptr && onora::editor::fullWidthButton("Open Parent Graph")) {
                    *openInMaterialEditor = asset.name;
                }
                if (!binding.params.empty()) {
                    if (ImGui::TreeNodeEx("Binding Overrides", ImGuiTreeNodeFlags_DefaultOpen)) {
                        (void)drawShaderParamsGrouped(effect, binding.params);
                        ImGui::TreePop();
                    }
                }
            } else {
                onora::SceneMaterialAsset& asset = *assetPtr;
                const bool libraryAsset = runtime.isLibraryMaterialAsset(asset.name);
                ImGui::SeparatorText("Material Asset");
                ImGui::TextDisabled("Shared asset: %s%s", asset.name.c_str(), libraryAsset ? " (file)" : " (scene)");
                bool structuralChanged = false;
                structuralChanged |= drawBaseShaderCombo(asset.shader, catalog);
                structuralChanged |= drawFeatureToggles(effect, asset.features);
                if (structuralChanged) {
                    if (libraryAsset) {
                        (void)runtime.saveLibraryMaterialAsset(asset.name);
                    }
                    bindingChanged = true;
                }
                if (effect != nullptr) {
                    (void)drawShaderParamsGrouped(effect, asset.params);
                }
                if (libraryAsset && onora::editor::fullWidthButton("Save Material Asset File")) {
                    (void)runtime.saveLibraryMaterialAsset(asset.name);
                }
                if (openInMaterialEditor != nullptr && onora::editor::fullWidthButton("Open in Material Editor")) {
                    *openInMaterialEditor = asset.name;
                }
                if (libraryAsset && onora::editor::fullWidthButton("Create Material Instance")) {
                    const std::string parentName = asset.name;
                    const std::string instanceName = uniqueAssetName(runtime, parentName + "_inst");
                    if (runtime.createMaterialInstance(parentName, instanceName)) {
                        binding.materialAsset = instanceName;
                        binding.shader.clear();
                        binding.params.clear();
                        binding.textures.clear();
                        binding.features.clear();
                        bindingChanged = true;
                    }
                }
                if (!binding.params.empty()) {
                    if (ImGui::TreeNodeEx("Binding Overrides", ImGuiTreeNodeFlags_DefaultOpen)) {
                        (void)drawShaderParamsGrouped(effect, binding.params);
                        ImGui::TreePop();
                    }
                }
            }
        } else {
            bindingChanged |= drawBaseShaderCombo(binding.shader, catalog);
            const auto infoIt = catalog.info.find(binding.shader);
            if (infoIt != catalog.info.end()) {
                const ShaderFileInfo& info = infoIt->second;
                std::string hooks;
                if (info.hasVertex) {
                    hooks += "vertex";
                }
                if (info.hasSurface) {
                    hooks += hooks.empty() ? "surface" : " + surface";
                }
                if (info.hasAlpha) {
                    hooks += hooks.empty() ? "alpha" : " + alpha";
                }
                if (!hooks.empty()) {
                    ImGui::TextDisabled("%s", hooks.c_str());
                }
            }
            bindingChanged |= drawFeatureToggles(effect, binding.features);
            if (effect != nullptr) {
                (void)drawShaderParamsGrouped(effect, binding.params);
            }
            if (onora::editor::fullWidthButton("Save as Material Asset")) {
                onora::SceneMaterialAsset asset;
                asset.name = uniqueAssetName(runtime, entityName);
                asset.shader = binding.shader;
                asset.params = binding.params;
                asset.textures = binding.textures;
                asset.features = binding.features;
                const std::filesystem::path assetPath =
                    std::filesystem::path{"assets/materials"} / (asset.name + ".material.json");
                if (onora::saveMaterialAsset(assetPath, asset)) {
                    binding.materialAsset = asset.name;
                    binding.shader.clear();
                    binding.params.clear();
                    binding.textures.clear();
                    binding.features.clear();
                    runtime.reloadMaterialAssets();
                    bindingChanged = true;
                } else {
                    std::println(stderr, "onora editor: cannot write material asset '{}'", assetPath.string());
                }
            }
        }
        if (onora::editor::fullWidthButton("Remove Material", true)) {
            removeIdx = static_cast<int>(bi);
        }
        ImGui::PopID();
        if (bindingChanged) {
            runtime.reloadShaders();
        }
    }
    if (removeIdx >= 0) {
        onora::SceneShaderBinding& binding = config.bindings[static_cast<size_t>(removeIdx)];
        if (binding.materialAsset.empty() && binding.shader.empty()) {
            config.bindings.erase(config.bindings.begin() + removeIdx);
        } else {
            binding.entities.erase(std::remove(binding.entities.begin(), binding.entities.end(), entityName),
                                   binding.entities.end());
            if (binding.entities.empty() && binding.materials.empty()) {
                config.bindings.erase(config.bindings.begin() + removeIdx);
            }
        }
        runtime.reloadShaders();
    }

    if (matches.empty()) {
        ImGui::TextDisabled("No material shader assigned");
    }
    if (onora::editor::fullWidthButton("+ Add Material Shader")) {
        ImGui::OpenPopup("##addMaterialShader");
    }
    if (ImGui::BeginPopup("##addMaterialShader")) {
        if (catalog.materialPaths.empty()) {
            ImGui::TextDisabled("No material shaders in assets/shaders");
        }
        for (const std::string& path : catalog.materialPaths) {
            if (ImGui::MenuItem(shaderDisplayName(path).c_str())) {
                onora::SceneShaderBinding binding;
                binding.shader = path;
                binding.entities.push_back(entityName);
                config.bindings.push_back(std::move(binding));
                runtime.reloadShaders();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    if (const size_t assetCount = runtime.materialAssetNames().size(); assetCount > 0) {
        ImGui::TextDisabled("%zu material asset(s)", assetCount);
    }
}

void drawPostProcessPanel(onora::Runtime& runtime) {
    onora::editor::sectionLabel("POST PROCESSING");
    onora::SceneShaders& config = runtime.shaderConfig();
    blutmond::ShaderSystem& shaders = runtime.shaders();
    const ShaderCatalog& catalog = shaderCatalog();

    int removeIdx = -1;
    for (size_t pi = 0; pi < config.posts.size(); ++pi) {
        onora::SceneShaderPost& post = config.posts[pi];
        const std::string lookup = post.name.empty() ? std::filesystem::path(post.path).stem().string() : post.name;
        blutmond::ShaderEffect* effect = shaders.findPost(lookup);
        if (effect == nullptr) {
            effect = runtime.postShaderEffect(post.path);
        }
        ImGui::PushID(static_cast<int>(pi));
        const std::string label = post.name.empty() ? lookup : post.name;
        if (ImGui::TreeNode(label.c_str())) {
            ImGui::TextDisabled("%s", post.path.c_str());
            if (effect != nullptr) {
                (void)drawShaderParams(effect, post.params);
            }
            if (onora::editor::fullWidthButton("Remove Post Process", true)) {
                removeIdx = static_cast<int>(pi);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (removeIdx >= 0) {
        config.posts.erase(config.posts.begin() + removeIdx);
        runtime.reloadShaders();
    }
    if (config.posts.empty()) {
        ImGui::TextDisabled("No post processes");
    }
    if (onora::editor::fullWidthButton("+ Add Post Process")) {
        ImGui::OpenPopup("##addPostProcess");
    }
    if (ImGui::BeginPopup("##addPostProcess")) {
        bool anyAvailable = false;
        for (const std::string& path : catalog.postPaths) {
            const bool alreadyUsed =
                std::any_of(config.posts.begin(), config.posts.end(),
                            [&](const onora::SceneShaderPost& post) { return post.path == path; });
            if (alreadyUsed) {
                continue;
            }
            anyAvailable = true;
            if (ImGui::MenuItem(shaderDisplayName(path).c_str())) {
                onora::SceneShaderPost post;
                post.path = path;
                post.name = std::filesystem::path(path).stem().string();
                config.posts.push_back(std::move(post));
                runtime.reloadShaders();
                ImGui::CloseCurrentPopup();
            }
        }
        if (!anyAvailable) {
            ImGui::TextDisabled("No post shaders in assets/shaders");
        }
        ImGui::EndPopup();
    }
    if (onora::editor::fullWidthButton("Reload Shaders")) {
        (void)shaderCatalog(true);
        runtime.reloadShaders();
    }
}

auto editStringField(const char* label, std::string& value) -> bool {
    std::array<char, 128> buf{};
    const size_t n = std::min(value.size(), buf.size() - 1);
    std::memcpy(buf.data(), value.data(), n);
    buf[n] = '\0';
    if (ImGui::InputText(label, buf.data(), buf.size())) {
        value = buf.data();
        return true;
    }
    return false;
}

class EditorApp final : public onora::Application {
   public:
    explicit EditorApp(onora::ApplicationConfig config) : onora::Application(std::move(config)) {}

    ~EditorApp() override {
        if (bakeJob_.thread.joinable()) {
            bakeJob_.thread.join();
        }
    }

    void onInit() override {
        onora::editor::applyEditorTheme(window());
        if (std::filesystem::exists("assets/input.json")) {
            (void)runtime().input().loadConfig("assets/input.json");
        }
        if (const char* sock = std::getenv("ONORA_DAEMON_SOCKET"); sock != nullptr && sock[0] != '\0') {
            daemonClient_.setSocketPath(sock);
        }
        runtime().input().setContextEnabled("Gameplay", false);
        refreshAssetsList();
        if (!runtime().lastLoadError().empty()) {
            showToast("Scene load failed: " + runtime().lastLoadError());
        }
    }

    void onUpdate(const float dt) override {
        pollBakeJob();
        lastDt_ = dt;
        frameHistory_[frameHistoryIndex_] = smoothedFrameMs();
        frameHistoryIndex_ = (frameHistoryIndex_ + 1) % frameHistory_.size();

        if (runtime().physicsRebuildInProgress()) {
            runtime().pollPhysicsRebuild();
            if (runtime().physicsRebuildInProgress()) {
                return;
            }
            runtime().view().resetHistory();
        }

        pollGameModuleWatcher(dt);
        if (!playing_) {
            std::string daemonMsg;
            if (daemonClient_.pollForUpdates(dt, daemonMsg)) {
                refreshAssetsList();
                runtime().reloadMaterialAssets();
                showToast(std::move(daemonMsg));
            }
        }

        if (playing_) {
            if (runtime().input().isActionPressed("Quit")) {
                exitPlayMode();
                return;
            }
            if (!renderViewPaused()) {
                runtime().stepSimulation(dt, true);
            }
        } else {
            runtime().syncDirtyTransforms();
        }
    }

    void onUi() override {
        ImGuizmo::BeginFrame();
        handleGlobalShortcuts();
        drawMenuBar();
        drawSaveAsModal();
        drawToolbarAndDockspace();
        if (showHierarchy_) {
            drawHierarchyPanel();
        }
        drawViewportPanel();
        if (showInspector_) {
            drawInspectorPanel();
        }
        if (showAssets_) {
            drawAssetsPanel();
        }
        if (showProfiler_) {
            drawProfilerPanel();
        }
        if (showMaterialEditor_) {
            materialEditor_.draw(runtime(), &showMaterialEditor_);
        }
        commandPalette_.draw();
        drawToast();
        drawPhysicsBuildPopup();
    }

   private:
    struct UndoEntry {
        std::string description;
        onora::SceneData before;
        onora::SceneData after;
    };

    void pushUndo(std::string description, onora::SceneData before, onora::SceneData after) {
        if (undoStack_.size() >= 64) {
            undoStack_.erase(undoStack_.begin());
        }
        undoStack_.push_back(UndoEntry{
            .description = std::move(description),
            .before = std::move(before),
            .after = std::move(after),
        });
        redoStack_.clear();
        sceneDirty_ = true;
    }

    void clearHistory() {
        undoStack_.clear();
        redoStack_.clear();
        sceneDirty_ = false;
        gizmoEditing_ = false;
        resizeDragging_ = false;
        resizeDirty_ = false;
        openingDragging_ = false;
        boxSelecting_ = false;
        inspectorEditing_ = false;
    }

    auto isEntitySelected(const onora::Entity entity) const -> bool {
        if (entity.isNull() || selectionKind_ != SelectionKind::Entity) {
            return false;
        }
        return std::find(selectedEntities_.begin(), selectedEntities_.end(), entity) != selectedEntities_.end();
    }

    void setEntitySelection(const onora::Entity entity) {
        selectionKind_ = SelectionKind::Entity;
        selectedEntities_.clear();
        selectedEntity_ = entity;
        if (!entity.isNull()) {
            selectedEntities_.push_back(entity);
        }
    }

    void setSelection(const SelectionKind kind, const onora::Entity entity) {
        selectionKind_ = kind;
        selectedEntity_ = entity;
        selectedEntities_.clear();
        if (kind == SelectionKind::Entity && !entity.isNull()) {
            selectedEntities_.push_back(entity);
        }
    }

    void setEntitySelectionList(std::vector<onora::Entity> entities) {
        selectionKind_ = SelectionKind::Entity;
        selectedEntities_ = std::move(entities);
        selectedEntity_ = selectedEntities_.empty() ? onora::Entity::null() : selectedEntities_.back();
    }

    void toggleEntitySelection(const onora::Entity entity) {
        if (entity.isNull()) {
            return;
        }
        if (selectionKind_ != SelectionKind::Entity) {
            setEntitySelection(entity);
            return;
        }
        const auto it = std::find(selectedEntities_.begin(), selectedEntities_.end(), entity);
        if (it != selectedEntities_.end()) {
            selectedEntities_.erase(it);
            if (selectedEntity_ == entity) {
                selectedEntity_ = selectedEntities_.empty() ? onora::Entity::null() : selectedEntities_.back();
            }
        } else {
            selectedEntities_.push_back(entity);
            selectedEntity_ = entity;
        }
        if (selectedEntities_.empty()) {
            selectedEntity_ = onora::Entity::null();
        }
    }

    void restoreWithSelection(const onora::SceneData& state) {
        std::string prevName;
        if (runtime().world().valid(selectedEntity_)) {
            if (const auto* nc = runtime().world().tryGet<onora::NameComponent>(selectedEntity_)) {
                prevName = nc->name;
            }
        }
        runtime().restoreSceneData(state);
        setEntitySelection(onora::Entity::null());
        if (!prevName.empty()) {
            for (const auto& [e, nc] : runtime().world().query<const onora::NameComponent>()) {
                if (nc.name == prevName) {
                    setEntitySelection(e);
                    break;
                }
            }
        }
    }

    void performUndo() {
        if (playing_ || undoStack_.empty()) {
            return;
        }
        UndoEntry entry = std::move(undoStack_.back());
        undoStack_.pop_back();
        restoreWithSelection(entry.before);
        redoStack_.push_back(std::move(entry));
        sceneDirty_ = true;
    }

    void performRedo() {
        if (playing_ || redoStack_.empty()) {
            return;
        }
        UndoEntry entry = std::move(redoStack_.back());
        redoStack_.pop_back();
        restoreWithSelection(entry.after);
        undoStack_.push_back(std::move(entry));
        sceneDirty_ = true;
    }

    void triggerSaveScene(const bool forceSaveAs) {
        if (playing_) {
            return;
        }
        const bool isJson = runtime().activeScenePath().extension() == ".json";
        if (forceSaveAs || !isJson || runtime().activeScenePath().empty()) {
            std::string initial = runtime().activeScenePath().empty() ? "assets/scenes/untitled.scene.json"
                                                                      : runtime().activeScenePath().string();
            if (!initial.ends_with(".scene.json")) {
                initial = "assets/scenes/" + runtime().sceneName() + ".scene.json";
            }
            const size_t n = std::min(initial.size(), saveAsBuf_.size() - 1);
            std::memcpy(saveAsBuf_.data(), initial.data(), n);
            saveAsBuf_[n] = '\0';
            openSaveAsModal_ = true;
            return;
        }
        if (runtime().saveScene()) {
            sceneDirty_ = false;
        }
    }

    auto spawnPosInFront(const float dist = 3.5F) const -> glm::vec3 {
        const auto& cam = runtime().view().camera();
        glm::vec3 p = cam.position + (cam.forward() * dist);
        if (snapEnabled_ && snapTranslate_ > 0.01F) {
            p.x = std::round(p.x / snapTranslate_) * snapTranslate_;
            p.y = std::round(p.y / snapTranslate_) * snapTranslate_;
            p.z = std::round(p.z / snapTranslate_) * snapTranslate_;
        }
        return p;
    }

    auto duplicateSelectedEntity() -> onora::Entity {
        auto& world = runtime().world();
        if (selectionKind_ != SelectionKind::Entity) {
            return onora::Entity::null();
        }
        std::vector<onora::Entity> sources = selectedEntities_;
        if (sources.empty() && world.valid(selectedEntity_)) {
            sources.push_back(selectedEntity_);
        }
        std::vector<onora::Entity> validSources;
        for (const onora::Entity e : sources) {
            if (world.valid(e)) {
                validSources.push_back(e);
            }
        }
        if (validSources.empty()) {
            return onora::Entity::null();
        }
        onora::SceneData before = runtime().exportSceneData();
        std::vector<onora::Entity> createdEntities;
        const float offset = greyboxShape_ != GreyboxShape::None ? std::max(greyboxGrid_, 0.05F) : 0.5F;
        for (const onora::Entity src : validSources) {
            onora::SceneEntity copy;
            if (const auto* nc = world.tryGet<onora::NameComponent>(src)) {
                copy.name = nc->name + " Copy";
            }
            if (const auto* xf = world.tryGet<onora::TransformComponent>(src)) {
                copy.position = xf->position + glm::vec3{offset, 0.0F, 0.0F};
                copy.rotationDeg = xf->rotationDeg;
                copy.scale = xf->scale;
            }
            if (const auto* mc = world.tryGet<onora::MeshComponent>(src)) {
                copy.asset = mc->asset;
                copy.visible = mc->visible;
                copy.castShadows = mc->castShadows;
            }
            if (const auto* baked = world.tryGet<onora::BakedMeshComponent>(src)) {
                copy.hasBakedMesh = true;
                copy.bakedAsset = baked->asset;
                copy.bakedVisible = baked->visible;
                copy.bakedSourceTriangles = baked->sourceTriangles;
                copy.bakedTriangles = baked->bakedTriangles;
            }
            if (const auto* rb = world.tryGet<onora::RigidBodyComponent>(src)) {
                copy.motion = rb->motion;
                copy.mass = rb->mass;
                copy.restitution = rb->restitution;
                copy.friction = rb->friction;
                copy.lockRotationX = rb->lockRotationX;
                copy.lockRotationY = rb->lockRotationY;
                copy.lockRotationZ = rb->lockRotationZ;
            }
            if (const auto* col = world.tryGet<onora::ColliderComponent>(src)) {
                copy.colliderShape = col->shape;
                copy.colliderHalfExtents = col->halfExtents;
                copy.colliderRadius = col->radius;
                copy.colliderHalfHeight = col->halfHeight;
                copy.colliderOffset = col->offset;
                copy.isTrigger = col->isTrigger;
            }
            if (const auto* sc = world.tryGet<onora::ScriptComponent>(src)) {
                for (const auto& slot : sc->slots) {
                    copy.scripts.push_back(slot.typeName);
                }
            }
            const onora::Entity created = runtime().spawnEntity(copy);
            if (!created.isNull()) {
                createdEntities.push_back(created);
            }
        }
        if (!createdEntities.empty()) {
            setEntitySelectionList(createdEntities);
            pushUndo("Duplicate Entity", std::move(before), runtime().exportSceneData());
        }
        return createdEntities.empty() ? onora::Entity::null() : createdEntities.back();
    }

    void deleteSelected() {
        auto& world = runtime().world();
        std::vector<onora::Entity> targets;
        if (selectionKind_ == SelectionKind::Entity) {
            targets = selectedEntities_;
            if (targets.empty() && world.valid(selectedEntity_)) {
                targets.push_back(selectedEntity_);
            }
        } else if (selectionKind_ == SelectionKind::Light && world.valid(selectedEntity_)) {
            targets.push_back(selectedEntity_);
        }
        targets.erase(std::remove_if(targets.begin(), targets.end(),
                                     [&](const onora::Entity e) { return !world.valid(e); }),
                      targets.end());
        if (targets.empty()) {
            return;
        }
        onora::SceneData before = runtime().exportSceneData();
        for (const onora::Entity e : targets) {
            runtime().removeEntity(e);
        }
        if (selectionKind_ == SelectionKind::Entity) {
            setEntitySelectionList({});
        } else {
            setSelection(selectionKind_, onora::Entity::null());
        }
        pushUndo("Delete Selected", std::move(before), runtime().exportSceneData());
    }

    void rotateSelectedYaw(const float degrees) {
        if (playing_ || selectionKind_ != SelectionKind::Entity) {
            return;
        }
        auto& world = runtime().world();
        std::vector<onora::Entity> targets;
        for (const onora::Entity e : selectedEntities_) {
            if (!world.valid(e) || !world.has<onora::TransformComponent>(e)) {
                continue;
            }
            if (const auto* hier = world.tryGet<onora::HierarchyComponent>(e);
                hier != nullptr && !hier->parent.isNull()) {
                continue;
            }
            targets.push_back(e);
        }
        if (targets.empty()) {
            return;
        }
        onora::SceneData before = runtime().exportSceneData();
        glm::vec3 pivot{0.0F};
        for (const onora::Entity e : targets) {
            pivot += world.get<onora::TransformComponent>(e).position;
        }
        pivot /= static_cast<float>(targets.size());
        const float rad = glm::radians(degrees);
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        for (const onora::Entity e : targets) {
            auto& xf = world.get<onora::TransformComponent>(e);
            const glm::vec3 rel = xf.position - pivot;
            xf.position = pivot + glm::vec3{(c * rel.x) + (s * rel.z), rel.y, (-s * rel.x) + (c * rel.z)};
            xf.rotationDeg.y += degrees;
            runtime().syncEntity(e);
        }
        pushUndo("Rotate Selection", std::move(before), runtime().exportSceneData());
    }

    void focusSelected() {
        auto& world = runtime().world();
        if (!world.valid(selectedEntity_) ||
            (selectionKind_ != SelectionKind::Entity && selectionKind_ != SelectionKind::Light)) {
            runtime().focusCameraOnScene();
            return;
        }
        if (const auto* xf = world.tryGet<onora::TransformComponent>(selectedEntity_)) {
            const float dist = std::max(glm::length(xf->scale) * 2.2F, 3.0F);
            auto& cam = runtime().view().camera();
            cam.position = xf->position - (cam.forward() * dist);
        }
    }

    void handleGlobalShortcuts() {
        const ImGuiIO& io = ImGui::GetIO();
        const bool ctrl = io.KeyCtrl;
        const bool shift = io.KeyShift;

        if (!playing_ && ctrl && ImGui::IsKeyPressed(ImGuiKey_K, false)) {
            rebuildCommandPalette();
            commandPalette_.toggle();
            return;
        }
        if (commandPalette_.isOpen() || playing_ || io.WantTextInput) {
            return;
        }

        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            if (openingDragging_) {
                openingDragging_ = false;
                return;
            }
            if (greyboxDragging_) {
                greyboxDragging_ = false;
                return;
            }
            if (boxSelecting_) {
                boxSelecting_ = false;
                return;
            }
            if (greyboxShape_ != GreyboxShape::None) {
                greyboxShape_ = GreyboxShape::None;
                return;
            }
        }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
            if (shift) {
                greyboxShape_ = static_cast<GreyboxShape>((static_cast<int>(greyboxShape_) + 1) % 7);
            } else {
                greyboxShape_ = GreyboxShape::Box;
            }
            greyboxDragging_ = false;
            openingDragging_ = false;
            return;
        }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
            showGrid_ = !showGrid_;
            return;
        }

        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_1, false)) {
            applyLayoutPreset(LayoutPreset::Level);
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_2, false)) {
            applyLayoutPreset(LayoutPreset::Material);
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_3, false)) {
            applyLayoutPreset(LayoutPreset::Lighting);
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_4, false)) {
            applyLayoutPreset(LayoutPreset::Clean);
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            triggerSaveScene(shift);
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (shift) {
                performRedo();
            } else {
                performUndo();
            }
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            performRedo();
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
            (void)duplicateSelectedEntity();
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_R, false) && !runtime().activeScenePath().empty()) {
            if (runtime().loadScene(runtime().activeScenePath())) {
                setEntitySelection(onora::Entity::null());
                clearHistory();
            }
        } else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
            deleteSelected();
        } else if (!ctrl && (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false) ||
                             ImGui::IsKeyPressed(ImGuiKey_RightBracket, false))) {
            if (selectionKind_ == SelectionKind::Entity && !selectedEntities_.empty()) {
                const float step = shift ? 90.0F : 15.0F;
                if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false)) {
                    rotateSelectedYaw(-step);
                } else {
                    rotateSelectedYaw(step);
                }
            }
        } else if (!ctrl && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
            focusSelected();
        } else if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
            if (runtime().reloadGameModule()) {
                syncWatchedModuleBaseline();
            }
        }
    }

    void syncWatchedModuleBaseline() {
        const auto& mod = runtime().gameModule();
        if (!mod.isLoaded() || mod.resolvedPath().empty()) {
            watchedModulePath_.clear();
            moduleReloadPending_ = false;
            return;
        }
        std::error_code ec;
        const std::filesystem::path& path = mod.resolvedPath();
        const auto mtime = std::filesystem::last_write_time(path, ec);
        const auto size = std::filesystem::file_size(path, ec);
        if (!ec) {
            watchedModulePath_ = path;
            watchedModuleMtime_ = mtime;
            watchedModuleSize_ = size;
            moduleReloadPending_ = false;
        }
    }

    void pollGameModuleWatcher(const float dt) {
        const auto& mod = runtime().gameModule();
        if (!mod.isLoaded() || mod.resolvedPath().empty()) {
            watchedModulePath_.clear();
            moduleReloadPending_ = false;
            return;
        }

        const std::filesystem::path& path = mod.resolvedPath();
        if (watchedModulePath_ != path) {
            syncWatchedModuleBaseline();
            return;
        }

        if (moduleReloadPending_) {
            moduleReloadDebounce_ -= dt;
        }

        moduleWatchAccum_ += dt;
        if (moduleWatchAccum_ < 0.25F && !(moduleReloadPending_ && moduleReloadDebounce_ <= 0.0F)) {
            return;
        }
        moduleWatchAccum_ = 0.0F;

        std::error_code ec;
        const auto mtime = std::filesystem::last_write_time(path, ec);
        if (ec) {
            return;
        }
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size == 0U) {
            return;
        }

        if (mtime != watchedModuleMtime_ || size != watchedModuleSize_) {
            watchedModuleMtime_ = mtime;
            watchedModuleSize_ = size;
            moduleReloadPending_ = true;
            moduleReloadDebounce_ = 0.20F;
            return;
        }

        if (moduleReloadPending_ && moduleReloadDebounce_ <= 0.0F) {
            moduleReloadPending_ = false;
            if (runtime().reloadGameModule()) {
                std::printf("onora_editor: auto-reloaded game module '%s'\n", path.c_str());
            }
        }
    }

    void drawSaveAsModal() {
        if (openSaveAsModal_) {
            ImGui::OpenPopup("Save Scene As");
            openSaveAsModal_ = false;
        }
        if (ImGui::BeginPopupModal("Save Scene As", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::SetNextItemWidth(360.0F);
            ImGui::InputText("Path", saveAsBuf_.data(), saveAsBuf_.size());
            if (onora::editor::actionButton("Save", 100.0F)) {
                const std::filesystem::path target{saveAsBuf_.data()};
                if (!target.empty() && runtime().saveScene(target)) {
                    sceneDirty_ = false;
                    refreshAssetsList();
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("Cancel", 100.0F)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void drawMenuBar() {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        if (!ImGui::BeginMainMenuBar()) {
            ImGui::PopStyleVar();
            return;
        }
        ImGui::Text("ONORA%s", sceneDirty_ ? " *" : "");
        ImGui::Separator();

        if (ImGui::BeginMenu("File")) {
            const bool canSaveJson = runtime().activeScenePath().extension() == ".json";
            if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, !playing_)) {
                triggerSaveScene(!canSaveJson);
            }
            if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S", false, !playing_)) {
                triggerSaveScene(true);
            }
            if (ImGui::MenuItem("Reload Scene", "Ctrl+R", false, !playing_) && !runtime().activeScenePath().empty()) {
                if (runtime().loadScene(runtime().activeScenePath())) {
                    setEntitySelection(onora::Entity::null());
                    clearHistory();
                }
            }
            if (ImGui::MenuItem("Reload Game Module", nullptr, false,
                                !playing_ && !runtime().gameModulePath().empty())) {
                runtime().reloadGameModule();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Exit", "Alt+F4")) {
                if (GLFWwindow* win = window(); win != nullptr) {
                    glfwSetWindowShouldClose(win, GLFW_TRUE);
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            const std::string undoLabel = undoStack_.empty() ? "Undo" : ("Undo " + undoStack_.back().description);
            const std::string redoLabel = redoStack_.empty() ? "Redo" : ("Redo " + redoStack_.back().description);
            if (ImGui::MenuItem(undoLabel.c_str(), "Ctrl+Z", false, !playing_ && !undoStack_.empty())) {
                performUndo();
            }
            if (ImGui::MenuItem(redoLabel.c_str(), "Ctrl+Y", false, !playing_ && !redoStack_.empty())) {
                performRedo();
            }
            ImGui::Separator();
            const bool hasSel = runtime().world().valid(selectedEntity_);
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false,
                                !playing_ && hasSel && selectionKind_ == SelectionKind::Entity)) {
                (void)duplicateSelectedEntity();
            }
            if (ImGui::MenuItem(
                    "Delete", "Del", false,
                    !playing_ && hasSel &&
                        (selectionKind_ == SelectionKind::Entity || selectionKind_ == SelectionKind::Light))) {
                deleteSelected();
            }
            if (ImGui::MenuItem("Focus Selected", "F", false, !playing_ && hasSel)) {
                focusSelected();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("Command Palette...", "Ctrl+K", false, !playing_)) {
                rebuildCommandPalette();
                commandPalette_.open();
            }
            if (ImGui::BeginMenu("Layout Presets")) {
                if (ImGui::MenuItem("Level", "Ctrl+1")) {
                    applyLayoutPreset(LayoutPreset::Level);
                }
                if (ImGui::MenuItem("Material", "Ctrl+2")) {
                    applyLayoutPreset(LayoutPreset::Material);
                }
                if (ImGui::MenuItem("Lighting", "Ctrl+3")) {
                    applyLayoutPreset(LayoutPreset::Lighting);
                }
                if (ImGui::MenuItem("Clean", "Ctrl+4")) {
                    applyLayoutPreset(LayoutPreset::Clean);
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::MenuItem("Hierarchy", nullptr, &showHierarchy_);
            ImGui::MenuItem("Inspector", nullptr, &showInspector_);
            ImGui::MenuItem("Assets", nullptr, &showAssets_);
            ImGui::MenuItem("Profiler", nullptr, &showProfiler_);
            ImGui::MenuItem("Material Editor", nullptr, &showMaterialEditor_);
            ImGui::MenuItem("All Colliders", nullptr, &showAllColliders_);
            ImGui::Separator();
            bool taaEnabled = runtime().taaEnabled();
            if (ImGui::MenuItem("TAA", nullptr, &taaEnabled)) {
                runtime().setTaaEnabled(taaEnabled);
                setRenderViewPaused(false);
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
        ImGui::PopStyleVar();
    }

    void drawToolbarAndDockspace() {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const float toolbarHeight = 36.0F;

        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(ImVec2{vp->WorkSize.x, toolbarHeight});
        ImGui::SetNextWindowViewport(vp->ID);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{10.0F, 5.0F});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImColor(onora::editor::palette::kBgVoid).Value);

        const ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
                                          ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("##EditorToolbar", nullptr, barFlags)) {
            if (!playing_ && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl &&
                !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                if (ImGui::IsKeyPressed(ImGuiKey_Q)) {
                    activeTool_ = GizmoTool::Select;
                    greyboxShape_ = GreyboxShape::None;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                } else if (ImGui::IsKeyPressed(ImGuiKey_W)) {
                    activeTool_ = GizmoTool::Move;
                    greyboxShape_ = GreyboxShape::None;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                } else if (ImGui::IsKeyPressed(ImGuiKey_E)) {
                    activeTool_ = GizmoTool::Rotate;
                    greyboxShape_ = GreyboxShape::None;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                } else if (ImGui::IsKeyPressed(ImGuiKey_R)) {
                    activeTool_ = GizmoTool::Scale;
                    greyboxShape_ = GreyboxShape::None;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                }
            }

            auto drawToolIcon = [](ImDrawList* dl, const ToolIcon icon, const ImVec2 center, const ImU32 color) {
                constexpr float th = 1.6F;
                const float cx = center.x;
                const float cy = center.y;
                switch (icon) {
                    case ToolIcon::Select: {
                        const ImVec2 points[7] = {
                            {cx - 3.0F, cy - 4.6F}, {cx - 3.0F, cy + 2.8F}, {cx - 1.3F, cy + 1.4F},
                            {cx + 0.4F, cy + 4.6F}, {cx + 1.8F, cy + 4.0F}, {cx + 0.1F, cy + 0.9F},
                            {cx + 2.6F, cy + 0.6F},
                        };
                        dl->AddPolyline(points, 7, color, ImDrawFlags_Closed, th);
                        break;
                    }
                    case ToolIcon::Move: {
                        constexpr float arm = 5.0F;
                        constexpr float head = 2.0F;
                        dl->AddLine(ImVec2{cx - arm, cy}, ImVec2{cx + arm, cy}, color, th);
                        dl->AddLine(ImVec2{cx, cy - arm}, ImVec2{cx, cy + arm}, color, th);
                        dl->AddTriangleFilled(ImVec2{cx - arm - 0.7F, cy}, ImVec2{cx - arm + head, cy - head},
                                              ImVec2{cx - arm + head, cy + head}, color);
                        dl->AddTriangleFilled(ImVec2{cx + arm + 0.7F, cy}, ImVec2{cx + arm - head, cy - head},
                                              ImVec2{cx + arm - head, cy + head}, color);
                        dl->AddTriangleFilled(ImVec2{cx, cy - arm - 0.7F}, ImVec2{cx - head, cy - arm + head},
                                              ImVec2{cx + head, cy - arm + head}, color);
                        dl->AddTriangleFilled(ImVec2{cx, cy + arm + 0.7F}, ImVec2{cx - head, cy + arm - head},
                                              ImVec2{cx + head, cy + arm - head}, color);
                        break;
                    }
                    case ToolIcon::Rotate: {
                        constexpr float radius = 4.2F;
                        constexpr float endAngle = 1.25F;
                        dl->PathArcTo(center, radius, -2.35F, endAngle, 18);
                        dl->PathStroke(color, 0, th);
                        const ImVec2 end{cx + (radius * std::cos(endAngle)), cy + (radius * std::sin(endAngle))};
                        const ImVec2 tangent{-std::sin(endAngle), std::cos(endAngle)};
                        const ImVec2 normal{std::cos(endAngle), std::sin(endAngle)};
                        const ImVec2 tip{end.x + (tangent.x * 2.1F), end.y + (tangent.y * 2.1F)};
                        dl->AddTriangleFilled(tip, ImVec2{end.x + (normal.x * 2.0F), end.y + (normal.y * 2.0F)},
                                              ImVec2{end.x - (normal.x * 2.0F), end.y - (normal.y * 2.0F)}, color);
                        break;
                    }
                    case ToolIcon::Scale: {
                        constexpr float arm = 4.4F;
                        dl->AddLine(ImVec2{cx - arm, cy + arm}, ImVec2{cx + arm, cy - arm}, color, th);
                        dl->AddTriangleFilled(ImVec2{cx + arm + 0.8F, cy - arm - 0.8F},
                                              ImVec2{cx + arm - 2.4F, cy - arm - 0.2F},
                                              ImVec2{cx + arm + 0.2F, cy - arm + 2.4F}, color);
                        dl->AddTriangleFilled(ImVec2{cx - arm - 0.8F, cy + arm + 0.8F},
                                              ImVec2{cx - arm + 2.4F, cy + arm + 0.2F},
                                              ImVec2{cx - arm - 0.2F, cy + arm - 2.4F}, color);
                        break;
                    }
                }
            };

            auto toolButton = [&](const ToolIcon icon, const char* tooltip, const GizmoTool tool) {
                const bool active = activeTool_ == tool;
                const ImVec2 size{26.0F, 24.0F};
                const ImVec2 pos = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton(tooltip, size);
                const bool hovered = ImGui::IsItemHovered();
                const bool held = ImGui::IsItemActive();
                if (ImGui::IsItemClicked()) {
                    activeTool_ = tool;
                    greyboxShape_ = GreyboxShape::None;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                }
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImU32 bg = active ? (hovered ? onora::editor::palette::kAccentHover : onora::editor::palette::kAccent)
                                        : (held ? onora::editor::palette::kBgActive
                                                : (hovered ? onora::editor::palette::kBgHover
                                                           : onora::editor::palette::kBgWell));
                const ImU32 border = active ? onora::editor::palette::kAccent : onora::editor::palette::kBorder;
                const ImU32 fg = active ? onora::editor::palette::kBgVoid
                                        : (hovered ? onora::editor::palette::kTextPrimary
                                                   : onora::editor::palette::kTextSecondary);
                dl->AddRectFilled(pos, ImVec2{pos.x + size.x, pos.y + size.y}, bg, 3.0F);
                dl->AddRect(pos, ImVec2{pos.x + size.x, pos.y + size.y}, border, 3.0F);
                drawToolIcon(dl, icon, ImVec2{pos.x + (size.x * 0.5F), pos.y + (size.y * 0.5F)}, fg);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tooltip);
                }
            };

            toolButton(ToolIcon::Select, "Select (Q)", GizmoTool::Select);
            ImGui::SameLine(0.0F, 2.0F);
            toolButton(ToolIcon::Move, "Move (W)", GizmoTool::Move);
            ImGui::SameLine(0.0F, 2.0F);
            toolButton(ToolIcon::Rotate, "Rotate (E)", GizmoTool::Rotate);
            ImGui::SameLine(0.0F, 2.0F);
            toolButton(ToolIcon::Scale, "Scale (R)", GizmoTool::Scale);

            auto toggleButton = [&](const char* label, const float width, const bool active, const ImU32 activeColor,
                                    const char* tooltip) {
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImColor(activeColor).Value);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImColor(activeColor).Value);
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImColor(activeColor).Value);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kBgVoid).Value);
                }
                const bool pressed = onora::editor::actionButton(label, width);
                if (active) {
                    ImGui::PopStyleColor(4);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tooltip);
                }
                return pressed;
            };

            ImGui::SameLine(0.0F, 10.0F);
            const char* spaceLabel = gizmoLocal_ ? "Local" : "World";
            const char* spaceTip = gizmoLocal_ ? "Gizmo follows the selected object. Click for world axes."
                                               : "Gizmo follows the world. Click to follow the selected object.";
            if (toggleButton(spaceLabel, 56.0F, gizmoLocal_, onora::editor::palette::kAccent, spaceTip)) {
                gizmoLocal_ = !gizmoLocal_;
            }
            ImGui::SameLine(0.0F, 4.0F);
            const char* snapTip = snapEnabled_
                                      ? "Gizmo moves in 0.25 steps and turns in 15 degree steps. Click to move freely."
                                      : "Gizmo moves freely. Click to snap moves to 0.25 steps and turns to 15 degrees.";
            if (toggleButton("Snap", 46.0F, snapEnabled_, onora::editor::palette::kAccent, snapTip)) {
                snapEnabled_ = !snapEnabled_;
            }
            ImGui::SameLine(0.0F, 4.0F);
            const char* colliderTip = showAllColliders_ ? "Every collider outline is shown. Click to show only the selected one."
                                                        : "Only the selected collider outline is shown. Click to show every collider.";
            if (toggleButton("Colliders", 76.0F, showAllColliders_, onora::editor::palette::kPlayGreen, colliderTip)) {
                showAllColliders_ = !showAllColliders_;
            }
            ImGui::SameLine(0.0F, 4.0F);
            const char* gridTip = showGrid_ ? "Viewport grid is visible. Click or press G to hide it."
                                            : "Viewport grid is hidden. Click or press G to show it.";
            if (toggleButton("Grid", 44.0F, showGrid_, onora::editor::palette::kAccent, gridTip)) {
                showGrid_ = !showGrid_;
            }
            ImGui::SameLine(0.0F, 4.0F);
            char greyboxLabel[48];
            if (greyboxShape_ == GreyboxShape::None) {
                std::snprintf(greyboxLabel, sizeof(greyboxLabel), "Greybox");
            } else {
                std::snprintf(greyboxLabel, sizeof(greyboxLabel), "Greybox: %s", greyboxShapeName());
            }
            const bool greyboxActive = greyboxShape_ != GreyboxShape::None;
            if (greyboxActive) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImColor(onora::editor::palette::kAccent).Value);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImColor(onora::editor::palette::kAccentHover).Value);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImColor(onora::editor::palette::kAccent).Value);
                ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kBgVoid).Value);
            }
            if (onora::editor::actionButton(greyboxLabel, 118.0F)) {
                ImGui::OpenPopup("##greyboxMenu");
            }
            if (greyboxActive) {
                ImGui::PopStyleColor(4);
            }
            if (ImGui::IsItemHovered() && ImGui::IsPopupOpen("##greyboxMenu") == false) {
                ImGui::SetTooltip("Drag on the scene to block out geometry. B = Box, Shift+B cycles shapes, Esc exits.");
            }
            if (ImGui::BeginPopup("##greyboxMenu")) {
                if (ImGui::MenuItem("Box", "B", greyboxShape_ == GreyboxShape::Box)) {
                    greyboxShape_ = GreyboxShape::Box;
                }
                if (ImGui::MenuItem("Floor", nullptr, greyboxShape_ == GreyboxShape::Floor)) {
                    greyboxShape_ = GreyboxShape::Floor;
                }
                if (ImGui::MenuItem("Stairs", nullptr, greyboxShape_ == GreyboxShape::Stairs)) {
                    greyboxShape_ = GreyboxShape::Stairs;
                }
                if (ImGui::MenuItem("Ramp", nullptr, greyboxShape_ == GreyboxShape::Ramp)) {
                    greyboxShape_ = GreyboxShape::Ramp;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Door Opening", nullptr, greyboxShape_ == GreyboxShape::DoorOpening)) {
                    greyboxShape_ = GreyboxShape::DoorOpening;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                }
                if (ImGui::MenuItem("Window Opening", nullptr, greyboxShape_ == GreyboxShape::WindowOpening)) {
                    greyboxShape_ = GreyboxShape::WindowOpening;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                }
                ImGui::Separator();
                ImGui::SetNextItemWidth(120.0F);
                ImGui::InputFloat("Height", &greyboxHeight_, 0.25F, 1.0F, "%.2f m");
                ImGui::SetNextItemWidth(120.0F);
                ImGui::InputFloat("Grid", &greyboxGrid_, 0.25F, 1.0F, "%.2f m");
                greyboxHeight_ = std::max(greyboxHeight_, 0.25F);
                greyboxGrid_ = std::max(greyboxGrid_, 0.05F);
                ImGui::Separator();
                if (ImGui::MenuItem("Off", "Esc", greyboxShape_ == GreyboxShape::None)) {
                    greyboxShape_ = GreyboxShape::None;
                    greyboxDragging_ = false;
                    openingDragging_ = false;
                }
                ImGui::EndPopup();
            }

            const float centerStart = std::max((vp->WorkSize.x * 0.5F) - 86.0F, 340.0F);
            ImGui::SameLine(centerStart);

            if (!playing_) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kPlayGreen).Value);
                const std::string playLabel = std::string{onora::editor::icons::kPlay} + " Play";
                if (onora::editor::actionButton(playLabel.c_str(), 76.0F)) {
                    enterPlayMode();
                }
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kStopRed).Value);
                const std::string stopLabel = std::string{onora::editor::icons::kStop} + " Stop";
                if (onora::editor::actionButton(stopLabel.c_str(), 76.0F)) {
                    exitPlayMode();
                }
                ImGui::PopStyleColor();
            }

            ImGui::SameLine(0.0F, 4.0F);
            const bool paused = renderViewPaused();
            if (paused) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kWarnAmber).Value);
            }
            const std::string pauseLabel = std::string{onora::editor::icons::kPause} + (paused ? " Paused" : " Pause");
            if (onora::editor::actionButton(pauseLabel.c_str(), 82.0F)) {
                setRenderViewPaused(!paused);
            }
            if (paused) {
                ImGui::PopStyleColor();
            }
            if (playing_ && ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Editor preview is paused while game runs (1 view/frame limit)");
            }

            const float ms = smoothedFrameMs();
            const float fps = ms > 0.0F ? 1000.0F / ms : 0.0F;
            if (onora::editor::monoFont() != nullptr) {
                ImGui::PushFont(onora::editor::monoFont());
            }
            const std::string badge = std::to_string(static_cast<int>(std::round(fps))) + " fps";
            const float textW = ImGui::CalcTextSize(badge.c_str()).x;
            ImGui::SameLine(std::max(vp->WorkSize.x - textW - 24.0F, centerStart + 180.0F));
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kTextSecondary).Value);
            ImGui::TextUnformatted(badge.c_str());
            ImGui::PopStyleColor();
            if (onora::editor::monoFont() != nullptr) {
                ImGui::PopFont();
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);

        const ImVec2 dockPos{vp->WorkPos.x, vp->WorkPos.y + toolbarHeight};
        const ImVec2 dockSize{vp->WorkSize.x, std::max(vp->WorkSize.y - toolbarHeight, 100.0F)};
        ImGui::SetNextWindowPos(dockPos);
        ImGui::SetNextWindowSize(dockSize);
        ImGui::SetNextWindowViewport(vp->ID);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});

        const ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                           ImGuiWindowFlags_NoNavFocus;
        ImGui::Begin("##DockHost", nullptr, hostFlags);
        ImGui::PopStyleVar(3);

        const ImGuiID dockId = ImGui::GetID("OnoraDockSpace");
        if (rebuildDockRequested_) {
            rebuildDockRequested_ = false;
            dockBuilt_ = true;
            buildDockLayout(dockId, dockSize, pendingLayoutPreset_);
        } else if (!dockBuilt_) {
            dockBuilt_ = true;
            if (!std::filesystem::exists("imgui.ini")) {
                buildDockLayout(dockId, dockSize, LayoutPreset::Level);
            }
        }
        ImGui::DockSpace(dockId, ImVec2{0.0F, 0.0F}, ImGuiDockNodeFlags_None);
        ImGui::End();
    }

    enum class LayoutPreset : uint8_t { Level, Material, Lighting, Clean };

    void buildDockLayout(const ImGuiID dockId, const ImVec2 dockSize, const LayoutPreset preset) {
        ImGui::DockBuilderRemoveNode(dockId);
        ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockId, dockSize);

        ImGuiID mainId = dockId;
        if (preset == LayoutPreset::Level) {
            ImGuiID leftId = 0;
            ImGuiID rightId = 0;
            ImGuiID bottomId = 0;
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.19F, &leftId, &mainId);
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.25F, &rightId, &mainId);
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.25F, &bottomId, &mainId);
            ImGui::DockBuilderDockWindow(kHierarchyTitle, leftId);
            ImGui::DockBuilderDockWindow(kInspectorTitle, rightId);
            ImGui::DockBuilderDockWindow(kAssetsTitle, bottomId);
            ImGui::DockBuilderDockWindow(kProfilerTitle, bottomId);
            ImGui::DockBuilderDockWindow(kViewportTitle, mainId);
        } else if (preset == LayoutPreset::Material) {
            ImGuiID rightId = 0;
            ImGuiID bottomId = 0;
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.30F, &rightId, &mainId);
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.28F, &bottomId, &mainId);
            ImGui::DockBuilderDockWindow(kViewportTitle, mainId);
            ImGui::DockBuilderDockWindow(kInspectorTitle, rightId);
            ImGui::DockBuilderDockWindow(kAssetsTitle, bottomId);
            ImGui::DockBuilderDockWindow("Material Editor", bottomId);
        } else if (preset == LayoutPreset::Lighting) {
            ImGuiID leftId = 0;
            ImGuiID rightId = 0;
            ImGuiID bottomId = 0;
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.20F, &leftId, &mainId);
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.28F, &rightId, &mainId);
            ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.22F, &bottomId, &mainId);
            ImGui::DockBuilderDockWindow(kHierarchyTitle, leftId);
            ImGui::DockBuilderDockWindow(kInspectorTitle, rightId);
            ImGui::DockBuilderDockWindow(kProfilerTitle, bottomId);
            ImGui::DockBuilderDockWindow(kViewportTitle, mainId);
        } else {
            ImGui::DockBuilderDockWindow(kViewportTitle, mainId);
        }
        ImGui::DockBuilderFinish(dockId);
    }

    void spawnPresetEntity(const char* undoDesc, onora::SceneEntity ent) {
        onora::SceneData before = runtime().exportSceneData();
        const onora::Entity spawned = runtime().spawnEntity(ent);
        if (!spawned.isNull()) {
            setEntitySelection(spawned);
            pushUndo(undoDesc, std::move(before), runtime().exportSceneData());
        }
    }

    auto greyboxShapeName() const -> const char* {
        switch (greyboxShape_) {
            case GreyboxShape::Box: return "Box";
            case GreyboxShape::Floor: return "Floor";
            case GreyboxShape::Stairs: return "Stairs";
            case GreyboxShape::Ramp: return "Ramp";
            case GreyboxShape::DoorOpening: return "Door";
            case GreyboxShape::WindowOpening: return "Window";
            default: return "Greybox";
        }
    }

    auto snapGreybox(const float value) const -> float {
        const float grid = std::max(greyboxGrid_, 0.05F);
        return std::round(value / grid) * grid;
    }

    auto greyboxPlan(const glm::vec3& anchor, const glm::vec3& current, const float baseY,
                     std::vector<onora::SceneEntity>& out) const -> std::string {
        out.clear();
        const float grid = std::max(greyboxGrid_, 0.05F);
        float minX = std::min(anchor.x, current.x);
        float maxX = std::max(anchor.x, current.x);
        float minZ = std::min(anchor.z, current.z);
        float maxZ = std::max(anchor.z, current.z);
        if (maxX - minX < grid * 0.5F) {
            minX = anchor.x - (grid * 0.5F);
            maxX = anchor.x + (grid * 0.5F);
        }
        if (maxZ - minZ < grid * 0.5F) {
            minZ = anchor.z - (grid * 0.5F);
            maxZ = anchor.z + (grid * 0.5F);
        }
        const float width = maxX - minX;
        const float depth = maxZ - minZ;
        const float centerX = (minX + maxX) * 0.5F;
        const float centerZ = (minZ + maxZ) * 0.5F;
        const float height = std::max(greyboxHeight_, 0.25F);
        const size_t serial = runtime().world().aliveCount();
        auto addBox = [&](std::string name, const glm::vec3 pos, const glm::vec3 scale) {
            onora::SceneEntity ent;
            ent.name = std::move(name);
            ent.asset = onora::kGreyboxBoxAsset;
            ent.position = pos;
            ent.rotationDeg = {0.0F, 0.0F, 0.0F};
            ent.scale = scale;
            ent.motion = onora::BodyMotion::Static;
            ent.colliderShape = onora::ColliderShape::Box;
            ent.colliderOffset = {0.0F, 0.5F, 0.0F};
            out.push_back(std::move(ent));
        };
        switch (greyboxShape_) {
            case GreyboxShape::Box:
                addBox(std::format("Greybox Box {}", serial), {centerX, baseY, centerZ}, {width, height, depth});
                break;
            case GreyboxShape::Floor: {
                constexpr float thickness = 0.25F;
                addBox(std::format("Greybox Floor {}", serial), {centerX, baseY, centerZ}, {width, thickness, depth});
                break;
            }
            case GreyboxShape::Stairs: {
                const int steps = std::clamp(static_cast<int>(std::round(height / 0.25F)), 2, 48);
                const float rise = height / static_cast<float>(steps);
                const float run = depth / static_cast<float>(steps);
                for (int i = 0; i < steps; ++i) {
                    addBox(std::format("Greybox Stairs {} {}", serial, i + 1),
                           {centerX, baseY + (rise * static_cast<float>(i)),
                            minZ + (run * (static_cast<float>(i) + 0.5F))},
                           {width, rise, run});
                }
                break;
            }
            case GreyboxShape::Ramp: {
                onora::SceneEntity ent;
                ent.name = std::format("Greybox Ramp {}", serial);
                ent.asset = onora::kGreyboxRampAsset;
                ent.position = {centerX, baseY, centerZ};
                ent.scale = {width, height, depth};
                ent.motion = onora::BodyMotion::Static;
                ent.colliderShape = onora::ColliderShape::Mesh;
                ent.colliderOffset = {0.0F, 0.0F, 0.0F};
                out.push_back(std::move(ent));
                break;
            }
            default: break;
        }
        return std::format("{:.2f} x {:.2f} x {:.2f} m", width, height, depth);
    }

    void spawnGreyboxPlan(const std::vector<onora::SceneEntity>& plan) {
        if (plan.empty()) {
            return;
        }
        onora::SceneData before = runtime().exportSceneData();
        onora::Entity last = onora::Entity::null();
        for (const onora::SceneEntity& ent : plan) {
            const onora::Entity spawned = runtime().spawnEntity(ent);
            if (!spawned.isNull()) {
                last = spawned;
            }
        }
        if (!last.isNull()) {
            setEntitySelection(last);
            pushUndo("Greybox", std::move(before), runtime().exportSceneData());
        }
    }

    void handleOpeningTool(const ImVec2 origin, const ImVec2 size, const bool viewportHovered) {
        const bool isDoor = greyboxShape_ == GreyboxShape::DoorOpening;
        auto& world = runtime().world();
        auto computeOpeningRect = [&](float& hMin, float& hMax, float& vMin, float& vMax) {
            const glm::vec3 dims = glm::abs(openingWallScale_);
            const float halfH = (openingHorizAxis_ == 0 ? dims.x : dims.z) * 0.5F;
            const float wallH = dims.y;
            const float h0 = openingStartLocal_[openingHorizAxis_];
            const float v0 = openingStartLocal_.y;
            const float h1 = openingCurrentLocal_[openingHorizAxis_];
            const float v1 = openingCurrentLocal_.y;
            hMin = std::clamp(std::min(h0, h1), -halfH, halfH);
            hMax = std::clamp(std::max(h0, h1), -halfH, halfH);
            vMin = std::clamp(std::min(v0, v1), 0.0F, wallH);
            vMax = std::clamp(std::max(v0, v1), 0.0F, wallH);
            if (hMax - hMin < 0.15F || vMax - vMin < 0.15F) {
                const float maxW = std::max(0.1F, (halfH * 2.0F) - 0.02F);
                const float maxH = std::max(0.1F, wallH - 0.02F);
                const float w = std::min(isDoor ? 1.0F : 1.2F, maxW);
                const float h = std::min(isDoor ? 2.1F : 1.2F, maxH);
                const float centerH = std::clamp(h0, -halfH + (w * 0.5F), halfH - (w * 0.5F));
                hMin = centerH - (w * 0.5F);
                hMax = centerH + (w * 0.5F);
                if (isDoor) {
                    vMin = 0.0F;
                    vMax = h;
                } else {
                    const float centerV = std::clamp(v0, h * 0.5F, std::max(h * 0.5F, wallH - (h * 0.5F)));
                    vMin = std::max(0.0F, centerV - (h * 0.5F));
                    vMax = std::min(wallH, centerV + (h * 0.5F));
                }
            }
        };
        if (!openingDragging_) {
            if (!viewportHovered || ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
                !ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGuizmo::IsOver() || ImGuizmo::IsUsing()) {
                return;
            }
            glm::vec3 ro{};
            glm::vec3 rd{};
            onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), origin, size, runtime().view().camera(), ro, rd);
            const onora::editor::PickResult pick = onora::editor::pickSceneEntity(world, ro, rd);
            if (!pick.hit || pick.kind != SelectionKind::Entity) {
                return;
            }
            if (const auto* hier = world.tryGet<onora::HierarchyComponent>(pick.entity);
                hier != nullptr && !hier->parent.isNull()) {
                return;
            }
            const auto* xf = world.tryGet<onora::TransformComponent>(pick.entity);
            const auto* mesh = world.tryGet<onora::MeshComponent>(pick.entity);
            if (xf == nullptr || mesh == nullptr || mesh->asset != onora::kGreyboxBoxAsset) {
                return;
            }
            glm::mat4 rot{1.0F};
            rot = glm::rotate(rot, glm::radians(xf->rotationDeg.y), glm::vec3{0.0F, 1.0F, 0.0F});
            rot = glm::rotate(rot, glm::radians(xf->rotationDeg.x), glm::vec3{1.0F, 0.0F, 0.0F});
            rot = glm::rotate(rot, glm::radians(xf->rotationDeg.z), glm::vec3{0.0F, 0.0F, 1.0F});
            const glm::mat4 invRot = glm::inverse(rot);
            const glm::vec3 dims = glm::abs(xf->scale);
            if (dims.x <= 1e-4F || dims.y <= 1e-4F || dims.z <= 1e-4F) {
                return;
            }
            const glm::vec3 localOrigin = glm::vec3{invRot * glm::vec4{ro - xf->position, 1.0F}};
            const glm::vec3 localDir = glm::vec3{invRot * glm::vec4{rd, 0.0F}};
            const glm::vec3 bmin{-dims.x * 0.5F, 0.0F, -dims.z * 0.5F};
            const glm::vec3 bmax{dims.x * 0.5F, dims.y, dims.z * 0.5F};
            float tMin = 0.0F;
            float tMax = 1.0e30F;
            int hitAxis = -1;
            int hitSign = 1;
            for (int a = 0; a < 3; ++a) {
                if (std::abs(localDir[a]) <= 1e-7F) {
                    if (localOrigin[a] < bmin[a] || localOrigin[a] > bmax[a]) {
                        return;
                    }
                    continue;
                }
                float t0 = 0.0F;
                float t1 = 0.0F;
                int sgn = 1;
                if (localDir[a] > 0.0F) {
                    t0 = (bmin[a] - localOrigin[a]) / localDir[a];
                    t1 = (bmax[a] - localOrigin[a]) / localDir[a];
                    sgn = -1;
                } else {
                    t0 = (bmax[a] - localOrigin[a]) / localDir[a];
                    t1 = (bmin[a] - localOrigin[a]) / localDir[a];
                    sgn = 1;
                }
                if (t0 > tMin) {
                    tMin = t0;
                    hitAxis = a;
                    hitSign = sgn;
                }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    return;
                }
            }
            if (hitAxis < 0 || hitAxis == 1 || tMin < 0.0F) {
                return;
            }
            glm::vec3 localHit = localOrigin + (localDir * tMin);
            openingWall_ = pick.entity;
            openingNormalAxis_ = hitAxis;
            openingNormalSign_ = hitSign;
            openingHorizAxis_ = hitAxis == 0 ? 2 : 0;
            openingPlaneCoord_ = hitSign > 0 ? bmax[hitAxis] : bmin[hitAxis];
            localHit[hitAxis] = openingPlaneCoord_;
            const float halfH = (openingHorizAxis_ == 0 ? dims.x : dims.z) * 0.5F;
            localHit[openingHorizAxis_] = std::clamp(localHit[openingHorizAxis_], -halfH, halfH);
            localHit.y = std::clamp(localHit.y, 0.0F, dims.y);
            openingStartLocal_ = localHit;
            openingCurrentLocal_ = localHit;
            openingWallPosition_ = xf->position;
            openingWallScale_ = xf->scale;
            openingWallRotationDeg_ = xf->rotationDeg;
            openingWallRot_ = rot;
            openingWallInvRot_ = invRot;
            openingDragging_ = true;
        }
        const auto updateOpeningCurrent = [&]() {
            glm::vec3 ro{};
            glm::vec3 rd{};
            onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), origin, size, runtime().view().camera(), ro, rd);
            const glm::vec3 localOrigin = glm::vec3{openingWallInvRot_ * glm::vec4{ro - openingWallPosition_, 1.0F}};
            const glm::vec3 localDir = glm::vec3{openingWallInvRot_ * glm::vec4{rd, 0.0F}};
            if (std::abs(localDir[openingNormalAxis_]) <= 1e-5F) {
                return;
            }
            const float t = (openingPlaneCoord_ - localOrigin[openingNormalAxis_]) / localDir[openingNormalAxis_];
            if (t <= 0.0F) {
                return;
            }
            glm::vec3 p = localOrigin + (localDir * t);
            const glm::vec3 dims = glm::abs(openingWallScale_);
            const float halfH = (openingHorizAxis_ == 0 ? dims.x : dims.z) * 0.5F;
            p[openingNormalAxis_] = openingPlaneCoord_;
            p[openingHorizAxis_] = std::clamp(p[openingHorizAxis_], -halfH, halfH);
            p.y = std::clamp(p.y, 0.0F, dims.y);
            openingCurrentLocal_ = p;
        };
        if (openingDragging_) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                openingDragging_ = false;
                return;
            }
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                updateOpeningCurrent();
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                updateOpeningCurrent();
                float hMin = 0.0F;
                float hMax = 0.0F;
                float vMin = 0.0F;
                float vMax = 0.0F;
                computeOpeningRect(hMin, hMax, vMin, vMax);
                const glm::vec3 dims = glm::abs(openingWallScale_);
                const float halfX = dims.x * 0.5F;
                const float halfZ = dims.z * 0.5F;
                const float halfH = (openingHorizAxis_ == 0 ? dims.x : dims.z) * 0.5F;
                std::string wallName = "Wall";
                if (const auto* nc = world.tryGet<onora::NameComponent>(openingWall_)) {
                    wallName = nc->name;
                }
                const onora::SceneData before = runtime().exportSceneData();
                runtime().removeEntity(openingWall_);
                std::vector<onora::SceneEntity> pieces;
                int partIndex = 0;
                auto addPiece = [&](const float xMin, const float xMax, const float yMin, const float yMax,
                                    const float zMin, const float zMax) {
                    if (xMax - xMin <= 1e-4F || yMax - yMin <= 1e-4F || zMax - zMin <= 1e-4F) {
                        return;
                    }
                    onora::SceneEntity ent;
                    ent.name = std::format("{} Part {}", wallName, ++partIndex);
                    ent.asset = onora::kGreyboxBoxAsset;
                    const glm::vec3 localPos{(xMin + xMax) * 0.5F, yMin, (zMin + zMax) * 0.5F};
                    ent.position = openingWallPosition_ + glm::vec3{openingWallRot_ * glm::vec4{localPos, 1.0F}};
                    ent.rotationDeg = openingWallRotationDeg_;
                    ent.scale = {xMax - xMin, yMax - yMin, zMax - zMin};
                    ent.motion = onora::BodyMotion::Static;
                    ent.colliderShape = onora::ColliderShape::Box;
                    ent.colliderOffset = {0.0F, 0.5F, 0.0F};
                    pieces.push_back(std::move(ent));
                };
                auto addHSegment = [&](const float h0, const float h1, const float y0, const float y1) {
                    if (openingHorizAxis_ == 0) {
                        addPiece(h0, h1, y0, y1, -halfZ, halfZ);
                    } else {
                        addPiece(-halfX, halfX, y0, y1, h0, h1);
                    }
                };
                addHSegment(-halfH, hMin, 0.0F, dims.y);
                addHSegment(hMax, halfH, 0.0F, dims.y);
                addHSegment(hMin, hMax, 0.0F, vMin);
                addHSegment(hMin, hMax, vMax, dims.y);
                std::vector<onora::Entity> created;
                for (const onora::SceneEntity& p : pieces) {
                    const onora::Entity spawned = runtime().spawnEntity(p);
                    if (!spawned.isNull()) {
                        created.push_back(spawned);
                    }
                }
                onora::SceneEntity marker;
                marker.name = std::format("{} Opening {}", isDoor ? "Door" : "Window", openingSerial_++);
                const float hMid = (hMin + hMax) * 0.5F;
                const float vMid = (vMin + vMax) * 0.5F;
                const glm::vec3 markerLocal{openingHorizAxis_ == 0 ? hMid : 0.0F, vMid,
                                            openingHorizAxis_ == 2 ? hMid : 0.0F};
                marker.position = openingWallPosition_ + glm::vec3{openingWallRot_ * glm::vec4{markerLocal, 1.0F}};
                marker.rotationDeg = openingWallRotationDeg_;
                marker.scale = openingHorizAxis_ == 0 ? glm::vec3{hMax - hMin, vMax - vMin, dims.z}
                                                      : glm::vec3{dims.x, vMax - vMin, hMax - hMin};
                (void)runtime().spawnEntity(marker);
                if (!created.empty()) {
                    setEntitySelectionList(created);
                    pushUndo(isDoor ? "Mark Door Opening" : "Mark Window Opening", before,
                             runtime().exportSceneData());
                }
                openingDragging_ = false;
                return;
            }
        }
        if (!openingDragging_) {
            return;
        }
        float hMin = 0.0F;
        float hMax = 0.0F;
        float vMin = 0.0F;
        float vMax = 0.0F;
        computeOpeningRect(hMin, hMax, vMin, vMax);
        glm::vec3 p0{0.0F};
        p0[openingNormalAxis_] = openingPlaneCoord_;
        glm::vec3 p1 = p0;
        glm::vec3 p2 = p0;
        glm::vec3 p3 = p0;
        p0[openingHorizAxis_] = hMin;
        p0.y = vMin;
        p1[openingHorizAxis_] = hMax;
        p1.y = vMin;
        p2[openingHorizAxis_] = hMax;
        p2.y = vMax;
        p3[openingHorizAxis_] = hMin;
        p3.y = vMax;
        const std::array<glm::vec3, 4> localCorners{p0, p1, p2, p3};
        std::array<ImVec2, 4> screen{};
        std::array<bool, 4> valid{};
        for (int i = 0; i < 4; ++i) {
            const glm::vec3 wp = openingWallPosition_ + glm::vec3{openingWallRot_ * glm::vec4{localCorners[i], 1.0F}};
            glm::vec2 px{};
            valid[i] = runtime().worldToScreen(wp, px);
            screen[i] = ImVec2{origin.x + px.x, origin.y + px.y};
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(origin, ImVec2{origin.x + size.x, origin.y + size.y}, true);
        if (valid[0] && valid[1] && valid[2] && valid[3]) {
            dl->AddQuadFilled(screen[0], screen[1], screen[2], screen[3], IM_COL32(242, 243, 245, 36));
            for (int i = 0; i < 4; ++i) {
                const int j = (i + 1) % 4;
                dl->AddLine(screen[static_cast<size_t>(i)], screen[static_cast<size_t>(j)],
                            onora::editor::palette::kAccent, 2.0F);
            }
        }
        const std::string label = std::format("{} {:.2f} x {:.2f} m", isDoor ? "Door" : "Window", hMax - hMin,
                                              vMax - vMin);
        const ImVec2 mouse = ImGui::GetMousePos();
        const ImVec2 tpos{mouse.x + 16.0F, mouse.y + 18.0F};
        dl->AddText(ImVec2{tpos.x + 1.0F, tpos.y + 1.0F}, IM_COL32(0, 0, 0, 200), label.c_str());
        dl->AddText(tpos, onora::editor::palette::kAccent, label.c_str());
        dl->PopClipRect();
    }

    void drawHierarchyPanel() {
        if (!ImGui::Begin(kHierarchyTitle, &showHierarchy_, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            return;
        }

        auto& world = runtime().world();
        if (!playing_) {
            const float halfWidth =
                std::max((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5F, 80.0F);
            if (onora::editor::actionButton("+ Add", halfWidth)) {
                ImGui::OpenPopup("##addEntityPopup");
            }
            if (ImGui::BeginPopup("##addEntityPopup")) {
                const glm::vec3 pos = spawnPosInFront();
                const size_t entCount = world.aliveCount();
                if (ImGui::MenuItem("Dynamic Cube")) {
                    onora::SceneEntity ent;
                    ent.name = "Cube " + std::to_string(entCount);
                    ent.asset = "assets/cube.gltf";
                    ent.position = pos;
                    ent.motion = onora::BodyMotion::Dynamic;
                    spawnPresetEntity("Add Dynamic Cube", std::move(ent));
                }
                if (ImGui::MenuItem("Static Box / Platform")) {
                    onora::SceneEntity ent;
                    ent.name = "Platform " + std::to_string(entCount);
                    ent.asset = "assets/cube.gltf";
                    ent.position = pos;
                    ent.scale = {3.0F, 0.35F, 3.0F};
                    ent.motion = onora::BodyMotion::Static;
                    spawnPresetEntity("Add Static Box", std::move(ent));
                }
                if (ImGui::MenuItem("Ramp")) {
                    onora::SceneEntity ent;
                    ent.name = "Ramp " + std::to_string(entCount);
                    ent.asset = "assets/cube.gltf";
                    ent.position = pos;
                    ent.rotationDeg = {-20.0F, 0.0F, 0.0F};
                    ent.scale = {2.5F, 0.25F, 4.0F};
                    ent.motion = onora::BodyMotion::Static;
                    spawnPresetEntity("Add Ramp", std::move(ent));
                }
                if (ImGui::MenuItem("Trigger Volume")) {
                    onora::SceneEntity ent;
                    ent.name = "Trigger " + std::to_string(entCount);
                    ent.position = pos;
                    ent.scale = {2.0F, 2.0F, 2.0F};
                    ent.visible = false;
                    ent.castShadows = false;
                    ent.motion = onora::BodyMotion::Static;
                    ent.isTrigger = true;
                    spawnPresetEntity("Add Trigger Volume", std::move(ent));
                }
                if (ImGui::MenuItem("Dynamic Sphere")) {
                    onora::SceneEntity ent;
                    ent.name = "Sphere " + std::to_string(entCount);
                    ent.asset = "assets/cube.gltf";
                    ent.position = pos;
                    ent.motion = onora::BodyMotion::Dynamic;
                    ent.colliderShape = onora::ColliderShape::Sphere;
                    spawnPresetEntity("Add Dynamic Sphere", std::move(ent));
                }
                if (ImGui::MenuItem("Dynamic Capsule")) {
                    onora::SceneEntity ent;
                    ent.name = "Capsule " + std::to_string(entCount);
                    ent.asset = "assets/cube.gltf";
                    ent.position = pos;
                    ent.scale = {0.7F, 1.2F, 0.7F};
                    ent.motion = onora::BodyMotion::Dynamic;
                    ent.colliderShape = onora::ColliderShape::Capsule;
                    ent.colliderRadius = 0.45F;
                    ent.colliderHalfHeight = 0.30F;
                    ent.lockRotationX = true;
                    ent.lockRotationZ = true;
                    spawnPresetEntity("Add Dynamic Capsule", std::move(ent));
                }
                if (ImGui::MenuItem("Empty Entity")) {
                    onora::SceneEntity ent;
                    ent.name = "Empty " + std::to_string(entCount);
                    ent.position = pos;
                    onora::SceneData before = runtime().exportSceneData();
                    const onora::Entity created = world.create();
                    world.emplace<onora::NameComponent>(created, onora::NameComponent{.name = ent.name});
                    auto& xf = world.emplace<onora::TransformComponent>(
                        created, onora::TransformComponent{.position = ent.position});
                    xf.worldMatrix = xf.localMatrix();
                    setEntitySelection(created);
                    pushUndo("Add Empty Entity", std::move(before), runtime().exportSceneData());
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Point Light")) {
                    onora::SceneData before = runtime().exportSceneData();
                    const size_t lCount = world.tryPool<onora::PointLightComponent>() != nullptr
                                              ? world.tryPool<onora::PointLightComponent>()->size()
                                              : 0;
                    onora::SceneLight light;
                    light.name = "Point Light " + std::to_string(lCount + 1);
                    light.position = pos;
                    const onora::Entity spawned = runtime().addPointLight(light);
                    setSelection(SelectionKind::Light, spawned);
                    pushUndo("Add Point Light", std::move(before), runtime().exportSceneData());
                }
                if (ImGui::MenuItem("Fog Volume")) {
                    onora::SceneData before = runtime().exportSceneData();
                    const size_t vCount = world.tryPool<onora::FogVolumeComponent>() != nullptr
                                              ? world.tryPool<onora::FogVolumeComponent>()->size()
                                              : 0;
                    onora::SceneFogVolume vol;
                    vol.name = "Fog Volume " + std::to_string(vCount + 1);
                    vol.position = pos;
                    const onora::Entity spawned = runtime().addFogVolume(vol);
                    setEntitySelection(spawned);
                    pushUndo("Add Fog Volume", std::move(before), runtime().exportSceneData());
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("+ Light", halfWidth)) {
                onora::SceneData before = runtime().exportSceneData();
                const size_t count = world.tryPool<onora::PointLightComponent>() != nullptr
                                         ? world.tryPool<onora::PointLightComponent>()->size()
                                         : 0;
                onora::SceneLight light;
                light.name = "Point Light " + std::to_string(count + 1);
                light.position = spawnPosInFront();
                const onora::Entity spawned = runtime().addPointLight(light);
                setSelection(SelectionKind::Light, spawned);
                pushUndo("Add Point Light", std::move(before), runtime().exportSceneData());
            }
            ImGui::Spacing();
        }

        ImGui::SetNextItemWidth(-1.0F);
        ImGui::InputTextWithHint("##search", "\uf002  Search...", searchBuf_.data(), searchBuf_.size());
        ImGui::Spacing();

        const std::string_view filter{searchBuf_.data()};

        onora::Entity deleteEntity = onora::Entity::null();
        onora::Entity duplicateTarget = onora::Entity::null();

        if (ImGui::TreeNodeEx(runtime().sceneName().c_str(),
                              ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
            hierarchyEnts_.clear();
            hierarchyLights_.clear();
            if (const auto* xformPool = world.tryPool<onora::TransformComponent>()) {
                for (const onora::Entity e : xformPool->entities()) {
                    const bool isLightOnly =
                        world.has<onora::PointLightComponent>(e) && !world.has<onora::MeshComponent>(e);
                    const bool isCamOnly = world.has<onora::CameraComponent>(e) && !world.has<onora::MeshComponent>(e);
                    if (isCamOnly) {
                        continue;
                    }
                    const auto* nameComp = world.tryGet<onora::NameComponent>(e);
                    const std::string_view itemName = nameComp != nullptr
                                                          ? std::string_view{nameComp->name}
                                                          : std::string_view{isLightOnly ? "Point Light" : "Entity"};
                    if (!matchesSearch(itemName, filter)) {
                        continue;
                    }
                    if (isLightOnly) {
                        hierarchyLights_.push_back(e);
                    } else {
                        hierarchyEnts_.push_back(e);
                    }
                }
            }

            std::array<char, 256> labelBuf{};
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(hierarchyEnts_.size()));
            while (clipper.Step()) {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                    const onora::Entity e = hierarchyEnts_[static_cast<size_t>(row)];
                    const auto* nameComp = world.tryGet<onora::NameComponent>(e);
                    const char* entName = nameComp != nullptr ? nameComp->name.c_str() : "Entity";
                    const auto* col = world.tryGet<onora::ColliderComponent>(e);
                    const char* icon = (col != nullptr && col->isTrigger) ? onora::editor::icons::kLayers
                                                                          : onora::editor::icons::kCube;
                    std::snprintf(labelBuf.data(), labelBuf.size(), "%s  %s", icon, entName);
                    const bool selected = isEntitySelected(e);
                    ImGui::PushID(static_cast<int>(e.index()));
                    if (ImGui::Selectable(labelBuf.data(), selected)) {
                        if (ImGui::GetIO().KeyShift) {
                            toggleEntitySelection(e);
                        } else {
                            setEntitySelection(e);
                        }
                    }
                    if (!playing_ && ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ONORA_MATERIAL_ASSET")) {
                            const std::string_view matName{static_cast<const char*>(payload->Data)};
                            setEntitySelection(e);
                            assignMaterialAssetToEntity(e, matName);
                        }
                        ImGui::EndDragDropTarget();
                    }
                    if (!playing_ && ImGui::BeginPopupContextItem("##entCtx")) {
                        if (ImGui::MenuItem("Focus (F)")) {
                            setEntitySelection(e);
                            focusSelected();
                        }
                        if (ImGui::MenuItem("Duplicate (Ctrl+D)")) {
                            duplicateTarget = e;
                        }
                        if (ImGui::MenuItem("Delete (Del)")) {
                            deleteEntity = e;
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
            }

            for (const onora::Entity e : hierarchyLights_) {
                const auto* nameComp = world.tryGet<onora::NameComponent>(e);
                const char* lightName = nameComp != nullptr ? nameComp->name.c_str() : "Point Light";
                std::snprintf(labelBuf.data(), labelBuf.size(), "%s  %s", onora::editor::icons::kLight, lightName);
                const bool selected = selectionKind_ == SelectionKind::Light && selectedEntity_ == e;
                ImGui::PushID(static_cast<int>(100000U + e.index()));
                if (ImGui::Selectable(labelBuf.data(), selected)) {
                    setSelection(SelectionKind::Light, e);
                }
                if (!playing_ && ImGui::BeginPopupContextItem("##lightCtx")) {
                    if (ImGui::MenuItem("Focus (F)")) {
                        setSelection(SelectionKind::Light, e);
                        focusSelected();
                    }
                    if (ImGui::MenuItem("Delete (Del)")) {
                        deleteEntity = e;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }

            if (matchesSearch("Directional Sun", filter)) {
                const std::string label = std::string{onora::editor::icons::kSun} + "  Directional Sun";
                if (ImGui::Selectable(label.c_str(), selectionKind_ == SelectionKind::SunLight)) {
                    setSelection(SelectionKind::SunLight, onora::Entity::null());
                }
            }
            if (matchesSearch("Main Camera", filter)) {
                const std::string label = std::string{onora::editor::icons::kCamera} + "  Main Camera";
                if (ImGui::Selectable(label.c_str(), selectionKind_ == SelectionKind::Camera)) {
                    setSelection(SelectionKind::Camera, onora::Entity::null());
                }
            }
            ImGui::TreePop();
        }

        if (!duplicateTarget.isNull()) {
            setEntitySelection(duplicateTarget);
            (void)duplicateSelectedEntity();
        }
        if (!deleteEntity.isNull()) {
            onora::SceneData before = runtime().exportSceneData();
            runtime().removeEntity(deleteEntity);
            selectedEntities_.erase(std::remove(selectedEntities_.begin(), selectedEntities_.end(), deleteEntity),
                                    selectedEntities_.end());
            if (selectedEntity_ == deleteEntity) {
                selectedEntity_ = selectedEntities_.empty() ? onora::Entity::null() : selectedEntities_.back();
            }
            pushUndo("Delete Entity", std::move(before), runtime().exportSceneData());
        }

        ImGui::End();
    }

    void drawViewportPanel() {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
        if (!viewportShown_) {
            viewportShown_ = true;
            ImGui::SetWindowCollapsed(kViewportTitle, false);
        }
        if (ImGui::Begin(kViewportTitle, nullptr, ImGuiWindowFlags_NoCollapse)) {
            const ImVec2 winPos = ImGui::GetCursorScreenPos();
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            setDesiredPanelExtent({
                .width = static_cast<uint32_t>(std::max(avail.x, 64.0F)),
                .height = static_cast<uint32_t>(std::max(avail.y, 64.0F)),
            });

            const gfx::Extent2D ext = panelExtent();
            const ImVec2 imgSize{static_cast<float>(ext.width), static_cast<float>(ext.height)};
            ImGui::Image(panelTextureId(), imgSize);
            const bool hovered = ImGui::IsItemHovered();

            if (!playing_ && ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ONORA_MATERIAL_ASSET")) {
                    glm::vec3 ro{};
                    glm::vec3 rd{};
                    onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), winPos, imgSize,
                                                         runtime().view().camera(), ro, rd);
                    const onora::editor::PickResult pick =
                        onora::editor::pickSceneEntity(runtime().world(), ro, rd);
                    if (pick.hit && pick.kind == SelectionKind::Entity) {
                        const std::string_view matName{static_cast<const char*>(payload->Data)};
                        setSelection(pick.kind, pick.entity);
                        assignMaterialAssetToEntity(pick.entity, matName);
                    }
                }
                ImGui::EndDragDropTarget();
            }

            if (!playing_ && !renderViewPaused() && !gizmoEditing_ && !resizeDragging_) {
                updatePreviewCamera(lastDt_, hovered);
            }

            if (!playing_) {
                onora::editor::drawViewportWireframes(ImGui::GetWindowDrawList(), winPos, imgSize,
                                                      runtime().view().camera(), runtime().world(), selectedEntity_,
                                                      selectionKind_, showAllColliders_, selectedEntities_.data(),
                                                      selectedEntities_.size(), showGrid_);
            }

            drawResizeHandles(winPos, imgSize, hovered);
            drawViewportGizmo(winPos, imgSize);

            const bool greyboxActive = !playing_ && greyboxShape_ != GreyboxShape::None;
            const bool openingTool =
                greyboxShape_ == GreyboxShape::DoorOpening || greyboxShape_ == GreyboxShape::WindowOpening;
            if (greyboxActive && openingTool) {
                handleOpeningTool(winPos, imgSize, hovered);
            } else if (greyboxActive) {
                auto pointerSurface = [&](glm::vec3& outPoint, glm::vec3& outNormal) -> bool {
                    glm::vec3 ro{};
                    glm::vec3 rd{};
                    onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), winPos, imgSize,
                                                         runtime().view().camera(), ro, rd);
                    const onora::editor::PickResult pick =
                        onora::editor::pickSceneEntity(runtime().world(), ro, rd);
                    if (pick.hit && pick.kind == SelectionKind::Entity && pick.distance > 0.05F &&
                        glm::length(pick.normal) > 0.01F) {
                        outPoint = pick.point;
                        outNormal = pick.normal;
                        return true;
                    }
                    if (std::abs(rd.y) > 1e-5F) {
                        const float t = -ro.y / rd.y;
                        if (t > 0.0F) {
                            outPoint = ro + (rd * t);
                            outNormal = {0.0F, 1.0F, 0.0F};
                            return true;
                        }
                    }
                    return false;
                };
                auto updateGreyboxCurrent = [&]() {
                    glm::vec3 ro{};
                    glm::vec3 rd{};
                    onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), winPos, imgSize,
                                                         runtime().view().camera(), ro, rd);
                    if (std::abs(rd.y) <= 1e-5F) {
                        return;
                    }
                    const float t = (greyboxBaseY_ - ro.y) / rd.y;
                    if (t <= 0.0F) {
                        return;
                    }
                    const glm::vec3 p = ro + (rd * t);
                    greyboxCurrent_ = {snapGreybox(p.x), greyboxBaseY_, snapGreybox(p.z)};
                };

                if (!greyboxDragging_ && hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
                    glm::vec3 hitPoint{};
                    glm::vec3 hitNormal{};
                    if (pointerSurface(hitPoint, hitNormal)) {
                        greyboxBaseY_ = hitNormal.y > 0.3F ? hitPoint.y : 0.0F;
                        greyboxAnchor_ = {snapGreybox(hitPoint.x), greyboxBaseY_, snapGreybox(hitPoint.z)};
                        greyboxCurrent_ = greyboxAnchor_;
                        greyboxDragging_ = true;
                    }
                }

                if (greyboxDragging_) {
                    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                        ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                        greyboxDragging_ = false;
                    } else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                        updateGreyboxCurrent();
                    } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        updateGreyboxCurrent();
                        std::vector<onora::SceneEntity> plan;
                        (void)greyboxPlan(greyboxAnchor_, greyboxCurrent_, greyboxBaseY_, plan);
                        spawnGreyboxPlan(plan);
                        greyboxDragging_ = false;
                    }
                }

                if (greyboxDragging_) {
                    std::vector<onora::SceneEntity> plan;
                    const std::string dims = greyboxPlan(greyboxAnchor_, greyboxCurrent_, greyboxBaseY_, plan);
                    ImDrawList* vpDraw = ImGui::GetWindowDrawList();
                    vpDraw->PushClipRect(winPos, ImVec2{winPos.x + imgSize.x, winPos.y + imgSize.y}, true);
                    static constexpr std::array<glm::vec3, 8> kBoxCorners{{
                        {-0.5F, 0.0F, -0.5F}, {0.5F, 0.0F, -0.5F}, {0.5F, 0.0F, 0.5F}, {-0.5F, 0.0F, 0.5F},
                        {-0.5F, 1.0F, -0.5F}, {0.5F, 1.0F, -0.5F}, {0.5F, 1.0F, 0.5F}, {-0.5F, 1.0F, 0.5F},
                    }};
                    static constexpr std::array<std::array<int, 2>, 12> kBoxEdges{{
                        {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                        {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
                    }};
                    static constexpr std::array<glm::vec3, 6> kRampCorners{{
                        {-0.5F, 0.0F, -0.5F}, {-0.5F, 0.0F, 0.5F}, {-0.5F, 1.0F, 0.5F},
                        {0.5F, 0.0F, -0.5F},  {0.5F, 0.0F, 0.5F},  {0.5F, 1.0F, 0.5F},
                    }};
                    static constexpr std::array<std::array<int, 2>, 9> kRampEdges{{
                        {0, 1}, {1, 2}, {2, 0}, {3, 4}, {4, 5}, {5, 3}, {0, 3}, {1, 4}, {2, 5},
                    }};
                    auto drawPreviewShape = [&](const onora::SceneEntity& ent, const auto& corners, const auto& edges) {
                        glm::mat4 m{1.0F};
                        m = glm::translate(m, ent.position);
                        m = glm::rotate(m, glm::radians(ent.rotationDeg.y), glm::vec3{0.0F, 1.0F, 0.0F});
                        m = glm::rotate(m, glm::radians(ent.rotationDeg.x), glm::vec3{1.0F, 0.0F, 0.0F});
                        m = glm::rotate(m, glm::radians(ent.rotationDeg.z), glm::vec3{0.0F, 0.0F, 1.0F});
                        m = glm::scale(m, ent.scale);
                        ImVec2 pts[8]{};
                        bool ok[8]{};
                        for (size_t i = 0; i < corners.size() && i < 8; ++i) {
                            const glm::vec3 wp = glm::vec3{m * glm::vec4{corners[i], 1.0F}};
                            glm::vec2 px{};
                            ok[i] = runtime().worldToScreen(wp, px);
                            pts[i] = ImVec2{winPos.x + px.x, winPos.y + px.y};
                        }
                        for (const auto& edge : edges) {
                            if (ok[static_cast<size_t>(edge[0])] && ok[static_cast<size_t>(edge[1])]) {
                                vpDraw->AddLine(pts[static_cast<size_t>(edge[0])],
                                                pts[static_cast<size_t>(edge[1])],
                                                onora::editor::palette::kAccent, 2.0F);
                            }
                        }
                    };
                    for (const onora::SceneEntity& ent : plan) {
                        if (ent.asset == onora::kGreyboxRampAsset) {
                            drawPreviewShape(ent, kRampCorners, kRampEdges);
                        } else {
                            drawPreviewShape(ent, kBoxCorners, kBoxEdges);
                        }
                    }
                    const ImVec2 mouse = ImGui::GetMousePos();
                    const ImVec2 tpos{mouse.x + 16.0F, mouse.y + 18.0F};
                    vpDraw->AddText(ImVec2{tpos.x + 1.0F, tpos.y + 1.0F}, IM_COL32(0, 0, 0, 200), dims.c_str());
                    vpDraw->AddText(tpos, onora::editor::palette::kAccent, dims.c_str());
                    vpDraw->PopClipRect();
                }
            }

            if (boxSelecting_) {
                boxSelectCurrent_ = ImGui::GetMousePos();
                ImDrawList* selDraw = ImGui::GetWindowDrawList();
                selDraw->PushClipRect(winPos, ImVec2{winPos.x + imgSize.x, winPos.y + imgSize.y}, true);
                ImVec2 selMin{boxSelectStart_.x, boxSelectStart_.y};
                ImVec2 selMax{boxSelectCurrent_.x, boxSelectCurrent_.y};
                if (selMin.x > selMax.x) {
                    std::swap(selMin.x, selMax.x);
                }
                if (selMin.y > selMax.y) {
                    std::swap(selMin.y, selMax.y);
                }
                selDraw->AddRectFilled(selMin, selMax, IM_COL32(242, 243, 245, 26));
                selDraw->AddRect(selMin, selMax, onora::editor::palette::kAccent, 0.0F, 0, 1.5F);
                selDraw->PopClipRect();
                if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                    ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    boxSelecting_ = false;
                } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    const float dragW = std::abs(boxSelectCurrent_.x - boxSelectStart_.x);
                    const float dragH = std::abs(boxSelectCurrent_.y - boxSelectStart_.y);
                    if (dragW < 4.0F && dragH < 4.0F) {
                        glm::vec3 ro{};
                        glm::vec3 rd{};
                        onora::editor::screenPointToWorldRay(boxSelectCurrent_, winPos, imgSize,
                                                             runtime().view().camera(), ro, rd);
                        const onora::editor::PickResult pick =
                            onora::editor::pickSceneEntity(runtime().world(), ro, rd);
                        if (pick.hit) {
                            if (pick.kind == SelectionKind::Entity) {
                                if (boxSelectAdd_) {
                                    toggleEntitySelection(pick.entity);
                                } else {
                                    setEntitySelection(pick.entity);
                                }
                            } else {
                                setSelection(pick.kind, pick.entity);
                            }
                        } else if (!boxSelectAdd_) {
                            setEntitySelection(onora::Entity::null());
                        }
                    } else {
                        std::vector<onora::Entity> hits;
                        runtime().world().each<onora::TransformComponent, onora::MeshComponent>(
                            [&](const onora::Entity entity, const onora::TransformComponent& xf,
                                const onora::MeshComponent& mesh) {
                                if (mesh.asset.empty()) {
                                    return;
                                }
                                if (const auto* hier = runtime().world().tryGet<onora::HierarchyComponent>(entity);
                                    hier != nullptr && !hier->parent.isNull()) {
                                    return;
                                }
                                glm::vec3 localMin{};
                                glm::vec3 localMax{};
                                if (!resizeBoundsForAsset(mesh.asset, localMin, localMax)) {
                                    return;
                                }
                                const glm::mat4 worldMat = xf.localMatrix();
                                float minX = 1.0e30F;
                                float minY = 1.0e30F;
                                float maxX = -1.0e30F;
                                float maxY = -1.0e30F;
                                bool any = false;
                                for (int i = 0; i < 8; ++i) {
                                    const glm::vec3 corner{(i & 1) != 0 ? localMax.x : localMin.x,
                                                           (i & 2) != 0 ? localMax.y : localMin.y,
                                                           (i & 4) != 0 ? localMax.z : localMin.z};
                                    const glm::vec3 wp = glm::vec3{worldMat * glm::vec4{corner, 1.0F}};
                                    glm::vec2 px{};
                                    if (!runtime().worldToScreen(wp, px)) {
                                        continue;
                                    }
                                    const ImVec2 sp{winPos.x + px.x, winPos.y + px.y};
                                    minX = std::min(minX, sp.x);
                                    minY = std::min(minY, sp.y);
                                    maxX = std::max(maxX, sp.x);
                                    maxY = std::max(maxY, sp.y);
                                    any = true;
                                }
                                if (!any) {
                                    return;
                                }
                                const ImVec2 a{boxSelectStart_.x, boxSelectStart_.y};
                                const ImVec2 b{boxSelectCurrent_.x, boxSelectCurrent_.y};
                                const float rMinX = std::min(a.x, b.x);
                                const float rMaxX = std::max(a.x, b.x);
                                const float rMinY = std::min(a.y, b.y);
                                const float rMaxY = std::max(a.y, b.y);
                                if (maxX < rMinX || minX > rMaxX || maxY < rMinY || minY > rMaxY) {
                                    return;
                                }
                                hits.push_back(entity);
                            });
                        if (boxSelectAdd_) {
                            if (selectionKind_ != SelectionKind::Entity) {
                                selectedEntities_.clear();
                                selectionKind_ = SelectionKind::Entity;
                            }
                            for (const onora::Entity e : hits) {
                                if (!isEntitySelected(e)) {
                                    selectedEntities_.push_back(e);
                                }
                            }
                            if (!selectedEntities_.empty()) {
                                selectedEntity_ = selectedEntities_.back();
                            }
                        } else {
                            setEntitySelectionList(hits);
                        }
                    }
                    boxSelecting_ = false;
                }
            } else if (!greyboxActive && !resizeDragging_ && !playing_ && hovered && !ImGuizmo::IsOver() &&
                       !ImGuizmo::IsUsing() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                glm::vec3 ro{};
                glm::vec3 rd{};
                onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), winPos, imgSize, runtime().view().camera(),
                                                     ro, rd);
                const onora::editor::PickResult pick = onora::editor::pickSceneEntity(runtime().world(), ro, rd);
                const bool shift = ImGui::GetIO().KeyShift;
                if (activeTool_ == GizmoTool::Select || !pick.hit) {
                    boxSelecting_ = true;
                    boxSelectAdd_ = shift;
                    boxSelectStart_ = ImGui::GetMousePos();
                    boxSelectCurrent_ = boxSelectStart_;
                } else if (pick.hit) {
                    if (pick.kind == SelectionKind::Entity) {
                        if (shift) {
                            toggleEntitySelection(pick.entity);
                        } else {
                            setEntitySelection(pick.entity);
                        }
                    } else {
                        setSelection(pick.kind, pick.entity);
                    }
                }
            }

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 pillPos{winPos.x + 10.0F, winPos.y + 10.0F};
            const char* stateStr = playing_ ? "GAME (Esc: Stop)" : (renderViewPaused() ? "PAUSED" : "PERSP");
            const std::string pillText =
                std::string{stateStr} + "  " + std::to_string(ext.width) + "x" + std::to_string(ext.height);
            const ImVec2 textSize = ImGui::CalcTextSize(pillText.c_str());
            const ImVec2 pillMax{pillPos.x + textSize.x + 18.0F, pillPos.y + textSize.y + 8.0F};
            dl->AddRectFilled(pillPos, pillMax, IM_COL32(10, 10, 11, 220), 3.0F);
            dl->AddRect(pillPos, pillMax, onora::editor::palette::kBorder, 3.0F);
            const ImU32 textCol =
                playing_ ? onora::editor::palette::kPlayGreen : onora::editor::palette::kTextSecondary;
            dl->AddText(ImVec2{pillPos.x + 9.0F, pillPos.y + 4.0F}, textCol, pillText.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }

    auto resizeBoundsForAsset(const std::string& asset, glm::vec3& outMin, glm::vec3& outMax) -> bool {
        const std::string scenePath = runtime().activeScenePath().string();
        if (scenePath != resizeBoundsScenePath_) {
            resizeBoundsScenePath_ = scenePath;
            resizeBoundsCache_.clear();
        }
        const auto it = resizeBoundsCache_.find(asset);
        if (it != resizeBoundsCache_.end()) {
            outMin = it->second.first;
            outMax = it->second.second;
            return true;
        }
        if (!runtime().meshLocalBounds(asset, outMin, outMax)) {
            return false;
        }
        resizeBoundsCache_.emplace(asset, std::pair<glm::vec3, glm::vec3>{outMin, outMax});
        return true;
    }

    void collectResizeSnapPlanes(const onora::Entity target, const glm::vec3& axisWorld,
                                 const glm::vec3& latA, const glm::vec3& latB, const float movingMinA,
                                 const float movingMaxA, const float movingMinB, const float movingMaxB,
                                 const float lateralTolerance) {
        resizeSnapPlanes_.clear();
        auto& world = runtime().world();
        auto intervalGap = [](const float aMin, const float aMax, const float bMin, const float bMax) {
            return std::max({0.0F, aMin - bMax, bMin - aMax});
        };
        world.each<onora::TransformComponent, onora::MeshComponent>(
            [&](const onora::Entity entity, const onora::TransformComponent& xf, const onora::MeshComponent& mesh) {
                if (entity == target || mesh.asset.empty()) {
                    return;
                }
                glm::vec3 localMin{};
                glm::vec3 localMax{};
                if (!resizeBoundsForAsset(mesh.asset, localMin, localMax)) {
                    return;
                }
                const glm::mat4 worldMat = xf.worldMatrix;
                bool axisAligned = false;
                for (int k = 0; k < 3; ++k) {
                    const glm::vec3 col{worldMat[k]};
                    const float len = glm::length(col);
                    if (len <= 1e-6F) {
                        continue;
                    }
                    const glm::vec3 worldAxis = col / len;
                    if (std::abs(glm::dot(worldAxis, axisWorld)) > 0.9F) {
                        axisAligned = true;
                        break;
                    }
                }
                if (!axisAligned) {
                    return;
                }
                float minProj = 1.0e30F;
                float maxProj = -1.0e30F;
                float minA = 1.0e30F;
                float maxA = -1.0e30F;
                float minB = 1.0e30F;
                float maxB = -1.0e30F;
                for (int i = 0; i < 8; ++i) {
                    const glm::vec3 corner{(i & 1) != 0 ? localMax.x : localMin.x,
                                           (i & 2) != 0 ? localMax.y : localMin.y,
                                           (i & 4) != 0 ? localMax.z : localMin.z};
                    const glm::vec3 wp = glm::vec3{worldMat * glm::vec4{corner, 1.0F}};
                    const float proj = glm::dot(wp, axisWorld);
                    minProj = std::min(minProj, proj);
                    maxProj = std::max(maxProj, proj);
                    const float pa = glm::dot(wp, latA);
                    const float pb = glm::dot(wp, latB);
                    minA = std::min(minA, pa);
                    maxA = std::max(maxA, pa);
                    minB = std::min(minB, pb);
                    maxB = std::max(maxB, pb);
                }
                if (intervalGap(movingMinA, movingMaxA, minA, maxA) > lateralTolerance ||
                    intervalGap(movingMinB, movingMaxB, minB, maxB) > lateralTolerance) {
                    return;
                }
                std::string name = "Mesh";
                if (const auto* nc = world.tryGet<onora::NameComponent>(entity); nc != nullptr && !nc->name.empty()) {
                    name = nc->name;
                }
                resizeSnapPlanes_.push_back(ResizeSnapPlane{.coord = minProj, .label = name});
                resizeSnapPlanes_.push_back(ResizeSnapPlane{.coord = maxProj, .label = name});
            });
        if (std::abs(axisWorld.y) > 0.9F) {
            resizeSnapPlanes_.push_back(ResizeSnapPlane{.coord = 0.0F, .label = "Ground"});
        }
    }

    void drawResizeHandles(const ImVec2 origin, const ImVec2 size, const bool viewportHovered) {
        if (playing_ || greyboxShape_ != GreyboxShape::None || size.x < 32.0F || size.y < 32.0F) {
            resizeDragging_ = false;
            resizeDirty_ = false;
            return;
        }
        if (activeTool_ == GizmoTool::Rotate && !resizeDragging_) {
            return;
        }
        auto& world = runtime().world();
        const onora::Entity target = resizeDragging_ ? resizeEntity_ : selectedEntity_;
        if (selectionKind_ != SelectionKind::Entity || !world.valid(target)) {
            resizeDragging_ = false;
            return;
        }
        if (!resizeDragging_ && selectedEntities_.size() > 1) {
            return;
        }
        if (const auto* hier = world.tryGet<onora::HierarchyComponent>(target);
            hier != nullptr && !hier->parent.isNull()) {
            resizeDragging_ = false;
            return;
        }
        auto* xf = world.tryGet<onora::TransformComponent>(target);
        const auto* mesh = world.tryGet<onora::MeshComponent>(target);
        if (xf == nullptr || mesh == nullptr || mesh->asset.empty()) {
            resizeDragging_ = false;
            return;
        }
        glm::vec3 localMin{};
        glm::vec3 localMax{};
        if (!resizeDragging_) {
            if (!resizeBoundsForAsset(mesh->asset, localMin, localMax)) {
                return;
            }
        }
        if (resizeDragging_) {
            localMin = resizeLocalMin_;
            localMax = resizeLocalMax_;
        }
        const glm::vec3 span = localMax - localMin;
        if (span.x <= 1e-4F || span.y <= 1e-4F || span.z <= 1e-4F) {
            resizeDragging_ = false;
            return;
        }
        glm::mat4 rot{1.0F};
        rot = glm::rotate(rot, glm::radians(xf->rotationDeg.y), glm::vec3{0.0F, 1.0F, 0.0F});
        rot = glm::rotate(rot, glm::radians(xf->rotationDeg.x), glm::vec3{1.0F, 0.0F, 0.0F});
        rot = glm::rotate(rot, glm::radians(xf->rotationDeg.z), glm::vec3{0.0F, 0.0F, 1.0F});
        const auto localToWorld = [&](const glm::vec3& p) {
            return xf->position + glm::vec3{rot * glm::vec4{xf->scale * p, 1.0F}};
        };
        auto applyResize = [&]() {
            glm::vec3 ro{};
            glm::vec3 rd{};
            onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), origin, size, runtime().view().camera(), ro, rd);
            const float b = glm::dot(resizeAxisWorld_, rd);
            const float denom = 1.0F - (b * b);
            float delta = 0.0F;
            bool valid = false;
            if (denom > 1e-4F) {
                const glm::vec3 w0 = resizeStartHandle_ - ro;
                const float d = glm::dot(resizeAxisWorld_, w0);
                const float e = glm::dot(rd, w0);
                delta = (b * e - d) / denom;
                valid = true;
            } else {
                const float d = glm::dot(rd, resizeAxisWorld_);
                if (std::abs(d) > 1e-5F) {
                    const float t = glm::dot(resizeStartHandle_ - ro, resizeAxisWorld_) / d;
                    delta = glm::dot(ro + (rd * t) - resizeStartHandle_, resizeAxisWorld_);
                    valid = true;
                }
            }
            if (!valid) {
                return;
            }
            const float axisSpan = resizeLocalMax_[resizeAxis_] - resizeLocalMin_[resizeAxis_];
            if (axisSpan <= 1e-5F) {
                return;
            }
            constexpr float kMinExtent = 0.05F;
            const float freeFaceProj = glm::dot(resizeStartHandle_, resizeAxisWorld_) + delta;
            const bool overrideAll = ImGui::GetIO().KeyAlt;
            const bool ignoreGeometry = overrideAll || ImGui::GetIO().KeyShift;
            const float grid = (!overrideAll && (snapEnabled_ || ImGui::GetIO().KeyCtrl))
                                   ? std::max(greyboxGrid_, 0.05F)
                                   : 0.0F;
            float newExtent =
                (axisSpan * resizeStartScale_[resizeAxis_]) + (static_cast<float>(resizeSide_) * delta);
            bool snappedGeometry = false;
            if (!ignoreGeometry) {
                const float threshold = std::max(0.25F, std::min(greyboxGrid_ * 0.5F, 1.0F));
                float bestDist = threshold;
                const ResizeSnapPlane* bestPlane = nullptr;
                for (const ResizeSnapPlane& plane : resizeSnapPlanes_) {
                    const float dist = std::abs(plane.coord - freeFaceProj);
                    if (dist >= bestDist) {
                        continue;
                    }
                    const float candidate = resizeSide_ > 0 ? (plane.coord - resizeStartFixedProj_)
                                                            : (resizeStartFixedProj_ - plane.coord);
                    if (candidate < kMinExtent) {
                        continue;
                    }
                    bestDist = dist;
                    bestPlane = &plane;
                }
                if (bestPlane != nullptr) {
                    newExtent = resizeSide_ > 0 ? (bestPlane->coord - resizeStartFixedProj_)
                                                : (resizeStartFixedProj_ - bestPlane->coord);
                    newExtent = std::max(newExtent, kMinExtent);
                    resizeSnapLabel_ = "Snap: " + bestPlane->label;
                    snappedGeometry = true;
                }
            }
            if (!snappedGeometry) {
                if (grid > 0.01F) {
                    int worldAxis = -1;
                    for (int k = 0; k < 3; ++k) {
                        if (std::abs(resizeAxisWorld_[k]) > 0.999F) {
                            worldAxis = k;
                        }
                    }
                    if (worldAxis >= 0) {
                        const float snappedCoord = std::round(freeFaceProj / grid) * grid;
                        const float candidate = resizeSide_ > 0 ? (snappedCoord - resizeStartFixedProj_)
                                                                : (resizeStartFixedProj_ - snappedCoord);
                        if (candidate >= kMinExtent) {
                            newExtent = candidate;
                        } else {
                            newExtent = std::max(std::round(newExtent / grid) * grid, grid);
                        }
                    } else {
                        newExtent = std::max(std::round(newExtent / grid) * grid, grid);
                    }
                    resizeSnapLabel_ = "Snap: Grid";
                } else {
                    newExtent = std::max(newExtent, kMinExtent);
                    resizeSnapLabel_ = overrideAll ? "Free (Alt)" : "Free";
                }
            }
            const float newScale = newExtent / axisSpan;
            const float fixedCoord = resizeSide_ > 0 ? resizeLocalMin_[resizeAxis_] : resizeLocalMax_[resizeAxis_];
            xf->scale[resizeAxis_] = newScale;
            xf->position =
                resizeStartPosition_ + (resizeAxisWorld_ * ((resizeStartScale_[resizeAxis_] - newScale) * fixedCoord));
            runtime().syncEntity(resizeEntity_);
            resizeDirty_ = true;
        };
        if (resizeDragging_) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                xf->position = resizeStartPosition_;
                xf->scale = resizeStartScale_;
                runtime().syncEntity(resizeEntity_);
                resizeDragging_ = false;
                resizeDirty_ = false;
                return;
            }
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                applyResize();
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                applyResize();
                if (resizeDirty_) {
                    pushUndo("Resize", std::move(resizeBefore_), runtime().exportSceneData());
                }
                resizeDragging_ = false;
                resizeDirty_ = false;
            }
        }
        struct FaceHandle {
            int axis = 0;
            int side = 1;
            glm::vec3 worldPos{0.0F};
            ImVec2 screen{};
            bool visible = false;
        };
        std::array<FaceHandle, 6> handles{};
        size_t handleCount = 0;
        const glm::vec3 camPos = runtime().view().camera().position;
        for (int axis = 0; axis < 3; ++axis) {
            for (int side : {-1, 1}) {
                glm::vec3 lp{0.0F};
                for (int j = 0; j < 3; ++j) {
                    if (j == axis) {
                        lp[j] = side > 0 ? localMax[j] : localMin[j];
                    } else {
                        lp[j] = (localMin[j] + localMax[j]) * 0.5F;
                    }
                }
                const glm::vec3 wp = localToWorld(lp);
                const glm::vec3 axisUnit = axis == 0 ? glm::vec3{1.0F, 0.0F, 0.0F}
                                                      : (axis == 1 ? glm::vec3{0.0F, 1.0F, 0.0F} : glm::vec3{0.0F, 0.0F, 1.0F});
                const glm::vec3 normal = glm::normalize(glm::vec3{rot * glm::vec4{axisUnit * static_cast<float>(side), 0.0F}});
                const bool frontFacing = glm::dot(camPos - wp, normal) > 0.0F;
                glm::vec2 px{};
                const bool projected = runtime().worldToScreen(wp, px);
                handles[handleCount] = FaceHandle{
                    .axis = axis,
                    .side = side,
                    .worldPos = wp,
                    .screen = ImVec2{origin.x + px.x, origin.y + px.y},
                    .visible = frontFacing && projected,
                };
                ++handleCount;
            }
        }
        int hoveredHandle = -1;
        const ImVec2 mouse = ImGui::GetMousePos();
        if (!resizeDragging_) {
            float bestDist = 12.0F * 12.0F;
            for (size_t i = 0; i < handleCount; ++i) {
                if (!handles[i].visible) {
                    continue;
                }
                const float dx = mouse.x - handles[i].screen.x;
                const float dy = mouse.y - handles[i].screen.y;
                const float d2 = (dx * dx) + (dy * dy);
                if (d2 < bestDist) {
                    bestDist = d2;
                    hoveredHandle = static_cast<int>(i);
                }
            }
            if (hoveredHandle >= 0 && viewportHovered && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const FaceHandle& h = handles[static_cast<size_t>(hoveredHandle)];
                resizeDragging_ = true;
                resizeDirty_ = false;
                resizeEntity_ = target;
                resizeAxis_ = h.axis;
                resizeSide_ = h.side;
                const glm::vec3 axisUnit = h.axis == 0 ? glm::vec3{1.0F, 0.0F, 0.0F}
                                                       : (h.axis == 1 ? glm::vec3{0.0F, 1.0F, 0.0F}
                                                                      : glm::vec3{0.0F, 0.0F, 1.0F});
                resizeAxisWorld_ = glm::normalize(glm::vec3{rot * glm::vec4{axisUnit, 0.0F}});
                resizeStartHandle_ = h.worldPos;
                resizeStartPosition_ = xf->position;
                resizeStartScale_ = xf->scale;
                resizeLocalMin_ = localMin;
                resizeLocalMax_ = localMax;
                glm::vec3 fixedLocal{0.0F};
                fixedLocal[resizeAxis_] = resizeSide_ > 0 ? localMin[resizeAxis_] : localMax[resizeAxis_];
                resizeStartFixedProj_ = glm::dot(localToWorld(fixedLocal), resizeAxisWorld_);
                resizeSnapLabel_ = "Free";
                const glm::vec3 latRef = std::abs(resizeAxisWorld_.x) < 0.9F ? glm::vec3{1.0F, 0.0F, 0.0F}
                                                                             : glm::vec3{0.0F, 1.0F, 0.0F};
                const glm::vec3 latA = glm::normalize(glm::cross(resizeAxisWorld_, latRef));
                const glm::vec3 latB = glm::normalize(glm::cross(resizeAxisWorld_, latA));
                float movingMinA = 1.0e30F;
                float movingMaxA = -1.0e30F;
                float movingMinB = 1.0e30F;
                float movingMaxB = -1.0e30F;
                for (int c = 0; c < 4; ++c) {
                    glm::vec3 corner{0.0F};
                    corner[resizeAxis_] = resizeSide_ > 0 ? localMax[resizeAxis_] : localMin[resizeAxis_];
                    const int a0 = resizeAxis_ == 0 ? 1 : 0;
                    const int a1 = resizeAxis_ == 2 ? 1 : 2;
                    corner[a0] = (c & 1) != 0 ? localMax[a0] : localMin[a0];
                    corner[a1] = (c & 2) != 0 ? localMax[a1] : localMin[a1];
                    const glm::vec3 wp = localToWorld(corner);
                    const float pa = glm::dot(wp, latA);
                    const float pb = glm::dot(wp, latB);
                    movingMinA = std::min(movingMinA, pa);
                    movingMaxA = std::max(movingMaxA, pa);
                    movingMinB = std::min(movingMinB, pb);
                    movingMaxB = std::max(movingMaxB, pb);
                }
                const float snapThreshold = std::max(0.25F, std::min(greyboxGrid_ * 0.5F, 1.0F));
                collectResizeSnapPlanes(target, resizeAxisWorld_, latA, latB, movingMinA, movingMaxA, movingMinB,
                                        movingMaxB, snapThreshold);
                resizeBefore_ = runtime().exportSceneData();
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            }
        }
        if (hoveredHandle >= 0) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(origin, ImVec2{origin.x + size.x, origin.y + size.y}, true);
        static constexpr std::array<std::array<int, 2>, 12> kBoxEdges{{
            {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
        }};
        std::array<glm::vec3, 8> corners{};
        for (int i = 0; i < 8; ++i) {
            corners[i] = localToWorld(glm::vec3{(i & 1) != 0 ? localMax.x : localMin.x,
                                                (i & 2) != 0 ? localMax.y : localMin.y,
                                                (i & 4) != 0 ? localMax.z : localMin.z});
        }
        std::array<ImVec2, 8> projected{};
        std::array<bool, 8> validCorner{};
        for (int i = 0; i < 8; ++i) {
            glm::vec2 px{};
            validCorner[i] = runtime().worldToScreen(corners[i], px);
            projected[i] = ImVec2{origin.x + px.x, origin.y + px.y};
        }
        for (const auto& edge : kBoxEdges) {
            if (validCorner[static_cast<size_t>(edge[0])] && validCorner[static_cast<size_t>(edge[1])]) {
                dl->AddLine(projected[static_cast<size_t>(edge[0])], projected[static_cast<size_t>(edge[1])],
                            IM_COL32(242, 243, 245, 65), 1.0F);
            }
        }
        for (size_t i = 0; i < handleCount; ++i) {
            const FaceHandle& h = handles[i];
            if (!h.visible) {
                continue;
            }
            const bool active = resizeDragging_ && h.axis == resizeAxis_ && h.side == resizeSide_;
            const bool hot = active || static_cast<int>(i) == hoveredHandle;
            const float half = hot ? 5.5F : 4.0F;
            const ImVec2 a{h.screen.x - half, h.screen.y - half};
            const ImVec2 b{h.screen.x + half, h.screen.y + half};
            dl->AddRectFilled(a, b, hot ? onora::editor::palette::kAccentHover : onora::editor::palette::kAccent, 1.0F);
            dl->AddRect(a, b, onora::editor::palette::kBgVoid, 1.0F, 0, 1.0F);
        }
        if (resizeDragging_) {
            const glm::vec3 dims{span.x * xf->scale.x, span.y * xf->scale.y, span.z * xf->scale.z};
            const std::string label = std::format("{:.2f} x {:.2f} x {:.2f} m  |  {}", dims.x, dims.y, dims.z,
                                                  resizeSnapLabel_.empty() ? "Free" : resizeSnapLabel_);
            const ImVec2 tpos{mouse.x + 16.0F, mouse.y + 18.0F};
            dl->AddText(ImVec2{tpos.x + 1.0F, tpos.y + 1.0F}, IM_COL32(0, 0, 0, 200), label.c_str());
            dl->AddText(tpos, onora::editor::palette::kAccent, label.c_str());
        }
        dl->PopClipRect();
    }

    void drawViewportGizmo(const ImVec2 origin, const ImVec2 size) {
        if (playing_ || activeTool_ == GizmoTool::Select || greyboxShape_ != GreyboxShape::None || resizeDragging_ ||
            size.x < 64.0F || size.y < 64.0F) {
            gizmoEditing_ = false;
            return;
        }
        auto& world = runtime().world();
        const bool validSel = world.valid(selectedEntity_) && world.has<onora::TransformComponent>(selectedEntity_);
        const bool isEntity = selectionKind_ == SelectionKind::Entity && validSel;
        const bool isLight = selectionKind_ == SelectionKind::Light && validSel &&
                             world.has<onora::PointLightComponent>(selectedEntity_);
        if (!isEntity && !isLight) {
            gizmoEditing_ = false;
            return;
        }

        ImGuizmo::OPERATION op = ImGuizmo::TRANSLATE;
        if (activeTool_ == GizmoTool::Rotate) {
            op = ImGuizmo::ROTATE;
        } else if (activeTool_ == GizmoTool::Scale) {
            op = ImGuizmo::SCALE;
        }
        if (isLight) {
            op = ImGuizmo::TRANSLATE;
        }

        const float aspect = size.x / size.y;
        const CameraInfo camInfo = runtime().view().camera().info(aspect);
        glm::mat4 viewMat = camInfo.view;
        glm::mat4 projMat = camInfo.proj;
        projMat[1][1] = -projMat[1][1];

        auto& xf = world.get<onora::TransformComponent>(selectedEntity_);
        glm::mat4 model = isEntity ? xf.localMatrix() : glm::translate(glm::mat4{1.0F}, xf.position);

        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetDrawlist();
        ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);

        const ImGuizmo::MODE mode = (gizmoLocal_ && op != ImGuizmo::SCALE) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
        float snapValues[3]{};
        const float* snapPtr = nullptr;
        if (snapEnabled_ || ImGui::GetIO().KeyCtrl) {
            const float step =
                op == ImGuizmo::ROTATE ? snapRotate_ : (op == ImGuizmo::SCALE ? snapScale_ : snapTranslate_);
            snapValues[0] = step;
            snapValues[1] = step;
            snapValues[2] = step;
            snapPtr = snapValues;
        }

        const glm::mat4 modelBefore = model;
        const bool manipulated = ImGuizmo::Manipulate(glm::value_ptr(viewMat), glm::value_ptr(projMat), op, mode,
                                                      glm::value_ptr(model), nullptr, snapPtr);
        const bool usingNow = ImGuizmo::IsUsing();
        if (usingNow && !gizmoEditing_) {
            gizmoEditing_ = true;
            gizmoBefore_ = runtime().exportSceneData();
            gizmoDirty_ = false;
        }

        if (manipulated) {
            gizmoDirty_ = true;
            if (isEntity) {
                const glm::mat4 delta = model * glm::inverse(modelBefore);
                decomposeWorldMatrix(model, xf.position, xf.rotationDeg, xf.scale);
                runtime().syncEntity(selectedEntity_);
                if (selectedEntities_.size() > 1) {
                    for (const onora::Entity other : selectedEntities_) {
                        if (other == selectedEntity_ || !world.valid(other)) {
                            continue;
                        }
                        if (const auto* hier = world.tryGet<onora::HierarchyComponent>(other);
                            hier != nullptr && !hier->parent.isNull()) {
                            continue;
                        }
                        auto* oxf = world.tryGet<onora::TransformComponent>(other);
                        if (oxf == nullptr) {
                            continue;
                        }
                        const glm::mat4 otherNew = delta * oxf->localMatrix();
                        decomposeWorldMatrix(otherNew, oxf->position, oxf->rotationDeg, oxf->scale);
                        runtime().syncEntity(other);
                    }
                }
            } else {
                xf.position = glm::vec3{model[3]};
                runtime().syncLight(selectedEntity_);
            }
        }

        if (!usingNow && gizmoEditing_) {
            gizmoEditing_ = false;
            if (gizmoDirty_) {
                pushUndo("Gizmo Transform", std::move(gizmoBefore_), runtime().exportSceneData());
            }
        }
    }

    void drawScriptInspectorSection(onora::World& world, const onora::Entity target) {
        onora::editor::sectionLabel("SCRIPTS");
        if (auto* sc = world.tryGet<onora::ScriptComponent>(target)) {
            int removeIdx = -1;
            for (size_t si = 0; si < sc->slots.size(); ++si) {
                ImGui::PushID(static_cast<int>(si));
                if (ImGui::Checkbox("##en", &sc->slots[si].enabled)) {
                    sc->slots[si].enabled = !sc->slots[si].enabled;
                    onora::SceneData before = runtime().exportSceneData();
                    sc->slots[si].enabled = !sc->slots[si].enabled;
                    pushUndo("Toggle Script", std::move(before), runtime().exportSceneData());
                }
                ImGui::SameLine();
                ImGui::TextUnformatted(sc->slots[si].typeName.c_str());
                ImGui::SameLine();
                if (!playing_ && onora::editor::actionButton("x", 24.0F, true)) {
                    removeIdx = static_cast<int>(si);
                }
                ImGui::PopID();
            }
            if (removeIdx >= 0) {
                onora::SceneData before = runtime().exportSceneData();
                sc->slots.erase(sc->slots.begin() + removeIdx);
                if (sc->slots.empty()) {
                    world.remove<onora::ScriptComponent>(target);
                }
                pushUndo("Remove Script", std::move(before), runtime().exportSceneData());
            }
        } else {
            ImGui::TextDisabled("No scripts attached");
        }

        if (!playing_) {
            if (onora::editor::fullWidthButton("+ Add Script")) {
                ImGui::OpenPopup("##addScriptPopup");
            }
            if (ImGui::BeginPopup("##addScriptPopup")) {
                const std::vector<std::string> names = onora::ScriptRegistry::global().registeredNames();
                if (names.empty()) {
                    ImGui::TextDisabled("No registered scripts (check game module)");
                }
                for (const std::string& name : names) {
                    if (ImGui::MenuItem(name.c_str())) {
                        onora::SceneData before = runtime().exportSceneData();
                        auto& sc = world.has<onora::ScriptComponent>(target)
                                       ? world.get<onora::ScriptComponent>(target)
                                       : world.emplace<onora::ScriptComponent>(target);
                        sc.slots.push_back(onora::ScriptSlot{.typeName = name, .enabled = true});
                        pushUndo("Add Script", std::move(before), runtime().exportSceneData());
                    }
                }
                ImGui::Separator();
                ImGui::SetNextItemWidth(160.0F);
                ImGui::InputTextWithHint("##customScript", "Custom script name...", customScriptBuf_.data(),
                                         customScriptBuf_.size());
                ImGui::SameLine();
                if (onora::editor::actionButton("Add") && customScriptBuf_[0] != '\0') {
                    onora::SceneData before = runtime().exportSceneData();
                    auto& sc = world.has<onora::ScriptComponent>(target)
                                   ? world.get<onora::ScriptComponent>(target)
                                   : world.emplace<onora::ScriptComponent>(target);
                    sc.slots.push_back(onora::ScriptSlot{.typeName = customScriptBuf_.data(), .enabled = true});
                    customScriptBuf_[0] = '\0';
                    pushUndo("Add Script", std::move(before), runtime().exportSceneData());
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }
    }

    void drawInspectorPanel() {
        if (!ImGui::Begin(kInspectorTitle, &showInspector_, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            return;
        }

        auto& world = runtime().world();
        bool anyEditChanged = false;

        if (!playing_ && !inspectorEditing_ && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
            ImGui::IsAnyItemActive()) {
            inspectorEditing_ = true;
            inspectorBefore_ = runtime().exportSceneData();
            inspectorDirty_ = false;
        }

        if (selectionKind_ == SelectionKind::Entity && world.valid(selectedEntity_) &&
            world.has<onora::TransformComponent>(selectedEntity_)) {
            if (auto* nameComp = world.tryGet<onora::NameComponent>(selectedEntity_)) {
                anyEditChanged |= editStringField("Name", nameComp->name);
            }
            auto& xf = world.get<onora::TransformComponent>(selectedEntity_);
            onora::editor::sectionLabel("TRANSFORM");
            bool xfChanged = false;
            xfChanged |= onora::editor::drawVec3Control("Position", xf.position, 0.0F, 0.05F);
            xfChanged |= onora::editor::drawVec3Control("Rotation", xf.rotationDeg, 0.0F, 0.5F);
            xfChanged |= onora::editor::drawVec3Control("Scale", xf.scale, 1.0F, 0.02F);
            anyEditChanged |= xfChanged;

            onora::editor::sectionLabel("MESH");
            if (auto* mesh = world.tryGet<onora::MeshComponent>(selectedEntity_)) {
                ImGui::TextDisabled("%s", mesh->asset.c_str());
                const bool oldVisible = mesh->visible;
                if (ImGui::Checkbox("Visible", &mesh->visible)) {
                    const bool newVisible = mesh->visible;
                    mesh->visible = oldVisible;
                    onora::SceneData before = runtime().exportSceneData();
                    mesh->visible = newVisible;
                    xfChanged = true;
                    pushUndo("Toggle Visible", std::move(before), runtime().exportSceneData());
                }
                ImGui::SameLine();
                const bool oldCastShadows = mesh->castShadows;
                if (ImGui::Checkbox("Cast Shadows", &mesh->castShadows)) {
                    const bool newCastShadows = mesh->castShadows;
                    mesh->castShadows = oldCastShadows;
                    onora::SceneData before = runtime().exportSceneData();
                    mesh->castShadows = newCastShadows;
                    xfChanged = true;
                    pushUndo("Toggle Cast Shadows", std::move(before), runtime().exportSceneData());
                }
                if (!playing_ && onora::editor::fullWidthButton("Remove Mesh", true)) {
                    onora::SceneData before = runtime().exportSceneData();
                    for (const auto& inst : mesh->instances) {
                        runtime().scene().despawn(inst.handle);
                    }
                    world.remove<onora::MeshComponent>(selectedEntity_);
                    pushUndo("Remove Mesh", std::move(before), runtime().exportSceneData());
                }
                if (isBakeableAsset(mesh->asset)) {
                    if (auto* baked = world.tryGet<onora::BakedMeshComponent>(selectedEntity_)) {
                        onora::editor::sectionLabel("BAKED MESH");
                        ImGui::TextDisabled("%s", baked->asset.c_str());
                        ImGui::Text("%u -> %u triangles", baked->sourceTriangles, baked->bakedTriangles);
                        const bool oldBakedVisible = baked->visible;
                        if (ImGui::Checkbox("Visible##bakedVisible", &baked->visible)) {
                            const bool newBakedVisible = baked->visible;
                            baked->visible = oldBakedVisible;
                            onora::SceneData before = runtime().exportSceneData();
                            baked->visible = newBakedVisible;
                            xfChanged = true;
                            pushUndo("Toggle Baked Mesh Visibility", std::move(before),
                                     runtime().exportSceneData());
                        }
                        if (!playing_ && onora::editor::fullWidthButton("Re-bake Physics Mesh")) {
                            if (!bakeActive_) {
                                startBake(mesh->asset, true, selectedEntity_);
                            }
                        }
                        if (!playing_ && onora::editor::fullWidthButton("Remove Baked Mesh", true)) {
                            onora::SceneData before = runtime().exportSceneData();
                            world.remove<onora::BakedMeshComponent>(selectedEntity_);
                            pushUndo("Remove Baked Mesh", std::move(before), runtime().exportSceneData());
                        }
                    } else if (!playing_) {
                        if (onora::editor::fullWidthButton("Bake Physics Mesh")) {
                            startBake(mesh->asset, true, selectedEntity_);
                        }
                    }
                    if (bakeActive_ && bakeJob_.attachToEntity && bakeJob_.assetPath == mesh->asset) {
                        drawBakeProgress();
                    }
                }
                std::string openMatName;
                drawMaterialShaderPanel(runtime(), selectedEntity_, &openMatName);
                if (!openMatName.empty()) {
                    showMaterialEditor_ = true;
                    materialEditor_.openAsset(runtime(), openMatName);
                }
                onora::editor::sectionLabel("ANIMATION");
                if (auto* anim = world.tryGet<onora::AnimationComponent>(selectedEntity_)) {
                    if (editStringField("Clip", anim->clip)) {
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    const char* modeNames[] = {"Loop", "Once", "PingPong"};
                    int modeIndex = static_cast<int>(anim->mode);
                    if (ImGui::Combo("Mode", &modeIndex, modeNames, 3)) {
                        anim->mode = static_cast<onora::AnimationMode>(modeIndex);
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    if (ImGui::DragFloat("Speed", &anim->speed, 0.05F, -4.0F, 4.0F, "%.2f")) {
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    if (editStringField("Blend Clip", anim->blendClip)) {
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    if (ImGui::DragFloat("Blend Weight", &anim->blendWeight, 0.01F, 0.0F, 1.0F, "%.2f")) {
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    if (ImGui::DragFloat("Root Motion", &anim->rootMotion, 0.01F, 0.0F, 1.0F, "%.2f")) {
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    const char* stateNames[] = {"Playing", "Paused", "Stopped"};
                    int stateIndex = static_cast<int>(anim->state);
                    if (ImGui::Combo("State", &stateIndex, stateNames, 3)) {
                        anim->state = static_cast<onora::AnimationState>(stateIndex);
                        anim->dirty = true;
                        xfChanged = true;
                    }
                    if (!playing_ && onora::editor::fullWidthButton("Remove Animation", true)) {
                        onora::SceneData before = runtime().exportSceneData();
                        world.remove<onora::AnimationComponent>(selectedEntity_);
                        pushUndo("Remove Animation", std::move(before), runtime().exportSceneData());
                    }
                } else if (!playing_ && onora::editor::fullWidthButton("+ Add Animation")) {
                    onora::SceneData before = runtime().exportSceneData();
                    world.emplace<onora::AnimationComponent>(selectedEntity_, onora::AnimationComponent{});
                    world.emplaceOrReplace<onora::DirtyTransformTag>(selectedEntity_);
                    pushUndo("Add Animation", std::move(before), runtime().exportSceneData());
                }
            } else if (!playing_) {
                if (onora::editor::fullWidthButton("+ Add Cube Mesh")) {
                    onora::SceneData before = runtime().exportSceneData();
                    onora::SceneEntity desc;
                    if (const auto* nc = world.tryGet<onora::NameComponent>(selectedEntity_)) {
                        desc.name = nc->name;
                    }
                    desc.asset = "assets/cube.gltf";
                    desc.position = xf.position;
                    desc.rotationDeg = xf.rotationDeg;
                    desc.scale = xf.scale;
                    if (const auto* rb = world.tryGet<onora::RigidBodyComponent>(selectedEntity_)) {
                        desc.motion = rb->motion;
                        desc.mass = rb->mass;
                        desc.restitution = rb->restitution;
                        desc.friction = rb->friction;
                        desc.lockRotationX = rb->lockRotationX;
                        desc.lockRotationY = rb->lockRotationY;
                        desc.lockRotationZ = rb->lockRotationZ;
                    }
                    if (const auto* col = world.tryGet<onora::ColliderComponent>(selectedEntity_)) {
                        desc.colliderShape = col->shape;
                        desc.colliderHalfExtents = col->halfExtents;
                        desc.colliderRadius = col->radius;
                        desc.colliderHalfHeight = col->halfHeight;
                        desc.colliderOffset = col->offset;
                        desc.isTrigger = col->isTrigger;
                    }
                    if (const auto* sc = world.tryGet<onora::ScriptComponent>(selectedEntity_)) {
                        for (const auto& slot : sc->slots) {
                            desc.scripts.push_back(slot.typeName);
                        }
                    }
                    runtime().removeEntity(selectedEntity_);
                    setEntitySelection(runtime().spawnEntity(desc));
                    pushUndo("Add Cube Mesh", std::move(before), runtime().exportSceneData());
                }
            }
            if (xfChanged && world.valid(selectedEntity_)) {
                runtime().syncEntity(selectedEntity_);
            }

            if (world.valid(selectedEntity_)) {
                onora::editor::sectionLabel("PHYSICS");
                static constexpr std::array<const char*, 4> kMotions{"None", "Static", "Dynamic", "Kinematic"};
                auto* rb = world.tryGet<onora::RigidBodyComponent>(selectedEntity_);
                int motionIdx = rb != nullptr ? static_cast<int>(rb->motion) : 0;
                if (ImGui::Combo("Motion", &motionIdx, kMotions.data(), static_cast<int>(kMotions.size()))) {
                    onora::SceneData before = runtime().exportSceneData();
                    const auto nextMotion = static_cast<onora::BodyMotion>(std::clamp(motionIdx, 0, 3));
                    if (nextMotion == onora::BodyMotion::None) {
                        world.remove<onora::RigidBodyComponent>(selectedEntity_);
                        world.remove<onora::ColliderComponent>(selectedEntity_);
                        rb = nullptr;
                    } else {
                        rb = &world.emplaceOrReplace<onora::RigidBodyComponent>(selectedEntity_);
                        rb->motion = nextMotion;
                        if (!world.has<onora::ColliderComponent>(selectedEntity_)) {
                            world.emplace<onora::ColliderComponent>(selectedEntity_);
                        }
                    }
                    pushUndo("Change Body Motion", std::move(before), runtime().exportSceneData());
                }
                if (rb != nullptr && rb->motion != onora::BodyMotion::None) {
                    auto& col = world.has<onora::ColliderComponent>(selectedEntity_)
                                    ? world.get<onora::ColliderComponent>(selectedEntity_)
                                    : world.emplace<onora::ColliderComponent>(selectedEntity_);
                    static constexpr std::array<const char*, 5> kShapes{"Box", "Sphere", "Capsule", "Cylinder", "Mesh"};
                    int shapeIdx = static_cast<int>(col.shape);
                    if (ImGui::Combo("Collider", &shapeIdx, kShapes.data(), static_cast<int>(kShapes.size()))) {
                        onora::SceneData before = runtime().exportSceneData();
                        col.shape = static_cast<onora::ColliderShape>(std::clamp(shapeIdx, 0, 4));
                        pushUndo("Change Collider Shape", std::move(before), runtime().exportSceneData());
                    }
                    if (col.shape == onora::ColliderShape::Box) {
                        anyEditChanged |= onora::editor::drawVec3Control("Half Extents", col.halfExtents, 0.5F, 0.02F);
                    } else if (col.shape == onora::ColliderShape::Sphere) {
                        anyEditChanged |= ImGui::DragFloat("Radius", &col.radius, 0.02F, 0.01F, 100.0F, "%.2f");
                    } else if (col.shape == onora::ColliderShape::Capsule ||
                               col.shape == onora::ColliderShape::Cylinder) {
                        anyEditChanged |= ImGui::DragFloat("Radius", &col.radius, 0.02F, 0.01F, 100.0F, "%.2f");
                        anyEditChanged |=
                            ImGui::DragFloat("Half Height", &col.halfHeight, 0.02F, 0.01F, 100.0F, "%.2f");
                    }
                    if (col.shape != onora::ColliderShape::Mesh) {
                        anyEditChanged |= onora::editor::drawVec3Control("Offset", col.offset, 0.0F, 0.02F);
                    } else {
                        const bool hasBaked = world.has<onora::BakedMeshComponent>(selectedEntity_);
                        ImGui::TextDisabled(hasBaked ? "Baked shape: cache/physics" : "Baked shape: none (full mesh at runtime)");
                        const auto* meshComp = world.tryGet<onora::MeshComponent>(selectedEntity_);
                        if (!playing_ && meshComp != nullptr && isBakeableAsset(meshComp->asset) &&
                            onora::editor::fullWidthButton(hasBaked ? "Re-bake Physics Mesh##physicsBake"
                                                           : "Bake Physics Mesh##physicsBake")) {
                            startBake(meshComp->asset, true, selectedEntity_);
                        }
                    }
                    if (ImGui::Checkbox("Is Trigger", &col.isTrigger)) {
                        col.isTrigger = !col.isTrigger;
                        onora::SceneData before = runtime().exportSceneData();
                        col.isTrigger = !col.isTrigger;
                        pushUndo("Toggle Trigger", std::move(before), runtime().exportSceneData());
                    }
                    if (rb->motion == onora::BodyMotion::Dynamic) {
                        anyEditChanged |= ImGui::DragFloat("Mass", &rb->mass, 0.1F, 0.01F, 1000.0F, "%.2f");
                        ImGui::TextUnformatted("Lock Rotation");
                        ImGui::SameLine();
                        if (ImGui::Checkbox("X##lockX", &rb->lockRotationX)) {
                            rb->lockRotationX = !rb->lockRotationX;
                            onora::SceneData beforeLock = runtime().exportSceneData();
                            rb->lockRotationX = !rb->lockRotationX;
                            pushUndo("Toggle Lock X", std::move(beforeLock), runtime().exportSceneData());
                        }
                        ImGui::SameLine();
                        if (ImGui::Checkbox("Y##lockY", &rb->lockRotationY)) {
                            rb->lockRotationY = !rb->lockRotationY;
                            onora::SceneData beforeLock = runtime().exportSceneData();
                            rb->lockRotationY = !rb->lockRotationY;
                            pushUndo("Toggle Lock Y", std::move(beforeLock), runtime().exportSceneData());
                        }
                        ImGui::SameLine();
                        if (ImGui::Checkbox("Z##lockZ", &rb->lockRotationZ)) {
                            rb->lockRotationZ = !rb->lockRotationZ;
                            onora::SceneData beforeLock = runtime().exportSceneData();
                            rb->lockRotationZ = !rb->lockRotationZ;
                            pushUndo("Toggle Lock Z", std::move(beforeLock), runtime().exportSceneData());
                        }
                    }
                    anyEditChanged |= ImGui::SliderFloat("Restitution", &rb->restitution, 0.0F, 1.0F, "%.2f");
                    anyEditChanged |= ImGui::SliderFloat("Friction", &rb->friction, 0.0F, 2.0F, "%.2f");
                }

                if (auto* fv = world.tryGet<onora::FogVolumeComponent>(selectedEntity_)) {
                    onora::editor::sectionLabel("FOG VOLUME");
                    bool changed = false;
                    int shapeIdx = static_cast<int>(fv->shape);
                    const char* shapes[] = {"Box", "Sphere", "Cylinder"};
                    if (ImGui::Combo("Shape", &shapeIdx, shapes, 3)) {
                        fv->shape = static_cast<onora::FogVolumeShape>(shapeIdx);
                        changed = true;
                    }
                    changed |= ImGui::ColorEdit3("Fog Color", &fv->color.x);
                    changed |= ImGui::DragFloat("Density", &fv->density, 0.005F, 0.0F, 5.0F, "%.4f");
                    changed |= ImGui::ColorEdit3("Emission", &fv->emission.x);
                    changed |= ImGui::SliderFloat("Anisotropy", &fv->anisotropy, -0.95F, 0.95F, "%.2f");
                    changed |= ImGui::SliderFloat("Edge Falloff", &fv->edgeFalloff, 0.01F, 1.0F, "%.2f");
                    changed |= ImGui::SliderFloat("Blend", &fv->blend, 0.0F, 1.0F, "%.2f");
                    changed |= ImGui::Checkbox("Additive", &fv->additive);
                    changed |= ImGui::Checkbox("Height Falloff", &fv->useHeightFalloff);
                    if (fv->useHeightFalloff) {
                        changed |= ImGui::DragFloat("Base Height", &fv->baseHeight, 0.05F, -100.0F, 100.0F, "%.2f");
                        changed |= ImGui::DragFloat("Falloff Rate", &fv->heightFalloff, 0.05F, 0.0F, 10.0F, "%.2f");
                    }
                    changed |= ImGui::Checkbox("Animated Noise", &fv->useNoise);
                    if (fv->useNoise) {
                        changed |= ImGui::SliderFloat("Noise Strength", &fv->noiseStrength, 0.0F, 1.0F, "%.2f");
                        changed |= ImGui::DragFloat("Noise Scale", &fv->noiseScale, 0.05F, 0.05F, 20.0F, "%.2f");
                        changed |= onora::editor::drawVec3Control("Noise Speed", fv->noiseSpeed, 0.0F, 0.02F);
                    }
                    anyEditChanged |= changed;
                    if (changed) {
                        runtime().syncFogVolume(selectedEntity_);
                    }
                }

                drawScriptInspectorSection(world, selectedEntity_);
            }
        } else if (selectionKind_ == SelectionKind::Light && world.valid(selectedEntity_) &&
                   world.has<onora::PointLightComponent>(selectedEntity_)) {
            if (auto* nameComp = world.tryGet<onora::NameComponent>(selectedEntity_)) {
                anyEditChanged |= editStringField("Name", nameComp->name);
            }
            auto& xf = world.get<onora::TransformComponent>(selectedEntity_);
            auto& light = world.get<onora::PointLightComponent>(selectedEntity_);
            onora::editor::sectionLabel("LIGHT");
            bool changed = false;
            changed |= onora::editor::drawVec3Control("Position", xf.position, 0.0F, 0.05F);
            changed |= ImGui::ColorEdit3("Color", &light.color.x);
            changed |= ImGui::DragFloat("Intensity", &light.intensity, 0.2F, 0.0F, 500.0F, "%.1f");
            changed |= ImGui::DragFloat("Radius", &light.radius, 0.1F, 0.1F, 100.0F, "%.1f");
            anyEditChanged |= changed;
            if (changed) {
                runtime().syncLight(selectedEntity_);
            }
        } else if (selectionKind_ == SelectionKind::Camera) {
            ImGui::Text("%s  Main Camera", onora::editor::icons::kCamera);
            onora::Entity camEnt = onora::Entity::null();
            world.each<onora::CameraComponent>([&](const onora::Entity e, const onora::CameraComponent& cc) {
                if (camEnt.isNull() && cc.active) {
                    camEnt = e;
                }
            });
            if (!camEnt.isNull()) {
                auto& camXf = world.get<onora::TransformComponent>(camEnt);
                auto& camComp = world.get<onora::CameraComponent>(camEnt);
                onora::editor::sectionLabel("GAME SPAWN CAMERA");
                anyEditChanged |= onora::editor::drawVec3Control("Position", camXf.position, 0.0F, 0.05F);
                anyEditChanged |= onora::editor::drawVec3Control("Rotation", camXf.rotationDeg, 0.0F, 0.5F);
                anyEditChanged |= ImGui::SliderFloat("FOV", &camComp.fovDeg, 25.0F, 110.0F, "%.1f deg");
                if (!playing_ && onora::editor::fullWidthButton("Match Preview")) {
                    const onora::SceneData before = runtime().exportSceneData();
                    const auto pose = runtime().view().camera().pose();
                    camXf.position = pose.position;
                    camXf.rotationDeg = {glm::degrees(pose.pitch), glm::degrees(pose.yaw), 0.0F};
                    camComp.fovDeg = glm::degrees(runtime().view().camera().fovY);
                    pushUndo("Match Game Camera", before, runtime().exportSceneData());
                }
                if (!playing_ && onora::editor::fullWidthButton("Snap Preview")) {
                    runtime().view().camera().setPose({
                        .position = camXf.position,
                        .yaw = glm::radians(camXf.rotationDeg.y),
                        .pitch = glm::radians(camXf.rotationDeg.x),
                    });
                    runtime().view().camera().fovY = glm::radians(camComp.fovDeg);
                }
                drawScriptInspectorSection(world, camEnt);
            }
        } else {
            anyEditChanged |= editStringField("Scene", runtime().sceneName());
            if (!runtime().gameModulePath().empty()) {
                ImGui::TextDisabled("Module: %s", runtime().gameModulePath().c_str());
            }
            onora::editor::sectionLabel("ATMOSPHERE");
            auto& env = runtime().environment();
            bool sunChanged = false;
            sunChanged |= ImGui::SliderFloat("Elevation", &env.sunElevationDeg, -5.0F, 89.0F, "%.1f deg");
            sunChanged |= ImGui::SliderFloat("Azimuth", &env.sunAzimuthDeg, -180.0F, 180.0F, "%.1f deg");
            sunChanged |= ImGui::SliderFloat("Ambient", &env.ambient, 0.0F, 4.0F, "%.2f");
            sunChanged |= ImGui::SliderFloat("Exposure EV", &env.exposureEv, -4.0F, 4.0F, "%+.2f EV");
            anyEditChanged |= sunChanged;
            if (sunChanged) {
                runtime().syncEnvironment();
            }
            drawPostProcessPanel(runtime());
        }

        if (inspectorEditing_) {
            if (anyEditChanged) {
                inspectorDirty_ = true;
            }
            if (!ImGui::IsAnyItemActive()) {
                inspectorEditing_ = false;
                if (inspectorDirty_) {
                    pushUndo("Inspector Edit", std::move(inspectorBefore_), runtime().exportSceneData());
                }
            }
        }

        onora::editor::sectionLabel("RENDERER");
        static constexpr std::array<const char*, 7> kDebugViews{
            "Lit (Final)", "Albedo", "Normals", "Roughness / Metal", "Depth", "VisBuffer", "HiZ Mip",
        };
        int dv = static_cast<int>(runtime().view().debugView().view);
        if (ImGui::Combo("Debug View", &dv, kDebugViews.data(), static_cast<int>(kDebugViews.size()))) {
            runtime().settings().debugView = dv;
            runtime().view().debugView().view = static_cast<uint32_t>(std::max(dv, 0));
        }
        if (ImGui::SliderFloat("Bloom", &runtime().environment().bloomStrength, 0.0F, 1.0F, "%.2f")) {
            runtime().syncEnvironment();
        }
        ImGui::End();
    }

    static auto isBakeableAsset(const std::string& path) -> bool {
        std::string ext = std::filesystem::path{path}.extension().string();
        for (char& ch : ext) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return ext == ".gltf" || ext == ".glb" || ext == ".fbx";
    }

    void startBake(const std::string& assetPath, const bool attachToEntity, const onora::Entity target) {
        if (bakeActive_ || playing_) {
            return;
        }
        bakeJob_.assetPath = assetPath;
        bakeJob_.attachToEntity = attachToEntity;
        bakeJob_.targetName.clear();
        bakeJob_.targetAsset.clear();
        bakeJob_.error.clear();
        bakeJob_.result = onora::PhysicsBakeStats{};
        if (attachToEntity) {
            auto& world = runtime().world();
            if (const auto* nc = world.tryGet<onora::NameComponent>(target)) {
                bakeJob_.targetName = nc->name;
            }
            if (const auto* mc = world.tryGet<onora::MeshComponent>(target)) {
                bakeJob_.targetAsset = mc->asset;
            }
        }
        {
            const std::scoped_lock lock(bakeJob_.stageMutex);
            bakeJob_.stage = "Starting";
        }
        bakeJob_.progress.store(0.0F);
        bakeJob_.finished.store(false);
        bakeError_.clear();
        bakeActive_ = true;
        bakeJob_.thread = std::thread([this, assetPath] {
            onora::PhysicsBakeOptions opts;
            opts.progress = [this](const float fraction, const std::string_view stage) {
                bakeJob_.progress.store(fraction);
                const std::scoped_lock lock(bakeJob_.stageMutex);
                bakeJob_.stage = std::string{stage};
            };
            const auto stats = onora::bakePhysicsShape(assetPath, opts);
            if (!stats) {
                bakeJob_.error = stats.error();
            } else {
                bakeJob_.result = *stats;
            }
            bakeJob_.finished.store(true);
        });
    }

    void pollBakeJob() {
        if (!bakeActive_ || !bakeJob_.finished.load()) {
            return;
        }
        if (bakeJob_.thread.joinable()) {
            bakeJob_.thread.join();
        }
        bakeActive_ = false;
        if (!bakeJob_.error.empty()) {
            bakeError_ = bakeJob_.error;
            std::println(stderr, "onora_editor: physics bake failed for '{}': {}", bakeJob_.assetPath, bakeError_);
            return;
        }
        refreshAssetsList();
        if (bakeJob_.attachToEntity) {
            attachBakedMesh(bakeJob_.result);
        }
    }

    void attachBakedMesh(const onora::PhysicsBakeStats& stats) {
        onora::SceneData before = runtime().exportSceneData();
        onora::SceneData data = runtime().exportSceneData();
        bool found = false;
        for (onora::SceneEntity& ent : data.entities) {
            if (ent.name == bakeJob_.targetName && ent.asset == bakeJob_.targetAsset) {
                ent.hasBakedMesh = true;
                ent.bakedAsset = stats.previewPath.string();
                ent.bakedVisible = true;
                ent.bakedSourceTriangles = stats.sourceTriangles;
                ent.bakedTriangles = stats.bakedTriangles;
                found = true;
                break;
            }
        }
        if (!found) {
            return;
        }
        runtime().restoreSceneData(data);
        auto& world = runtime().world();
        if (const auto* xfPool = world.tryPool<onora::TransformComponent>()) {
            for (const onora::Entity candidate : xfPool->entities()) {
                const auto* nc = world.tryGet<onora::NameComponent>(candidate);
                const auto* mc = world.tryGet<onora::MeshComponent>(candidate);
                if (nc != nullptr && mc != nullptr && nc->name == bakeJob_.targetName &&
                    mc->asset == bakeJob_.targetAsset) {
                    setEntitySelection(candidate);
                    break;
                }
            }
        }
        pushUndo("Bake Physics Mesh", std::move(before), runtime().exportSceneData());
    }

    void drawBakeProgress() {
        std::string stage;
        {
            const std::scoped_lock lock(bakeJob_.stageMutex);
            stage = bakeJob_.stage;
        }
        const float fraction = bakeJob_.progress.load();
        const std::string overlay =
            std::format("Baking {} - {} ({:.0f}%)", bakeJob_.assetPath, stage, fraction * 100.0F);
        ImGui::ProgressBar(fraction, ImVec2{-1.0F, 0.0F}, overlay.c_str());
    }

    void assignMaterialAssetToEntity(const onora::Entity entity, const std::string_view assetName) {
        if (assetName.empty()) {
            return;
        }
        const auto* nameComp = runtime().world().tryGet<onora::NameComponent>(entity);
        if (nameComp == nullptr) {
            return;
        }
        const std::string entityName = nameComp->name;
        onora::SceneData before = runtime().exportSceneData();
        onora::SceneShaders& config = runtime().shaderConfig();
        bool updated = false;
        for (onora::SceneShaderBinding& binding : config.bindings) {
            if (bindingAppliesTo(binding, entityName)) {
                binding.materialAsset = std::string(assetName);
                binding.shader.clear();
                binding.params.clear();
                binding.textures.clear();
                binding.features.clear();
                updated = true;
                break;
            }
        }
        if (!updated) {
            onora::SceneShaderBinding binding;
            binding.materialAsset = std::string(assetName);
            binding.entities.push_back(entityName);
            config.bindings.push_back(std::move(binding));
        }
        runtime().reloadShaders();
        pushUndo("Assign Material", std::move(before), runtime().exportSceneData());
    }

    void drawAssetsPanel() {
        if (!ImGui::Begin(kAssetsTitle, &showAssets_, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            return;
        }
        if (onora::editor::actionButton("\uf021  Refresh")) {
            refreshAssetsList();
            showToast("Assets refreshed");
        }
        ImGui::SameLine();
        const char* filters[] = {"All", "Scenes", "Meshes", "Materials", "Textures", "Prefabs", "Library"};
        for (int i = 0; i < 7; ++i) {
            const bool active = assetFilter_ == i;
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.26F, 0.42F, 0.68F, 1.0F});
            }
            if (onora::editor::actionButton(filters[i])) {
                assetFilter_ = i;
            }
            if (active) {
                ImGui::PopStyleColor();
            }
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(220.0F);
        ImGui::InputTextWithHint("##assetSearch", "Filter (name, type:, tag:, collection:)", assetSearch_,
                                 sizeof(assetSearch_));
        if (daemonClient_.queueStatus().connected) {
            ImGui::SameLine();
            if (onora::editor::actionButton("Bake Thumbs")) {
                if (daemonClient_.triggerBakeThumbs(false)) {
                    showToast("Queued thumbnail bake");
                }
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("Cook")) {
                if (daemonClient_.triggerCook()) {
                    showToast("Queued cook job");
                }
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("Library Paths")) {
                libraryRoots_.clear();
                libraryConfiguredRoots_.clear();
                daemonClient_.fetchLibraryRoots(libraryRoots_, libraryConfiguredRoots_);
                libraryRootDraft_[0] = '\0';
                openLibraryRootsModal_ = true;
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Drag MAT/MI to Viewport | Drag TEX to Material Editor");
        size_t errorCount = 0;
        for (const auto& entry : assetEntries_) {
            if (entry.status == "error") {
                ++errorCount;
            }
        }
        const auto& qs = daemonClient_.queueStatus();
        if (qs.connected) {
            ImGui::TextDisabled("Daemon: online | queue=%zu | active=%s | done=%llu | errors=%zu", qs.depth,
                                qs.activeJob.empty() ? "idle" : qs.activeJob.c_str(),
                                static_cast<unsigned long long>(qs.completed), errorCount);
        } else {
            ImGui::TextDisabled("Daemon: offline (filesystem fallback) | errors=%zu", errorCount);
        }
        if (bakeActive_) {
            ImGui::Separator();
            drawBakeProgress();
        } else if (!bakeError_.empty()) {
            ImGui::TextColored(ImVec4{0.95F, 0.40F, 0.35F, 1.0F}, "Bake failed: %s", bakeError_.c_str());
        }
        ImGui::Separator();

        if (ImGui::BeginTable("##assetsSplit", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Collections", ImGuiTableColumnFlags_WidthFixed, 136.0F);
            ImGui::TableSetupColumn("Items", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            std::map<std::string, size_t> collectionCounts;
            for (const auto& entry : assetEntries_) {
                if (!entry.collection.empty()) {
                    ++collectionCounts[entry.collection];
                }
            }
            if (ImGui::Selectable("All Collections", selectedCollection_.empty())) {
                selectedCollection_.clear();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(%zu)", assetEntries_.size());
            for (const auto& [col, count] : collectionCounts) {
                const bool sel = selectedCollection_ == col;
                if (ImGui::Selectable(col.c_str(), sel)) {
                    selectedCollection_ = col;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(%zu)", count);
            }
            ImGui::TableSetColumnIndex(1);

        const float cellSize = 112.0F;
        const float panelW = ImGui::GetContentRegionAvail().x;
        const int cols = std::max(static_cast<int>(panelW / cellSize), 1);

        if (ImGui::BeginTable("##assetsGrid", cols)) {
            for (const auto& entry : assetEntries_) {
                if (!selectedCollection_.empty() && entry.collection != selectedCollection_) {
                    continue;
                }
                if (assetFilter_ == 1 && entry.kind != AssetKind::Scene) {
                    continue;
                }
                if (assetFilter_ == 2 && entry.kind != AssetKind::Mesh) {
                    continue;
                }
                if (assetFilter_ == 3 && entry.kind != AssetKind::Material &&
                    entry.kind != AssetKind::MaterialInstance) {
                    continue;
                }
                if (assetFilter_ == 4 && entry.kind != AssetKind::Texture) {
                    continue;
                }
                if (assetFilter_ == 5 && entry.kind != AssetKind::Prefab) {
                    continue;
                }
                if (assetFilter_ == 6 && !entry.isLibrary) {
                    continue;
                }
                if (!matchesAssetSearch(entry, assetSearch_)) {
                    continue;
                }
                ImGui::TableNextColumn();
                ImGui::PushID(entry.path.c_str());
                const bool isMat = entry.kind == AssetKind::Material || entry.kind == AssetKind::MaterialInstance;
                const bool isTex = entry.kind == AssetKind::Texture;
                const bool isPrefab = entry.kind == AssetKind::Prefab;
                const char* label = entry.isLibrary
                                        ? "LIB"
                                        : (entry.kind == AssetKind::Scene
                                               ? onora::editor::icons::kLayers
                                               : (isPrefab
                                                      ? "PFB"
                                                      : (entry.kind == AssetKind::Material
                                                             ? "MAT"
                                                             : (entry.kind == AssetKind::MaterialInstance
                                                                    ? "MI"
                                                                    : (isTex ? "TEX" : onora::editor::icons::kCube)))));
                const ImTextureID thumbId = ensureAssetThumb(entry.thumbnailPath);
                bool pushedColor = false;
                if (thumbId != 0) {
                    ImGui::ImageButton("##thumb", thumbId, ImVec2{72.0F, 48.0F});
                } else {
                    if (entry.isLibrary) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.20F, 0.24F, 0.30F, 1.0F});
                        pushedColor = true;
                    } else if (entry.kind == AssetKind::Material) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.18F, 0.40F, 0.28F, 1.0F});
                        pushedColor = true;
                    } else if (entry.kind == AssetKind::MaterialInstance) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.20F, 0.34F, 0.54F, 1.0F});
                        pushedColor = true;
                    } else if (isTex) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.46F, 0.28F, 0.18F, 1.0F});
                        pushedColor = true;
                    } else if (isPrefab) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.42F, 0.24F, 0.48F, 1.0F});
                        pushedColor = true;
                    }
                    ImGui::Button(label, ImVec2{72.0F, 48.0F});
                }
                if (pushedColor) {
                    ImGui::PopStyleColor();
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted(entry.path.c_str());
                    if (entry.isLibrary) {
                        ImGui::TextDisabled("Library asset - double-click to import into the project");
                        if (!entry.metadata.empty()) {
                            ImGui::TextDisabled("Info: %s", entry.metadata.c_str());
                        }
                        if (entry.sizeBytes > 0) {
                            ImGui::TextDisabled("Size: %.1f KB", static_cast<double>(entry.sizeBytes) / 1024.0);
                        }
                        if (!entry.collection.empty()) {
                            ImGui::TextDisabled("Library: %s", entry.collection.c_str());
                        }
                    } else if (entry.hasMeta) {
                        ImGui::TextDisabled("GUID: %s", entry.guid.c_str());
                        if (!entry.status.empty()) {
                            ImGui::TextDisabled("Status: %s", entry.status.c_str());
                        }
                        if (!entry.collection.empty()) {
                            ImGui::TextDisabled("Collection: %s", entry.collection.c_str());
                        }
                        if (!entry.tags.empty()) {
                            ImGui::TextDisabled("Tags: %s", entry.tags.c_str());
                        }
                        if (entry.dependencyCount > 0) {
                            ImGui::TextDisabled("Deps: %zu", entry.dependencyCount);
                        }
                        if (entry.usedByCount > 0) {
                            ImGui::TextDisabled("Used by (%zu): %s", entry.usedByCount, entry.usedBySummary.c_str());
                        }
                        if (!entry.thumbnailPath.empty()) {
                            ImGui::TextDisabled("Thumb: %s", entry.thumbnailPath.c_str());
                        }
                        if (!entry.diagnosticsSummary.empty()) {
                            ImGui::TextColored(ImColor(onora::editor::palette::kStopRed).Value, "%s",
                                               entry.diagnosticsSummary.c_str());
                        }
                    } else {
                        ImGui::TextDisabled("No .meta sidecar (run 'onora assets scan')");
                    }
                    ImGui::EndTooltip();
                }
                if (isMat && !entry.isLibrary) {
                    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                        ImGui::SetDragDropPayload("ONORA_MATERIAL_ASSET", entry.assetName.c_str(),
                                                  entry.assetName.size() + 1);
                        ImGui::Text("%s %s", label, entry.assetName.c_str());
                        ImGui::EndDragDropSource();
                    }
                } else if (isTex && !entry.isLibrary) {
                    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                        ImGui::SetDragDropPayload("ONORA_TEXTURE_ASSET", entry.path.c_str(),
                                                  entry.path.size() + 1);
                        ImGui::Text("TEX %s", entry.name.c_str());
                        ImGui::EndDragDropSource();
                    }
                }
                if (!playing_ && !isTex && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    if (entry.isLibrary) {
                        const std::string stem = std::filesystem::path{entry.name}.stem().string();
                        std::snprintf(libraryImportPath_.data(), libraryImportPath_.size(), "%s", entry.path.c_str());
                        std::snprintf(libraryImportName_.data(), libraryImportName_.size(), "%s", stem.c_str());
                        libraryImportCollection_[0] = '\0';
                        libraryImportTags_[0] = '\0';
                        openLibraryImportModal_ = true;
                    } else if (entry.kind == AssetKind::Scene) {
                        if (runtime().loadScene(entry.path)) {
                            setEntitySelection(onora::Entity::null());
                            clearHistory();
                            showToast("Loaded scene " + entry.name);
                        }
                    } else if (isMat) {
                        showMaterialEditor_ = true;
                        materialEditor_.openAsset(runtime(), entry.assetName);
                    } else if (isPrefab) {
                        spawnPrefabFromFile(entry.path);
                    } else {
                        onora::SceneEntity ent;
                        ent.name = std::filesystem::path(entry.name).stem().string();
                        ent.asset = entry.path;
                        ent.position = spawnPosInFront();
                        ent.motion = onora::BodyMotion::Static;
                        spawnPresetEntity("Spawn Asset", std::move(ent));
                        showToast("Spawned " + entry.name);
                    }
                }
                if (!playing_ && ImGui::BeginPopupContextItem("##assetCtx")) {
                    if (entry.isLibrary) {
                        if (ImGui::MenuItem("Import into Project...")) {
                            const std::string stem = std::filesystem::path{entry.name}.stem().string();
                            std::snprintf(libraryImportPath_.data(), libraryImportPath_.size(), "%s", entry.path.c_str());
                            std::snprintf(libraryImportName_.data(), libraryImportName_.size(), "%s", stem.c_str());
                            libraryImportCollection_[0] = '\0';
                            libraryImportTags_[0] = '\0';
                            openLibraryImportModal_ = true;
                        }
                        if (ImGui::MenuItem("Copy Path")) {
                            ImGui::SetClipboardText(entry.path.c_str());
                            showToast("Copied path");
                        }
                        ImGui::EndPopup();
                        ImGui::PopID();
                        continue;
                    }
                    if (isMat) {
                        if (ImGui::MenuItem("Open in Material Editor")) {
                            showMaterialEditor_ = true;
                            materialEditor_.openAsset(runtime(), entry.assetName);
                        }
                        if (entry.kind == AssetKind::Material && ImGui::MenuItem("Create Material Instance")) {
                            const std::string instName = uniqueAssetName(runtime(), entry.assetName + "_inst");
                            if (runtime().createMaterialInstance(entry.assetName, instName)) {
                                refreshAssetsList();
                                showMaterialEditor_ = true;
                                materialEditor_.openAsset(runtime(), instName);
                            }
                        }
                        if (selectionKind_ == SelectionKind::Entity && !selectedEntity_.isNull() &&
                            ImGui::MenuItem("Apply to Selected Entity")) {
                            assignMaterialAssetToEntity(selectedEntity_, entry.assetName);
                        }
                    } else if (entry.kind != AssetKind::Scene && !isTex) {
                        if (ImGui::MenuItem("Spawn in Scene")) {
                            onora::SceneEntity ent;
                            ent.name = std::filesystem::path(entry.name).stem().string();
                            ent.asset = entry.path;
                            ent.position = spawnPosInFront();
                            ent.motion = onora::BodyMotion::Static;
                            spawnPresetEntity("Spawn Asset", std::move(ent));
                        }
                        if (ImGui::MenuItem("Open Raw Asset")) {
                            if (runtime().loadScene(entry.path)) {
                                setEntitySelection(onora::Entity::null());
                                clearHistory();
                            }
                        }
                        if (isBakeableAsset(entry.path) &&
                            ImGui::MenuItem("Bake Physics Mesh", nullptr, false, !bakeActive_)) {
                            startBake(entry.path, false, onora::Entity::null());
                        }
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Copy Path")) {
                        ImGui::SetClipboardText(entry.path.c_str());
                        showToast("Copied path");
                    }
                    if (entry.hasMeta && ImGui::MenuItem("Copy GUID")) {
                        ImGui::SetClipboardText(entry.guid.c_str());
                        showToast("Copied GUID");
                    }
                    if (entry.hasMeta && daemonClient_.queueStatus().connected && ImGui::MenuItem("Cook This Asset")) {
                        if (daemonClient_.triggerCookAsset(entry.path)) {
                            showToast("Queued cook for " + entry.name);
                        }
                    }
                    if (daemonClient_.queueStatus().connected && ImGui::MenuItem("Move / Rename...")) {
                        moveAssetSrc_ = entry.path;
                        std::snprintf(moveAssetDst_.data(), moveAssetDst_.size(), "%s", entry.path.c_str());
                        openMoveAssetModal_ = true;
                    }
                    if (entry.hasMeta && daemonClient_.queueStatus().connected && ImGui::BeginMenu("Sort into...")) {
                        const char* presets[] = {"meshes", "textures", "materials", "prefabs", "concrete", "props"};
                        for (const char* col : presets) {
                            if (ImGui::MenuItem(col, nullptr, entry.collection == col)) {
                                if (daemonClient_.sortAsset(entry.guid, col)) {
                                    refreshAssetsList();
                                    showToast(std::string{"Sorted into "} + col);
                                }
                            }
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::EndPopup();
                }
                const bool isErr = entry.status == "error";
                const bool isWarn = entry.status == "warning";
                const ImVec4 dotColor = isErr
                                            ? ImColor(onora::editor::palette::kStopRed).Value
                                            : (isWarn ? ImColor(onora::editor::palette::kWarnAmber).Value
                                                      : (entry.hasMeta ? ImColor(onora::editor::palette::kPlayGreen).Value
                                                                       : ImColor(onora::editor::palette::kTextMuted).Value));
                const char* badge = isErr ? "[E]" : (isWarn ? "[W]" : (entry.hasMeta ? "[OK]" : "[ ]"));
                ImGui::TextColored(dotColor, "%s", badge);
                ImGui::SameLine();
                ImGui::TextWrapped("%s", isMat ? entry.assetName.c_str() : entry.name.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
            ImGui::EndTable();
        }
        if (openMoveAssetModal_) {
            ImGui::OpenPopup("Move / Rename Asset");
            openMoveAssetModal_ = false;
        }
        if (ImGui::BeginPopupModal("Move / Rename Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextDisabled("From: %s", moveAssetSrc_.c_str());
            ImGui::SetNextItemWidth(380.0F);
            ImGui::InputText("To", moveAssetDst_.data(), moveAssetDst_.size());
            if (onora::editor::actionButton("Move", 100.0F)) {
                const std::string dst{moveAssetDst_.data()};
                if (!dst.empty() && dst != moveAssetSrc_) {
                    if (daemonClient_.moveAsset(moveAssetSrc_, dst)) {
                        refreshAssetsList();
                        showToast("Moved to " + dst);
                    } else {
                        showToast("Move failed");
                    }
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("Cancel", 100.0F)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (openLibraryRootsModal_) {
            ImGui::OpenPopup("Library Folders");
            openLibraryRootsModal_ = false;
        }
        if (ImGui::BeginPopupModal("Library Folders", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextDisabled("Library roots:");
            for (const std::string& root : libraryRoots_) {
                const bool configured = std::find(libraryConfiguredRoots_.begin(), libraryConfiguredRoots_.end(), root) !=
                                        libraryConfiguredRoots_.end();
                ImGui::PushID(root.c_str());
                ImGui::TextUnformatted(root.c_str());
                if (configured) {
                    ImGui::SameLine();
                    if (onora::editor::actionButton("Remove", 72.0F)) {
                        if (daemonClient_.removeLibraryRoot(root)) {
                            libraryRoots_.clear();
                            libraryConfiguredRoots_.clear();
                            daemonClient_.fetchLibraryRoots(libraryRoots_, libraryConfiguredRoots_);
                            refreshAssetsList();
                            showToast("Removed library folder");
                        }
                    }
                }
                ImGui::PopID();
            }
            ImGui::Separator();
            ImGui::SetNextItemWidth(380.0F);
            ImGui::InputTextWithHint("Folder", "Path to asset folder", libraryRootDraft_.data(),
                                     libraryRootDraft_.size());
            if (onora::editor::actionButton("Add Folder", 104.0F)) {
                const std::string path{libraryRootDraft_.data()};
                if (!path.empty() && daemonClient_.addLibraryRoot(path)) {
                    libraryRootDraft_[0] = '\0';
                    libraryRoots_.clear();
                    libraryConfiguredRoots_.clear();
                    daemonClient_.fetchLibraryRoots(libraryRoots_, libraryConfiguredRoots_);
                    refreshAssetsList();
                    showToast("Added library folder");
                } else {
                    showToast("Failed to add library folder");
                }
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("Close", 80.0F)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (openLibraryImportModal_) {
            ImGui::OpenPopup("Import Library Asset");
            openLibraryImportModal_ = false;
        }
        if (ImGui::BeginPopupModal("Import Library Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextDisabled("Source: %s", libraryImportPath_.data());
            ImGui::SetNextItemWidth(380.0F);
            ImGui::InputText("Name", libraryImportName_.data(), libraryImportName_.size());
            ImGui::SetNextItemWidth(380.0F);
            ImGui::InputTextWithHint("Collection", "meshes, props, characters...", libraryImportCollection_.data(),
                                     libraryImportCollection_.size());
            ImGui::SetNextItemWidth(380.0F);
            ImGui::InputTextWithHint("Tags", "prop, wooden, crate (comma separated)", libraryImportTags_.data(),
                                     libraryImportTags_.size());
            if (onora::editor::actionButton("Import", 100.0F)) {
                if (daemonClient_.importLibraryAsset(libraryImportPath_.data(), libraryImportCollection_.data(),
                                                     libraryImportTags_.data())) {
                    refreshAssetsList();
                    showToast("Imported library asset");
                    ImGui::CloseCurrentPopup();
                } else {
                    showToast("Library import failed");
                }
            }
            ImGui::SameLine();
            if (onora::editor::actionButton("Cancel", 100.0F)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::End();
    }

    auto ensureAssetThumb(const std::string& path) -> ImTextureID {
        if (path.empty()) {
            return 0;
        }
        auto it = assetThumbs_.find(path);
        if (it != assetThumbs_.end()) {
            return static_cast<ImTextureID>(it->second.descriptor);
        }
        AssetThumbTex tex{};
        tex.attempted = true;
        std::string fullPath = path;
        if (!std::filesystem::exists(fullPath)) {
            const char* proj = std::getenv("ONORA_PROJECT");
            if (proj != nullptr && proj[0] != '\0') {
                fullPath = (std::filesystem::path{proj} / path).string();
            }
        }
        int w = 0;
        int h = 0;
        int comp = 0;
        unsigned char* pixels = stbi_load(fullPath.c_str(), &w, &h, &comp, 4);
        if (pixels != nullptr && w > 0 && h > 0) {
            const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4U;
            tex.image = blutmond::createImage(
                runtime().context(),
                blutmond::ImageDesc{
                    .format = gfx::Format::R8G8B8A8Unorm,
                    .extent = {.width = static_cast<uint32_t>(w), .height = static_cast<uint32_t>(h), .depth = 1},
                    .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst,
                });
            runtime().upload().uploadImage2D(tex.image, std::as_bytes(std::span<const uint8_t>{pixels, bytes}));
            runtime().upload().flush();
            stbi_image_free(pixels);
#ifdef BLUTMOND_BACKEND_VULKAN
            tex.descriptor = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(ImGui_ImplVulkan_AddTexture(
                gfx::backend::vulkan::vkImageView(tex.image.view),
                gfx::backend::vulkan::toVkImageState(gfx::ImageState::ShaderReadOnly))));
#endif
        } else if (pixels != nullptr) {
            stbi_image_free(pixels);
        }
        const ImTextureID out = static_cast<ImTextureID>(tex.descriptor);
        assetThumbs_.emplace(path, std::move(tex));
        return out;
    }

    void drawProfilerPanel() {
        if (!ImGui::Begin(kProfilerTitle, &showProfiler_, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            return;
        }
        const float ms = smoothedFrameMs();
        const auto counts = runtime().scene().counts();
        if (onora::editor::monoFont() != nullptr) {
            ImGui::PushFont(onora::editor::monoFont());
        }
        ImGui::Text("%s  %.2f ms | %.1f fps | %ux%u | %u ent | %llu tris", onora::editor::icons::kGpu,
                    static_cast<double>(ms), static_cast<double>(ms > 0.0F ? 1000.0F / ms : 0.0F), panelExtent().width,
                    panelExtent().height, counts.entities, static_cast<unsigned long long>(counts.triangles));
        if (onora::editor::monoFont() != nullptr) {
            ImGui::PopFont();
        }
        ImGui::PlotLines("##frametimes", frameHistory_.data(), static_cast<int>(frameHistory_.size()),
                         static_cast<int>(frameHistoryIndex_), nullptr, 0.0F, 33.3F, ImVec2{-1.0F, 64.0F});
        ImGui::End();
    }

    void refreshAssetsList() {
        assetEntries_.clear();
        std::vector<onora::editor::RegistryAsset> regAssets;
        if (daemonClient_.fetchAssets(regAssets)) {
            for (const auto& r : regAssets) {
                const std::filesystem::path p{r.path};
                const std::string fname = p.filename().string();
                AssetKind kind = AssetKind::Mesh;
                std::string assetName;
                if (r.assetType == "scene") {
                    kind = AssetKind::Scene;
                } else if (r.assetType == "material_instance" || fname.ends_with(".material_instance.json")) {
                    kind = AssetKind::MaterialInstance;
                    assetName = fname.ends_with(".material_instance.json")
                                    ? fname.substr(0, fname.size() - std::string_view{".material_instance.json"}.size())
                                    : r.name;
                } else if (r.assetType == "material") {
                    kind = AssetKind::Material;
                    assetName = fname.ends_with(".material.json")
                                    ? fname.substr(0, fname.size() - std::string_view{".material.json"}.size())
                                    : r.name;
                } else if (r.assetType == "texture") {
                    kind = AssetKind::Texture;
                } else if (r.assetType == "prefab") {
                    kind = AssetKind::Prefab;
                } else if (r.assetType != "mesh") {
                    continue;
                }
                assetEntries_.push_back({
                    .name = fname,
                    .path = r.path,
                    .assetName = std::move(assetName),
                    .guid = r.guid,
                    .collection = r.collection,
                    .tags = r.tags,
                    .status = r.status,
                    .diagnosticsSummary = r.diagnosticsSummary,
                    .usedBySummary = r.usedBySummary,
                    .thumbnailPath = r.thumbnailPath,
                    .dependencyCount = r.dependencyCount,
                    .usedByCount = r.usedByCount,
                    .hasMeta = !r.guid.empty(),
                    .kind = kind,
                });
            }
            std::vector<onora::editor::RegistryAsset> libAssets;
            if (daemonClient_.fetchLibraryAssets(libAssets)) {
                for (const auto& r : libAssets) {
                    AssetKind kind = AssetKind::Mesh;
                    std::string assetName;
                    if (r.assetType == "scene") {
                        kind = AssetKind::Scene;
                    } else if (r.assetType == "material_instance") {
                        kind = AssetKind::MaterialInstance;
                        assetName = r.name;
                    } else if (r.assetType == "material") {
                        kind = AssetKind::Material;
                        assetName = r.name;
                    } else if (r.assetType == "texture") {
                        kind = AssetKind::Texture;
                    } else if (r.assetType == "prefab") {
                        kind = AssetKind::Prefab;
                    }
                    const std::filesystem::path p{r.path};
                    assetEntries_.push_back({
                        .name = p.filename().string(),
                        .path = r.path,
                        .assetName = std::move(assetName),
                        .collection = r.collection,
                        .status = "library",
                        .thumbnailPath = r.thumbnailPath,
                        .metadata = r.metadata,
                        .sizeBytes = r.sizeBytes,
                        .isLibrary = true,
                        .kind = kind,
                    });
                }
            }
            std::ranges::sort(assetEntries_, [](const AssetEntry& a, const AssetEntry& b) {
                if (a.isLibrary != b.isLibrary) {
                    return !a.isLibrary;
                }
                if (a.kind != b.kind) {
                    return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                }
                return a.name < b.name;
            });
            return;
        }
        std::error_code ec;
        if (!std::filesystem::is_directory("assets", ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::recursive_directory_iterator("assets", ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const auto fname = entry.path().filename().string();
            const auto ext = entry.path().extension();
            if (fname == "input.json") {
                continue;
            }
            if (fname.ends_with(".material_instance.json")) {
                const std::string base = fname.substr(0, fname.size() - std::string_view{".material_instance.json"}.size());
                assetEntries_.push_back({
                    .name = fname,
                    .path = entry.path().string(),
                    .assetName = base,
                    .kind = AssetKind::MaterialInstance,
                });
            } else if (fname.ends_with(".material.json")) {
                const std::string base = fname.substr(0, fname.size() - std::string_view{".material.json"}.size());
                assetEntries_.push_back({
                    .name = fname,
                    .path = entry.path().string(),
                    .assetName = base,
                    .kind = AssetKind::Material,
                });
            } else if (fname.ends_with(".scene.json")) {
                assetEntries_.push_back({
                    .name = fname,
                    .path = entry.path().string(),
                    .assetName = {},
                    .kind = AssetKind::Scene,
                });
            } else if (fname.ends_with(".prefab.json")) {
                assetEntries_.push_back({
                    .name = fname,
                    .path = entry.path().string(),
                    .assetName = {},
                    .kind = AssetKind::Prefab,
                });
            } else if (ext == ".gltf" || ext == ".glb" || ext == ".fbx") {
                assetEntries_.push_back({
                    .name = fname,
                    .path = entry.path().string(),
                    .assetName = {},
                    .kind = AssetKind::Mesh,
                });
            } else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" ||
                       ext == ".bmp" || ext == ".webp") {
                assetEntries_.push_back({
                    .name = fname,
                    .path = entry.path().string(),
                    .assetName = {},
                    .kind = AssetKind::Texture,
                });
            }
        }
        std::ranges::sort(assetEntries_, [](const AssetEntry& a, const AssetEntry& b) {
            if (a.kind != b.kind) {
                return static_cast<int>(a.kind) < static_cast<int>(b.kind);
            }
            return a.name < b.name;
        });
        for (auto& asset : assetEntries_) {
            loadSidecarMeta(asset);
        }
    }

    enum class AssetKind : uint8_t { Scene, Mesh, Material, MaterialInstance, Texture, Prefab };

    struct AssetEntry {
        std::string name;
        std::string path;
        std::string assetName;
        std::string guid;
        std::string collection;
        std::string tags;
        std::string status;
        std::string diagnosticsSummary;
        std::string usedBySummary;
        std::string thumbnailPath;
        std::string metadata;
        uint64_t sizeBytes = 0;
        size_t dependencyCount = 0;
        size_t usedByCount = 0;
        bool hasMeta = false;
        bool isLibrary = false;
        AssetKind kind = AssetKind::Mesh;
    };

    void spawnPrefabFromFile(const std::filesystem::path& prefabPath) {
        simdjson::dom::parser parser;
        simdjson::dom::element doc;
        if (parser.load(prefabPath.string()).get(doc) != simdjson::SUCCESS) {
            showToast("Failed to load prefab: " + prefabPath.filename().string());
            return;
        }
        std::string_view assetPath;
        if (doc["asset"].get(assetPath) != simdjson::SUCCESS || assetPath.empty()) {
            showToast("Prefab missing 'asset' field");
            return;
        }
        const glm::vec3 basePos = spawnPosInFront();
        onora::SceneData before = runtime().exportSceneData();
        onora::SceneEntity ent;
        ent.name = prefabPath.stem().stem().string();
        ent.asset = std::string{assetPath};
        ent.position = basePos;
        ent.motion = onora::BodyMotion::Static;
        const onora::Entity spawned = runtime().spawnEntity(ent);

        simdjson::dom::array lights;
        if (doc["lights"].get(lights) == simdjson::SUCCESS) {
            for (const simdjson::dom::element l : lights) {
                onora::SceneLight light;
                std::string_view lname;
                light.name = (l["name"].get(lname) == simdjson::SUCCESS) ? std::string{lname} : "Prefab Light";
                glm::vec3 offset{0.0F, 2.0F, 0.0F};
                simdjson::dom::array pos;
                if (l["position"].get(pos) == simdjson::SUCCESS && pos.size() >= 3) {
                    offset.x = static_cast<float>(pos.at(0).get_double().value());
                    offset.y = static_cast<float>(pos.at(1).get_double().value());
                    offset.z = static_cast<float>(pos.at(2).get_double().value());
                }
                light.position = basePos + offset;
                double energy = 15.0;
                if (l["energy"].get(energy) == simdjson::SUCCESS) {
                    light.intensity = static_cast<float>(energy);
                }
                double radius = 10.0;
                if (l["radius"].get(radius) == simdjson::SUCCESS) {
                    light.radius = static_cast<float>(radius);
                }
                simdjson::dom::array col;
                if (l["color"].get(col) == simdjson::SUCCESS && col.size() >= 3) {
                    light.color.x = static_cast<float>(col.at(0).get_double().value());
                    light.color.y = static_cast<float>(col.at(1).get_double().value());
                    light.color.z = static_cast<float>(col.at(2).get_double().value());
                }
                (void)runtime().addPointLight(light);
            }
        }

        simdjson::dom::array sockets;
        if (doc["sockets"].get(sockets) == simdjson::SUCCESS) {
            for (const simdjson::dom::element sock : sockets) {
                onora::SceneEntity sockEnt;
                std::string_view sname;
                sockEnt.name = (sock["name"].get(sname) == simdjson::SUCCESS) ? std::string{sname} : "Socket";
                simdjson::dom::array pos;
                if (sock["position"].get(pos) == simdjson::SUCCESS && pos.size() >= 3) {
                    sockEnt.position = basePos + glm::vec3{
                                                     static_cast<float>(pos.at(0).get_double().value()),
                                                     static_cast<float>(pos.at(1).get_double().value()),
                                                     static_cast<float>(pos.at(2).get_double().value()),
                                                 };
                }
                simdjson::dom::array rot;
                if (sock["rotationDeg"].get(rot) == simdjson::SUCCESS && rot.size() >= 3) {
                    sockEnt.rotationDeg = glm::vec3{
                        static_cast<float>(rot.at(0).get_double().value()),
                        static_cast<float>(rot.at(1).get_double().value()),
                        static_cast<float>(rot.at(2).get_double().value()),
                    };
                }
                simdjson::dom::array scl;
                if (sock["scale"].get(scl) == simdjson::SUCCESS && scl.size() >= 3) {
                    sockEnt.scale = glm::vec3{
                        static_cast<float>(scl.at(0).get_double().value()),
                        static_cast<float>(scl.at(1).get_double().value()),
                        static_cast<float>(scl.at(2).get_double().value()),
                    };
                }
                sockEnt.visible = false;
                (void)runtime().spawnEntity(sockEnt);
            }
        }

        if (!spawned.isNull()) {
            setEntitySelection(spawned);
            pushUndo("Spawn Prefab", std::move(before), runtime().exportSceneData());
            showToast("Spawned prefab " + ent.name);
        }
    }

    static auto toLowerAscii(const std::string_view s) -> std::string {
        std::string out;
        out.reserve(s.size());
        for (const char c : s) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        return out;
    }

    static auto assetKindName(const AssetKind kind) -> const char* {
        switch (kind) {
            case AssetKind::Scene:
                return "scene";
            case AssetKind::Mesh:
                return "mesh";
            case AssetKind::Material:
            case AssetKind::MaterialInstance:
                return "material";
            case AssetKind::Texture:
                return "texture";
            case AssetKind::Prefab:
                return "prefab";
        }
        return "asset";
    }

    static void loadSidecarMeta(AssetEntry& entry) {
        const std::filesystem::path metaPath = entry.path + ".meta";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(metaPath, ec)) {
            return;
        }
        simdjson::dom::parser parser;
        simdjson::dom::element doc;
        if (parser.load(metaPath.string()).get(doc) != simdjson::SUCCESS) {
            return;
        }
        entry.hasMeta = true;
        std::string_view guid;
        if (doc["guid"].get(guid) == simdjson::SUCCESS) {
            entry.guid = std::string{guid};
        }
        std::string_view collection;
        if (doc["collection"].get(collection) == simdjson::SUCCESS) {
            entry.collection = std::string{collection};
        }
        simdjson::dom::array tags;
        if (doc["tags"].get(tags) == simdjson::SUCCESS) {
            std::string joined;
            for (const simdjson::dom::element tagEl : tags) {
                std::string_view tagStr;
                if (tagEl.get(tagStr) == simdjson::SUCCESS) {
                    if (!joined.empty()) {
                        joined += ", ";
                    }
                    joined += tagStr;
                }
            }
            entry.tags = std::move(joined);
        }
    }

    static auto matchesAssetSearch(const AssetEntry& entry, const std::string_view query) -> bool {
        if (query.empty()) {
            return true;
        }
        const std::string lowerQuery = toLowerAscii(query);
        const std::string kindStr = assetKindName(entry.kind);
        const std::string lowerCollection = toLowerAscii(entry.collection);
        const std::string lowerTags = toLowerAscii(entry.tags);
        const std::string hay = toLowerAscii(entry.name + " " + entry.path + " " + entry.assetName + " " +
                                             entry.guid + " " + entry.collection + " " + entry.tags);
        size_t start = 0;
        while (start < lowerQuery.size()) {
            const size_t space = lowerQuery.find(' ', start);
            const std::string_view token = space == std::string::npos
                                               ? std::string_view{lowerQuery}.substr(start)
                                               : std::string_view{lowerQuery}.substr(start, space - start);
            if (!token.empty()) {
                if (token.starts_with("type:")) {
                    if (kindStr != token.substr(5)) {
                        return false;
                    }
                } else if (token.starts_with("tag:")) {
                    if (lowerTags.find(token.substr(4)) == std::string::npos) {
                        return false;
                    }
                } else if (token.starts_with("collection:")) {
                    if (lowerCollection != token.substr(11)) {
                        return false;
                    }
                } else if (hay.find(token) == std::string::npos) {
                    return false;
                }
            }
            if (space == std::string::npos) {
                break;
            }
            start = space + 1;
        }
        return true;
    }

    void showToast(std::string message) {
        toastMessage_ = std::move(message);
        toastTimer_ = 2.8F;
    }

    void drawToast() {
        if (toastTimer_ <= 0.0F || toastMessage_.empty()) {
            return;
        }
        toastTimer_ -= std::max(lastDt_, 0.016F);
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const ImVec2 pos{vp->WorkPos.x + vp->WorkSize.x - 16.0F, vp->WorkPos.y + vp->WorkSize.y - 16.0F};
        ImGui::SetNextWindowPos(pos, ImGuiCond_Always, ImVec2{1.0F, 1.0F});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImColor(onora::editor::palette::kBgWell).Value);
        ImGui::PushStyleColor(ImGuiCol_Border, ImColor(onora::editor::palette::kAccent).Value);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0F);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                       ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin("##OnoraToast", nullptr, flags)) {
            ImGui::TextUnformatted(toastMessage_.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }

    void applyLayoutPreset(const LayoutPreset preset) {
        pendingLayoutPreset_ = preset;
        rebuildDockRequested_ = true;
        switch (preset) {
            case LayoutPreset::Level:
                showHierarchy_ = true;
                showInspector_ = true;
                showAssets_ = true;
                showProfiler_ = false;
                showMaterialEditor_ = false;
                showToast("Layout: Level");
                break;
            case LayoutPreset::Material:
                showHierarchy_ = false;
                showInspector_ = true;
                showAssets_ = true;
                showProfiler_ = false;
                showMaterialEditor_ = true;
                showToast("Layout: Material");
                break;
            case LayoutPreset::Lighting:
                showHierarchy_ = true;
                showInspector_ = true;
                showAssets_ = false;
                showProfiler_ = true;
                showMaterialEditor_ = false;
                showToast("Layout: Lighting");
                break;
            case LayoutPreset::Clean:
                showHierarchy_ = false;
                showInspector_ = false;
                showAssets_ = false;
                showProfiler_ = false;
                showMaterialEditor_ = false;
                showToast("Layout: Clean");
                break;
        }
    }

    void rebuildCommandPalette() {
        std::vector<onora::editor::PaletteItem> items;
        items.push_back({"CMD", "Save Scene", "", "Ctrl+S", [this] {
                             triggerSaveScene(runtime().activeScenePath().extension() != ".json");
                             showToast("Saved scene");
                         }});
        items.push_back({"CMD", "Undo", undoStack_.empty() ? "" : undoStack_.back().description, "Ctrl+Z",
                         [this] { performUndo(); }});
        items.push_back({"CMD", "Redo", redoStack_.empty() ? "" : redoStack_.back().description, "Ctrl+Y",
                         [this] { performRedo(); }});
        items.push_back({"CMD", "Duplicate Selected", "", "Ctrl+D", [this] { (void)duplicateSelectedEntity(); }});
        items.push_back({"CMD", "Delete Selected", "", "Del", [this] { deleteSelected(); }});
        items.push_back({"CMD", "Focus Selected", "", "F", [this] { focusSelected(); }});
        items.push_back({"CMD", "Refresh Assets", "", "", [this] {
                             refreshAssetsList();
                             showToast("Assets refreshed");
                         }});
        items.push_back({"CMD", "Open Material Editor", "", "", [this] { showMaterialEditor_ = true; }});
        items.push_back({"CMD", "Reload Game Module", "", "F5", [this] {
                             if (runtime().reloadGameModule()) {
                                 syncWatchedModuleBaseline();
                                 showToast("Reloaded game module");
                             }
                         }});
        items.push_back({"VIEW", "Layout: Level", "", "Ctrl+1", [this] { applyLayoutPreset(LayoutPreset::Level); }});
        items.push_back(
            {"VIEW", "Layout: Material", "", "Ctrl+2", [this] { applyLayoutPreset(LayoutPreset::Material); }});
        items.push_back(
            {"VIEW", "Layout: Lighting", "", "Ctrl+3", [this] { applyLayoutPreset(LayoutPreset::Lighting); }});
        items.push_back({"VIEW", "Layout: Clean", "", "Ctrl+4", [this] { applyLayoutPreset(LayoutPreset::Clean); }});

        runtime().world().each<onora::NameComponent>(
            [&](const onora::Entity entity, const onora::NameComponent& name) {
                items.push_back({"ENTITY", name.name, "", "", [this, entity] {
                                     setEntitySelection(entity);
                                     focusSelected();
                                 }});
            });

        for (const auto& entry : assetEntries_) {
            const bool isMat = entry.kind == AssetKind::Material || entry.kind == AssetKind::MaterialInstance;
            const std::string display = isMat ? entry.assetName : entry.name;
            items.push_back({"ASSET", display, entry.path, "", [this, entry, isMat] {
                                 if (entry.kind == AssetKind::Scene) {
                                     if (runtime().loadScene(entry.path)) {
                                         setEntitySelection(onora::Entity::null());
                                         clearHistory();
                                         showToast("Loaded scene " + entry.name);
                                     }
                                 } else if (isMat) {
                                     showMaterialEditor_ = true;
                                     materialEditor_.openAsset(runtime(), entry.assetName);
                                 } else if (entry.kind == AssetKind::Prefab) {
                                     spawnPrefabFromFile(entry.path);
                                 } else if (entry.kind == AssetKind::Mesh) {
                                     onora::SceneEntity ent;
                                     ent.name = std::filesystem::path(entry.name).stem().string();
                                     ent.asset = entry.path;
                                     ent.position = spawnPosInFront();
                                     ent.motion = onora::BodyMotion::Static;
                                     spawnPresetEntity("Spawn Asset", std::move(ent));
                                     showToast("Spawned " + entry.name);
                                 }
                             }});
        }

        commandPalette_.setItems(std::move(items));
    }

    void drawPhysicsBuildPopup() {
        constexpr const char* kTitle = "Building Physics Shapes";
        const bool building = runtime().physicsRebuildInProgress();
        if (building) {
            if (!ImGui::IsPopupOpen(kTitle)) {
                ImGui::OpenPopup(kTitle);
            }
            if (ImGui::BeginPopupModal(kTitle, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                const double elapsed = runtime().physicsRebuildElapsedSeconds();
                const int dots = static_cast<int>(elapsed * 3.0) % 4;
                std::string line = "Building physics shapes";
                line.append(static_cast<size_t>(dots), '.');
                ImGui::TextUnformatted(line.c_str());
                ImGui::TextDisabled("Elapsed: %.1f s", elapsed);
                ImGui::ProgressBar(static_cast<float>(std::fmod(elapsed * 0.35, 1.0)), ImVec2{280.0F, 0.0F});
                ImGui::TextDisabled("Large meshes take a while. Prebake with scripts/bake_physics.sh.");
                ImGui::EndPopup();
            }
            physicsPopupOpen_ = true;
        } else if (physicsPopupOpen_) {
            if (ImGui::IsPopupOpen(kTitle) &&
                ImGui::BeginPopupModal(kTitle, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            physicsPopupOpen_ = false;
        }
    }

    void enterPlayMode() {
        savedPreviewPose_ = runtime().view().camera().pose();
        savedSceneData_ = runtime().exportSceneData();
        playing_ = true;
        setRenderViewPaused(false);
        if (std::filesystem::exists("assets/input.json")) {
            (void)runtime().input().loadConfig("assets/input.json");
        }
        runtime().input().setContextEnabled("Gameplay", true);
        runtime().input().setContextEnabled("Paused", false);
        runtime().startPhysicsRebuildAsync();
        runtime().view().resetHistory();
    }

    void exitPlayMode() {
        playing_ = false;
        setRenderViewPaused(false);
        runtime().input().setCursorLocked(false);
        runtime().input().setContextEnabled("Gameplay", false);
        runtime().input().setContextEnabled("Paused", false);
        restoreWithSelection(savedSceneData_);
        runtime().view().camera().setPose(savedPreviewPose_);
        runtime().view().resetHistory();
    }

    void updatePreviewCamera(const float dt, const bool viewportHovered) {
        if (!viewportHovered) {
            return;
        }
        auto& cam = runtime().view().camera();
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            cam.yaw += delta.x * 0.004F;
            cam.pitch = std::clamp(cam.pitch - (delta.y * 0.004F), -1.5F, 1.5F);
        }
        const float wheel = ImGui::GetIO().MouseWheel;
        if (wheel != 0.0F) {
            previewCamSpeed_ = std::clamp(previewCamSpeed_ + (wheel * 0.6F), 0.5F, 25.0F);
        }
        const float boost = ImGui::IsKeyDown(ImGuiKey_LeftShift) ? 2.5F : 1.0F;
        const float speed = previewCamSpeed_ * boost * dt;
        const glm::vec3 fwd = cam.forward();
        const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3{0.0F, 1.0F, 0.0F}));
        if (ImGui::IsKeyDown(ImGuiKey_W)) {
            cam.position += fwd * speed;
        }
        if (ImGui::IsKeyDown(ImGuiKey_S)) {
            cam.position -= fwd * speed;
        }
        if (ImGui::IsKeyDown(ImGuiKey_D)) {
            cam.position += right * speed;
        }
        if (ImGui::IsKeyDown(ImGuiKey_A)) {
            cam.position -= right * speed;
        }
        if (ImGui::IsKeyDown(ImGuiKey_E)) {
            cam.position.y += speed;
        }
        if (ImGui::IsKeyDown(ImGuiKey_Q)) {
            cam.position.y -= speed;
        }
    }

    int assetFilter_ = 0;
    char assetSearch_[128]{};
    std::string selectedCollection_;
    bool openMoveAssetModal_ = false;
    std::string moveAssetSrc_;
    std::array<char, 256> moveAssetDst_{};
    bool openLibraryRootsModal_ = false;
    bool openLibraryImportModal_ = false;
    std::array<char, 512> libraryRootDraft_{};
    std::array<char, 512> libraryImportPath_{};
    std::array<char, 192> libraryImportName_{};
    std::array<char, 128> libraryImportCollection_{};
    std::array<char, 192> libraryImportTags_{};
    std::vector<std::string> libraryRoots_;
    std::vector<std::string> libraryConfiguredRoots_;
    struct AssetThumbTex {
        bool attempted = false;
        blutmond::Image image{};
        uint64_t descriptor = 0;
    };
    std::unordered_map<std::string, AssetThumbTex> assetThumbs_;
    std::string toastMessage_;
    float toastTimer_ = 0.0F;
    onora::editor::CommandPalette commandPalette_;
    onora::editor::DaemonClient daemonClient_;
    LayoutPreset pendingLayoutPreset_ = LayoutPreset::Level;
    bool rebuildDockRequested_ = false;

    bool dockBuilt_ = false;
    bool viewportShown_ = false;
    bool showHierarchy_ = true;
    bool showInspector_ = true;
    bool showAssets_ = true;
    bool showProfiler_ = true;
    bool showMaterialEditor_ = false;
    bool showAllColliders_ = false;
    bool playing_ = false;
    bool gizmoLocal_ = false;
    bool snapEnabled_ = false;
    bool showGrid_ = true;
    bool physicsPopupOpen_ = false;
    bool sceneDirty_ = false;
    bool openSaveAsModal_ = false;
    float snapTranslate_ = 0.25F;
    float snapRotate_ = 15.0F;
    float snapScale_ = 0.25F;
    float previewCamSpeed_ = 3.5F;

    GizmoTool activeTool_ = GizmoTool::Move;
    GreyboxShape greyboxShape_ = GreyboxShape::None;
    bool greyboxDragging_ = false;
    glm::vec3 greyboxAnchor_{0.0F};
    glm::vec3 greyboxCurrent_{0.0F};
    float greyboxBaseY_ = 0.0F;
    float greyboxHeight_ = 3.0F;
    float greyboxGrid_ = 1.0F;
    bool openingDragging_ = false;
    onora::Entity openingWall_ = onora::Entity::null();
    int openingNormalAxis_ = 0;
    int openingNormalSign_ = 1;
    int openingHorizAxis_ = 2;
    float openingPlaneCoord_ = 0.0F;
    glm::vec3 openingStartLocal_{0.0F};
    glm::vec3 openingCurrentLocal_{0.0F};
    glm::vec3 openingWallPosition_{0.0F};
    glm::vec3 openingWallScale_{1.0F};
    glm::vec3 openingWallRotationDeg_{0.0F};
    glm::mat4 openingWallRot_{1.0F};
    glm::mat4 openingWallInvRot_{1.0F};
    int openingSerial_ = 1;
    bool boxSelecting_ = false;
    bool boxSelectAdd_ = false;
    ImVec2 boxSelectStart_{};
    ImVec2 boxSelectCurrent_{};
    SelectionKind selectionKind_ = SelectionKind::Entity;
    onora::Entity selectedEntity_ = onora::Entity::null();
    std::vector<onora::Entity> selectedEntities_;
    std::array<char, 128> searchBuf_{};
    std::array<char, 128> customScriptBuf_{};
    std::array<char, 256> saveAsBuf_{};
    std::vector<AssetEntry> assetEntries_;
    std::array<float, 120> frameHistory_{};
    size_t frameHistoryIndex_ = 0;

    bool gizmoEditing_ = false;
    bool gizmoDirty_ = false;
    onora::SceneData gizmoBefore_{};
    bool resizeDragging_ = false;
    bool resizeDirty_ = false;
    onora::Entity resizeEntity_ = onora::Entity::null();
    int resizeAxis_ = 0;
    int resizeSide_ = 1;
    glm::vec3 resizeAxisWorld_{0.0F};
    glm::vec3 resizeStartHandle_{0.0F};
    glm::vec3 resizeStartPosition_{0.0F};
    glm::vec3 resizeStartScale_{1.0F};
    glm::vec3 resizeLocalMin_{0.0F};
    glm::vec3 resizeLocalMax_{0.0F};
    onora::SceneData resizeBefore_{};
    std::unordered_map<std::string, std::pair<glm::vec3, glm::vec3>> resizeBoundsCache_;
    std::string resizeBoundsScenePath_;
    struct ResizeSnapPlane {
        float coord = 0.0F;
        std::string label;
    };
    std::vector<ResizeSnapPlane> resizeSnapPlanes_;
    float resizeStartFixedProj_ = 0.0F;
    std::string resizeSnapLabel_ = "Free";

    bool inspectorEditing_ = false;
    bool inspectorDirty_ = false;
    onora::SceneData inspectorBefore_{};

    std::vector<UndoEntry> undoStack_;
    std::vector<UndoEntry> redoStack_;
    std::vector<onora::Entity> hierarchyEnts_;
    std::vector<onora::Entity> hierarchyLights_;

    float lastDt_ = 1.0F / 60.0F;
    CameraPose savedPreviewPose_{};
    onora::SceneData savedSceneData_{};

    std::filesystem::path watchedModulePath_;
    std::filesystem::file_time_type watchedModuleMtime_{};
    uintmax_t watchedModuleSize_ = 0;
    float moduleWatchAccum_ = 0.0F;
    float moduleReloadDebounce_ = 0.0F;
    bool moduleReloadPending_ = false;

    struct BakeJob {
        std::thread thread;
        std::atomic<float> progress{0.0F};
        std::atomic<bool> finished{false};
        std::mutex stageMutex;
        std::string stage;
        std::string assetPath;
        bool attachToEntity = false;
        std::string targetName;
        std::string targetAsset;
        onora::PhysicsBakeStats result;
        std::string error;
    };

    BakeJob bakeJob_;
    bool bakeActive_ = false;
    std::string bakeError_;
    onora::editor::MaterialEditorWindow materialEditor_;
};

}  // namespace

namespace onora {

auto createApplication(int argc, char** argv) -> std::unique_ptr<Application> {
    ApplicationConfig config{
        .title = "Onora Editor",
        .initialScene = "assets/scenes/sandbox.scene.json",
        .extent = {.width = 1600, .height = 900},
        .mode = AppMode::Editor,
    };

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--scene" && i + 1 < argc) {
            config.initialScene = argv[++i];
        } else if (arg == "--frames" && i + 1 < argc) {
            config.maxFrames = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--screenshot" && i + 1 < argc) {
            config.screenshotPath = argv[++i];
            config.headless = true;
        } else if (arg == "--headless") {
            config.headless = true;
        } else if (arg == "--validation") {
            config.validationLayers = true;
        } else if (arg == "--taa") {
            config.taa = true;
        } else if (arg == "--no-taa") {
            config.taa = false;
        }
    }

    return std::make_unique<EditorApp>(std::move(config));
}

}  // namespace onora
