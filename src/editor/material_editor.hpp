#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "runtime/materials/compiler.hpp"
#include "runtime/materials/graph.hpp"

namespace ax::NodeEditor {
struct EditorContext;
}

namespace onora {
class Runtime;
}

namespace onora::editor {

class GpuMaterialPreview;

class MaterialEditorWindow {
   public:
    MaterialEditorWindow();
    ~MaterialEditorWindow();

    MaterialEditorWindow(const MaterialEditorWindow&) = delete;
    auto operator=(const MaterialEditorWindow&) -> MaterialEditorWindow& = delete;
    MaterialEditorWindow(MaterialEditorWindow&&) = delete;
    auto operator=(MaterialEditorWindow&&) -> MaterialEditorWindow& = delete;

    void openAsset(Runtime& runtime, std::string_view assetName);
    void draw(Runtime& runtime, bool* open);

   private:
    struct PreviewGpu;
    struct TextureCache;

    void loadAsset(Runtime& runtime, std::string_view assetName);
    void compileCurrent(Runtime& runtime, bool applyToRuntime);
    void saveCurrent(Runtime& runtime);
    void syncGraphToAsset(Runtime& runtime) const;
    void updatePreview(Runtime& runtime, float dt);
    void handleCanvasShortcuts();
    void alignSelectedNodes();
    void duplicateNode(uint64_t guid);
    void convertNodeToParameter(uint64_t guid);
    void drawToolbar(Runtime& runtime);
    void drawPreviewPane(Runtime& runtime, float width, float height);
    void drawCanvas(Runtime& runtime);
    void drawNodeContextPalette();
    void drawNodeAndLinkContextMenus();
    void drawShaderCodeModal();
    void drawDetailsPanel(Runtime& runtime);
    void drawInstanceDetails(Runtime& runtime);
    void drawNodeDetails(materials::GraphNode& node);
    void drawMainDetails();
    auto spawnNode(std::string_view typeId, float x, float y) -> uint64_t;
    auto nextGuid() -> uint64_t;
    auto findNode(uint64_t guid) -> materials::GraphNode*;
    auto isInputPinConnected(uint64_t guid, std::string_view pin) const -> bool;
    auto isOutputPinConnected(uint64_t guid, std::string_view pin) const -> bool;
    auto hasErrorForNode(uint64_t guid) const -> bool;
    auto firstErrorForNode(uint64_t guid) const -> std::string;

    ax::NodeEditor::EditorContext* context_ = nullptr;
    std::unique_ptr<PreviewGpu> preview_;
    std::unique_ptr<GpuMaterialPreview> gpuPreview_;
    std::unique_ptr<TextureCache> texCache_;
    std::string activeAssetName_;
    std::string instanceParentName_;
    bool activeIsInstance_ = false;
    bool loaded_ = false;
    bool dirty_ = false;
    bool realtime_ = true;
    bool needsCompile_ = false;
    bool pendingPositions_ = false;
    bool pendingFit_ = false;
    bool previewDirty_ = true;
    bool previewAutoOrbit_ = false;
    bool previewShowGrid_ = true;
    bool showShaderCode_ = false;
    bool focusPaletteSearch_ = false;
    int previewMeshIndex_ = 0;
    float previewYaw_ = 0.65F;
    float previewPitch_ = 0.35F;
    float previewDist_ = 2.65F;
    float previewLightYaw_ = 0.65F;
    float previewLightPitch_ = 0.80F;
    float previewTime_ = 0.0F;

    uint64_t previewNodeGuid_ = 0;
    uint64_t contextNodeGuid_ = 0;
    size_t contextLinkIndex_ = 0;
    bool hasContextLink_ = false;

    bool hasPendingWire_ = false;
    uint64_t pendingWireGuid_ = 0;
    std::string pendingWirePin_;
    bool pendingWireIsOutput_ = true;

    materials::MaterialGraph graph_;
    materials::CompileStats lastStats_;
    std::string lastGeneratedSource_;
    std::vector<SceneShaderParam> lastCompiledParams_;
    std::vector<materials::CompileError> lastErrors_;
    std::string lastStatus_;
    bool lastCompileOk_ = false;

    uint64_t selectedNodeGuid_ = 0;
    uint64_t nextGuid_ = 1;
    std::array<char, 128> paletteSearch_{};
    float paletteSpawnX_ = 0.0F;
    float paletteSpawnY_ = 0.0F;
};

}
