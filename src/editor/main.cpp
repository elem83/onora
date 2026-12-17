#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "editor/editor_theme.hpp"
#include "editor/viewport_overlay.hpp"
#include "runtime/application.hpp"
#include "runtime/entrypoint.hpp"
#include "runtime/physics_bake.hpp"

#include <GLFW/glfw3.h>
#define GLM_ENABLE_EXPERIMENTAL
#include <ImGuizmo.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <format>
#include <mutex>
#include <print>
#include <thread>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using onora::editor::SelectionKind;

enum class GizmoTool : uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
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

void drawShaderPanel(onora::Runtime& runtime) {
    blutmond::ShaderSystem& shaders = runtime.shaders();
    onora::SceneShaders& config = runtime.shaderConfig();
    bool any = false;
    if (blutmond::ShaderEffect* effect = shaders.vertexEffect(); effect != nullptr) {
        any = true;
        if (ImGui::TreeNode("Vertex shader")) {
            ImGui::TextDisabled("%s", config.vertex.c_str());
            (void)drawShaderParams(effect, config.vertexParams);
            ImGui::TreePop();
        }
    }
    if (blutmond::ShaderEffect* effect = shaders.materialEffect(); effect != nullptr) {
        any = true;
        if (ImGui::TreeNode("Material shader")) {
            ImGui::TextDisabled("%s", config.material.c_str());
            (void)drawShaderParams(effect, config.materialParams);
            ImGui::TreePop();
        }
    }
    for (onora::SceneShaderPost& post : config.posts) {
        const std::string lookup = post.name.empty() ? std::filesystem::path(post.path).stem().string() : post.name;
        blutmond::ShaderEffect* effect = shaders.findPost(lookup);
        if (effect == nullptr) {
            continue;
        }
        any = true;
        const std::string label = post.name.empty() ? lookup : post.name;
        if (ImGui::TreeNode(label.c_str())) {
            ImGui::TextDisabled("%s", post.path.c_str());
            (void)drawShaderParams(effect, post.params);
            ImGui::TreePop();
        }
    }
    if (!any) {
        ImGui::TextDisabled("No shaders assigned");
    }
    if (ImGui::Button("Reload Shaders")) {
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
        runtime().input().setContextEnabled("Gameplay", false);
        refreshAssetsList();
    }

    void onUpdate(const float dt) override {
        pollBakeJob();
        lastDt_ = dt;
        frameHistory_[frameHistoryIndex_] = smoothedFrameMs();
        frameHistoryIndex_ = (frameHistoryIndex_ + 1) % frameHistory_.size();

        pollGameModuleWatcher(dt);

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
        inspectorEditing_ = false;
    }

    void restoreWithSelection(const onora::SceneData& state) {
        std::string prevName;
        if (runtime().world().valid(selectedEntity_)) {
            if (const auto* nc = runtime().world().tryGet<onora::NameComponent>(selectedEntity_)) {
                prevName = nc->name;
            }
        }
        runtime().restoreSceneData(state);
        selectedEntity_ = onora::Entity::null();
        if (!prevName.empty()) {
            for (const auto& [e, nc] : runtime().world().query<const onora::NameComponent>()) {
                if (nc.name == prevName) {
                    selectedEntity_ = e;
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
        if (!world.valid(selectedEntity_) || selectionKind_ != SelectionKind::Entity) {
            return onora::Entity::null();
        }
        onora::SceneData before = runtime().exportSceneData();
        onora::SceneEntity copy;
        if (const auto* nc = world.tryGet<onora::NameComponent>(selectedEntity_)) {
            copy.name = nc->name + " Copy";
        }
        if (const auto* xf = world.tryGet<onora::TransformComponent>(selectedEntity_)) {
            copy.position = xf->position + glm::vec3{0.5F, 0.0F, 0.0F};
            copy.rotationDeg = xf->rotationDeg;
            copy.scale = xf->scale;
        }
        if (const auto* mc = world.tryGet<onora::MeshComponent>(selectedEntity_)) {
            copy.asset = mc->asset;
            copy.visible = mc->visible;
            copy.castShadows = mc->castShadows;
        }
        if (const auto* baked = world.tryGet<onora::BakedMeshComponent>(selectedEntity_)) {
            copy.hasBakedMesh = true;
            copy.bakedAsset = baked->asset;
            copy.bakedVisible = baked->visible;
            copy.bakedSourceTriangles = baked->sourceTriangles;
            copy.bakedTriangles = baked->bakedTriangles;
        }
        if (const auto* rb = world.tryGet<onora::RigidBodyComponent>(selectedEntity_)) {
            copy.motion = rb->motion;
            copy.mass = rb->mass;
            copy.restitution = rb->restitution;
            copy.friction = rb->friction;
            copy.lockRotationX = rb->lockRotationX;
            copy.lockRotationY = rb->lockRotationY;
            copy.lockRotationZ = rb->lockRotationZ;
        }
        if (const auto* col = world.tryGet<onora::ColliderComponent>(selectedEntity_)) {
            copy.colliderShape = col->shape;
            copy.colliderHalfExtents = col->halfExtents;
            copy.colliderRadius = col->radius;
            copy.colliderHalfHeight = col->halfHeight;
            copy.colliderOffset = col->offset;
            copy.isTrigger = col->isTrigger;
        }
        if (const auto* sc = world.tryGet<onora::ScriptComponent>(selectedEntity_)) {
            for (const auto& slot : sc->slots) {
                copy.scripts.push_back(slot.typeName);
            }
        }
        const onora::Entity created = runtime().spawnEntity(copy);
        if (!created.isNull()) {
            selectedEntity_ = created;
            pushUndo("Duplicate Entity", std::move(before), runtime().exportSceneData());
        }
        return created;
    }

    void deleteSelected() {
        auto& world = runtime().world();
        if (!world.valid(selectedEntity_) ||
            (selectionKind_ != SelectionKind::Entity && selectionKind_ != SelectionKind::Light)) {
            return;
        }
        onora::SceneData before = runtime().exportSceneData();
        runtime().removeEntity(selectedEntity_);
        selectedEntity_ = onora::Entity::null();
        pushUndo("Delete Selected", std::move(before), runtime().exportSceneData());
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
        if (playing_ || ImGui::GetIO().WantTextInput) {
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        const bool ctrl = io.KeyCtrl;
        const bool shift = io.KeyShift;

        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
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
                selectionKind_ = SelectionKind::Entity;
                selectedEntity_ = onora::Entity::null();
                clearHistory();
            }
        } else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
            deleteSelected();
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
            if (ImGui::Button("Save", ImVec2{100.0F, 0.0F})) {
                const std::filesystem::path target{saveAsBuf_.data()};
                if (!target.empty() && runtime().saveScene(target)) {
                    sceneDirty_ = false;
                    refreshAssetsList();
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2{100.0F, 0.0F})) {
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
                    selectionKind_ = SelectionKind::Entity;
                    selectedEntity_ = onora::Entity::null();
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
            ImGui::MenuItem("Hierarchy", nullptr, &showHierarchy_);
            ImGui::MenuItem("Inspector", nullptr, &showInspector_);
            ImGui::MenuItem("Assets", nullptr, &showAssets_);
            ImGui::MenuItem("Profiler", nullptr, &showProfiler_);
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
                } else if (ImGui::IsKeyPressed(ImGuiKey_W)) {
                    activeTool_ = GizmoTool::Move;
                } else if (ImGui::IsKeyPressed(ImGuiKey_E)) {
                    activeTool_ = GizmoTool::Rotate;
                } else if (ImGui::IsKeyPressed(ImGuiKey_R)) {
                    activeTool_ = GizmoTool::Scale;
                }
            }

            auto toolButton = [&](const char* icon, const char* tooltip, const GizmoTool tool) {
                const bool active = activeTool_ == tool;
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImColor(onora::editor::palette::kAccent).Value);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImColor(onora::editor::palette::kAccentHover).Value);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kBgVoid).Value);
                }
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{0.0F, 0.0F});
                if (ImGui::Button(icon, ImVec2{26.0F, 24.0F})) {
                    activeTool_ = tool;
                }
                ImGui::PopStyleVar();
                if (active) {
                    ImGui::PopStyleColor(3);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tooltip);
                }
            };

            toolButton(onora::editor::icons::kSelect, "Select (Q)", GizmoTool::Select);
            ImGui::SameLine(0.0F, 2.0F);
            toolButton(onora::editor::icons::kMove, "Move (W)", GizmoTool::Move);
            ImGui::SameLine(0.0F, 2.0F);
            toolButton(onora::editor::icons::kRotate, "Rotate (E)", GizmoTool::Rotate);
            ImGui::SameLine(0.0F, 2.0F);
            toolButton(onora::editor::icons::kScale, "Scale (R)", GizmoTool::Scale);

            auto toggleButton = [&](const char* label, const float width, const bool active, const ImU32 activeColor,
                                    const char* tooltip) {
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImColor(activeColor).Value);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImColor(activeColor).Value);
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImColor(activeColor).Value);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kBgVoid).Value);
                }
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{0.0F, 0.0F});
                const bool pressed = ImGui::Button(label, ImVec2{width, 24.0F});
                ImGui::PopStyleVar();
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

            const float centerStart = std::max((vp->WorkSize.x * 0.5F) - 86.0F, 340.0F);
            ImGui::SameLine(centerStart);

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{10.0F, 0.0F});
            if (!playing_) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kPlayGreen).Value);
                const std::string playLabel = std::string{onora::editor::icons::kPlay} + " Play";
                if (ImGui::Button(playLabel.c_str(), ImVec2{76.0F, 24.0F})) {
                    enterPlayMode();
                }
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, ImColor(onora::editor::palette::kStopRed).Value);
                const std::string stopLabel = std::string{onora::editor::icons::kStop} + " Stop";
                if (ImGui::Button(stopLabel.c_str(), ImVec2{76.0F, 24.0F})) {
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
            if (ImGui::Button(pauseLabel.c_str(), ImVec2{82.0F, 24.0F})) {
                setRenderViewPaused(!paused);
            }
            if (paused) {
                ImGui::PopStyleColor();
            }
            ImGui::PopStyleVar();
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
        if (!dockBuilt_) {
            dockBuilt_ = true;
            if (!std::filesystem::exists("imgui.ini")) {
                buildDefaultDockLayout(dockId, dockSize);
            }
        }
        ImGui::DockSpace(dockId, ImVec2{0.0F, 0.0F}, ImGuiDockNodeFlags_None);
        ImGui::End();
    }

    void buildDefaultDockLayout(const ImGuiID dockId, const ImVec2 dockSize) {
        ImGui::DockBuilderRemoveNode(dockId);
        ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockId, dockSize);

        ImGuiID mainId = dockId;
        ImGuiID leftId = 0;
        ImGuiID rightId = 0;
        ImGuiID bottomId = 0;

        ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.19F, &leftId, &mainId);
        ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.27F, &rightId, &mainId);
        ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.25F, &bottomId, &mainId);

        ImGui::DockBuilderDockWindow(kHierarchyTitle, leftId);
        ImGui::DockBuilderDockWindow(kInspectorTitle, rightId);
        ImGui::DockBuilderDockWindow(kAssetsTitle, bottomId);
        ImGui::DockBuilderDockWindow(kProfilerTitle, bottomId);
        ImGui::DockBuilderDockWindow(kViewportTitle, mainId);
        ImGui::DockBuilderFinish(dockId);
    }

    void spawnPresetEntity(const char* undoDesc, onora::SceneEntity ent) {
        onora::SceneData before = runtime().exportSceneData();
        const onora::Entity spawned = runtime().spawnEntity(ent);
        if (!spawned.isNull()) {
            selectionKind_ = SelectionKind::Entity;
            selectedEntity_ = spawned;
            pushUndo(undoDesc, std::move(before), runtime().exportSceneData());
        }
    }

    void drawHierarchyPanel() {
        if (!ImGui::Begin(kHierarchyTitle, &showHierarchy_, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            return;
        }

        auto& world = runtime().world();
        if (!playing_) {
            if (ImGui::Button("+ Add")) {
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
                    selectionKind_ = SelectionKind::Entity;
                    selectedEntity_ = created;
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
                    selectionKind_ = SelectionKind::Light;
                    selectedEntity_ = spawned;
                    pushUndo("Add Point Light", std::move(before), runtime().exportSceneData());
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("+ Light")) {
                onora::SceneData before = runtime().exportSceneData();
                const size_t count = world.tryPool<onora::PointLightComponent>() != nullptr
                                         ? world.tryPool<onora::PointLightComponent>()->size()
                                         : 0;
                onora::SceneLight light;
                light.name = "Point Light " + std::to_string(count + 1);
                light.position = spawnPosInFront();
                const onora::Entity spawned = runtime().addPointLight(light);
                selectionKind_ = SelectionKind::Light;
                selectedEntity_ = spawned;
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
                    const bool selected = selectionKind_ == SelectionKind::Entity && selectedEntity_ == e;
                    ImGui::PushID(static_cast<int>(e.index()));
                    if (ImGui::Selectable(labelBuf.data(), selected)) {
                        selectionKind_ = SelectionKind::Entity;
                        selectedEntity_ = e;
                    }
                    if (!playing_ && ImGui::BeginPopupContextItem("##entCtx")) {
                        if (ImGui::MenuItem("Focus (F)")) {
                            selectionKind_ = SelectionKind::Entity;
                            selectedEntity_ = e;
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
                    selectionKind_ = SelectionKind::Light;
                    selectedEntity_ = e;
                }
                if (!playing_ && ImGui::BeginPopupContextItem("##lightCtx")) {
                    if (ImGui::MenuItem("Focus (F)")) {
                        selectionKind_ = SelectionKind::Light;
                        selectedEntity_ = e;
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
                    selectionKind_ = SelectionKind::SunLight;
                }
            }
            if (matchesSearch("Main Camera", filter)) {
                const std::string label = std::string{onora::editor::icons::kCamera} + "  Main Camera";
                if (ImGui::Selectable(label.c_str(), selectionKind_ == SelectionKind::Camera)) {
                    selectionKind_ = SelectionKind::Camera;
                }
            }
            ImGui::TreePop();
        }

        if (!duplicateTarget.isNull()) {
            selectionKind_ = SelectionKind::Entity;
            selectedEntity_ = duplicateTarget;
            (void)duplicateSelectedEntity();
        }
        if (!deleteEntity.isNull()) {
            onora::SceneData before = runtime().exportSceneData();
            if (selectedEntity_ == deleteEntity) {
                selectedEntity_ = onora::Entity::null();
            }
            runtime().removeEntity(deleteEntity);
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

            if (!playing_ && !renderViewPaused() && !gizmoEditing_) {
                updatePreviewCamera(lastDt_, hovered);
            }

            if (!playing_) {
                onora::editor::drawViewportWireframes(ImGui::GetWindowDrawList(), winPos, imgSize,
                                                      runtime().view().camera(), runtime().world(), selectedEntity_,
                                                      selectionKind_, showAllColliders_);
            }

            drawViewportGizmo(winPos, imgSize);

            if (!playing_ && hovered && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                glm::vec3 ro{};
                glm::vec3 rd{};
                onora::editor::screenPointToWorldRay(ImGui::GetMousePos(), winPos, imgSize, runtime().view().camera(),
                                                     ro, rd);
                const onora::editor::PickResult pick = onora::editor::pickSceneEntity(runtime().world(), ro, rd);
                if (pick.hit) {
                    selectionKind_ = pick.kind;
                    selectedEntity_ = pick.entity;
                }
            }

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 pillPos{winPos.x + 10.0F, winPos.y + 10.0F};
            const char* stateStr = playing_ ? "GAME (Esc: Stop)" : (renderViewPaused() ? "PAUSED" : "PERSP");
            const std::string pillText =
                std::string{stateStr} + "  " + std::to_string(ext.width) + "x" + std::to_string(ext.height);
            const ImVec2 textSize = ImGui::CalcTextSize(pillText.c_str());
            const ImVec2 pillMax{pillPos.x + textSize.x + 18.0F, pillPos.y + textSize.y + 8.0F};
            dl->AddRectFilled(pillPos, pillMax, IM_COL32(10, 10, 12, 210), 3.0F);
            dl->AddRect(pillPos, pillMax, onora::editor::palette::kBorder, 3.0F);
            const ImU32 textCol =
                playing_ ? onora::editor::palette::kPlayGreen : onora::editor::palette::kTextSecondary;
            dl->AddText(ImVec2{pillPos.x + 9.0F, pillPos.y + 4.0F}, textCol, pillText.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }

    void drawViewportGizmo(const ImVec2 origin, const ImVec2 size) {
        if (playing_ || activeTool_ == GizmoTool::Select || size.x < 64.0F || size.y < 64.0F) {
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
                decomposeWorldMatrix(model, xf.position, xf.rotationDeg, xf.scale);
                runtime().syncEntity(selectedEntity_);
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
                if (!playing_ && ImGui::SmallButton("x")) {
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
            if (ImGui::Button("+ Add Script")) {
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
                if (ImGui::Button("Add") && customScriptBuf_[0] != '\0') {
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
                if (ImGui::Checkbox("Visible", &mesh->visible)) {
                    mesh->visible = !mesh->visible;
                    onora::SceneData before = runtime().exportSceneData();
                    mesh->visible = !mesh->visible;
                    xfChanged = true;
                    pushUndo("Toggle Visible", std::move(before), runtime().exportSceneData());
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Cast Shadows", &mesh->castShadows)) {
                    mesh->castShadows = !mesh->castShadows;
                    onora::SceneData before = runtime().exportSceneData();
                    mesh->castShadows = !mesh->castShadows;
                    xfChanged = true;
                    pushUndo("Toggle Cast Shadows", std::move(before), runtime().exportSceneData());
                }
                if (!playing_ && ImGui::SmallButton("Remove Mesh")) {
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
                        if (ImGui::Checkbox("Visible##bakedVisible", &baked->visible)) {
                            baked->visible = !baked->visible;
                            onora::SceneData before = runtime().exportSceneData();
                            baked->visible = !baked->visible;
                            xfChanged = true;
                            pushUndo("Toggle Baked Mesh Visibility", std::move(before),
                                     runtime().exportSceneData());
                        }
                        if (!playing_ && ImGui::SmallButton("Re-bake Physics Mesh")) {
                            if (!bakeActive_) {
                                startBake(mesh->asset, true, selectedEntity_);
                            }
                        }
                        ImGui::SameLine();
                        if (!playing_ && ImGui::SmallButton("Remove Baked Mesh")) {
                            onora::SceneData before = runtime().exportSceneData();
                            world.remove<onora::BakedMeshComponent>(selectedEntity_);
                            pushUndo("Remove Baked Mesh", std::move(before), runtime().exportSceneData());
                        }
                    } else if (!playing_) {
                        if (ImGui::SmallButton("Bake Physics Mesh")) {
                            startBake(mesh->asset, true, selectedEntity_);
                        }
                    }
                    if (bakeActive_ && bakeJob_.attachToEntity && bakeJob_.assetPath == mesh->asset) {
                        drawBakeProgress();
                    }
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
                    if (!playing_ && ImGui::SmallButton("Remove Animation")) {
                        onora::SceneData before = runtime().exportSceneData();
                        world.remove<onora::AnimationComponent>(selectedEntity_);
                        pushUndo("Remove Animation", std::move(before), runtime().exportSceneData());
                    }
                } else if (!playing_ && ImGui::SmallButton("+ Add Animation")) {
                    onora::SceneData before = runtime().exportSceneData();
                    world.emplace<onora::AnimationComponent>(selectedEntity_, onora::AnimationComponent{});
                    world.emplaceOrReplace<onora::DirtyTransformTag>(selectedEntity_);
                    pushUndo("Add Animation", std::move(before), runtime().exportSceneData());
                }
            } else if (!playing_) {
                if (ImGui::SmallButton("+ Add Cube Mesh")) {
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
                    selectedEntity_ = runtime().spawnEntity(desc);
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
                            ImGui::SmallButton(hasBaked ? "Re-bake Physics Mesh##physicsBake"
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
                if (!playing_ && ImGui::Button("Match Preview")) {
                    const onora::SceneData before = runtime().exportSceneData();
                    const auto pose = runtime().view().camera().pose();
                    camXf.position = pose.position;
                    camXf.rotationDeg = {glm::degrees(pose.pitch), glm::degrees(pose.yaw), 0.0F};
                    camComp.fovDeg = glm::degrees(runtime().view().camera().fovY);
                    pushUndo("Match Game Camera", before, runtime().exportSceneData());
                }
                ImGui::SameLine();
                if (!playing_ && ImGui::Button("Snap Preview")) {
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
            sunChanged |= ImGui::SliderFloat("Exposure EV", &env.exposureEv, -4.0F, 4.0F, "%+.2f EV");
            anyEditChanged |= sunChanged;
            if (sunChanged) {
                runtime().syncEnvironment();
            }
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
        onora::editor::sectionLabel("SHADERS");
        drawShaderPanel(runtime());

        ImGui::End();
    }

    static auto isBakeableAsset(const std::string& path) -> bool {
        const std::string ext = std::filesystem::path{path}.extension().string();
        return ext == ".gltf" || ext == ".glb";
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
                    selectedEntity_ = candidate;
                    selectionKind_ = SelectionKind::Entity;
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

    void drawAssetsPanel() {
        if (!ImGui::Begin(kAssetsTitle, &showAssets_, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            return;
        }
        if (ImGui::Button("\uf021  Refresh")) {
            refreshAssetsList();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("assets/ (double-click .scene.json to load, .gltf/.glb to spawn)");
        if (bakeActive_) {
            ImGui::Separator();
            drawBakeProgress();
        } else if (!bakeError_.empty()) {
            ImGui::TextColored(ImVec4{0.95F, 0.40F, 0.35F, 1.0F}, "Bake failed: %s", bakeError_.c_str());
        }
        ImGui::Separator();

        const float cellSize = 112.0F;
        const float panelW = ImGui::GetContentRegionAvail().x;
        const int cols = std::max(static_cast<int>(panelW / cellSize), 1);

        if (ImGui::BeginTable("##assetsGrid", cols)) {
            for (const auto& entry : assetEntries_) {
                ImGui::TableNextColumn();
                ImGui::PushID(entry.path.c_str());
                const char* icon = entry.isScene ? onora::editor::icons::kLayers : onora::editor::icons::kCube;
                ImGui::Button(icon, ImVec2{72.0F, 48.0F});
                if (!playing_ && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    if (entry.isScene) {
                        if (runtime().loadScene(entry.path)) {
                            selectionKind_ = SelectionKind::Entity;
                            selectedEntity_ = onora::Entity::null();
                            clearHistory();
                        }
                    } else {
                        onora::SceneEntity ent;
                        ent.name = std::filesystem::path(entry.name).stem().string();
                        ent.asset = entry.path;
                        ent.position = spawnPosInFront();
                        ent.motion = onora::BodyMotion::Static;
                        spawnPresetEntity("Spawn Asset", std::move(ent));
                    }
                }
                if (!playing_ && !entry.isScene && ImGui::BeginPopupContextItem("##assetCtx")) {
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
                            selectionKind_ = SelectionKind::Entity;
                            selectedEntity_ = onora::Entity::null();
                            clearHistory();
                        }
                    }
                    if (isBakeableAsset(entry.path) &&
                        ImGui::MenuItem("Bake Physics Mesh", nullptr, false, !bakeActive_)) {
                        startBake(entry.path, false, onora::Entity::null());
                    }
                    ImGui::EndPopup();
                }
                ImGui::TextWrapped("%s", entry.name.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::End();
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
        std::error_code ec;
        if (!std::filesystem::is_directory("assets", ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::recursive_directory_iterator("assets", ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const auto ext = entry.path().extension();
            if (ext == ".json" || ext == ".gltf" || ext == ".glb") {
                if (entry.path().filename() == "input.json") {
                    continue;
                }
                assetEntries_.push_back({
                    .name = entry.path().filename().string(),
                    .path = entry.path().string(),
                    .isScene = ext == ".json",
                });
            }
        }
        std::ranges::sort(assetEntries_, [](const AssetEntry& a, const AssetEntry& b) {
            if (a.isScene != b.isScene) {
                return a.isScene > b.isScene;
            }
            return a.name < b.name;
        });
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
        runtime().rebuildPhysics();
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

    struct AssetEntry {
        std::string name;
        std::string path;
        bool isScene = false;
    };

    bool dockBuilt_ = false;
    bool viewportShown_ = false;
    bool showHierarchy_ = true;
    bool showInspector_ = true;
    bool showAssets_ = true;
    bool showProfiler_ = true;
    bool showAllColliders_ = false;
    bool playing_ = false;
    bool gizmoLocal_ = false;
    bool snapEnabled_ = false;
    bool sceneDirty_ = false;
    bool openSaveAsModal_ = false;
    float snapTranslate_ = 0.25F;
    float snapRotate_ = 15.0F;
    float snapScale_ = 0.25F;
    float previewCamSpeed_ = 3.5F;

    GizmoTool activeTool_ = GizmoTool::Move;
    SelectionKind selectionKind_ = SelectionKind::Entity;
    onora::Entity selectedEntity_ = onora::Entity::null();
    std::array<char, 128> searchBuf_{};
    std::array<char, 128> customScriptBuf_{};
    std::array<char, 256> saveAsBuf_{};
    std::vector<AssetEntry> assetEntries_;
    std::array<float, 120> frameHistory_{};
    size_t frameHistoryIndex_ = 0;

    bool gizmoEditing_ = false;
    bool gizmoDirty_ = false;
    onora::SceneData gizmoBefore_{};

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
