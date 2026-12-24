#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "runtime/components.hpp"
#include "runtime/ecs.hpp"
#include "runtime/game_module.hpp"
#include "runtime/input.hpp"
#include "runtime/physics.hpp"
#include "runtime/scene_file.hpp"
#include "runtime/script.hpp"

#include <blutmond.hpp>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <optional>
#include <string>

namespace onora {

struct TextureConfig {
    bool compressed = true;
    bool allowRuntimeEncode = false;
    std::filesystem::path cacheDir = "cache/textures";
    uint32_t maxSize = 2048;
};

struct RuntimeConfig {
    std::string title = "Onora";
    std::filesystem::path initialScene = "assets/scenes/sandbox.scene.json";
    gfx::Extent2D extent{.width = 1280, .height = 720};
    bool validationLayers = false;
    bool headless = false;
    bool taa = false;
    std::optional<blutmond::ContextConfig> adoptedContext;
    TextureConfig textures;
};

class Runtime {
   public:
    struct SubSceneNodeRange {
        uint32_t entityOffset = 0;
        uint32_t entityCount = 0;
    };

    explicit Runtime(const RuntimeConfig& config);
    ~Runtime();
    Runtime(const Runtime&) = delete;
    auto operator=(const Runtime&) -> Runtime& = delete;
    Runtime(Runtime&&) = delete;
    auto operator=(Runtime&&) -> Runtime& = delete;

    auto loadScene(const std::filesystem::path& path) -> bool;
    auto saveScene() -> bool;
    auto saveScene(const std::filesystem::path& path) -> bool;

    auto loadGameModule(const std::filesystem::path& path) -> bool;
    auto reloadGameModule() -> bool;
    void unloadGameModule();
    [[nodiscard]] auto gameModule() const -> const GameModule& {
        return gameModule_;
    }
    [[nodiscard]] auto gameModulePath() const -> const std::string& {
        return gameModulePath_;
    }

    [[nodiscard]] auto exportSceneData() const -> SceneData;
    void restoreSceneData(const SceneData& data);

    void syncEntity(Entity entity);
    void syncEntityTransform(Entity entity);
    void syncLight(Entity entity);
    void syncFogVolume(Entity entity);
    void syncEnvironment();
    void applyShaders();
    void syncDirtyTransforms();
    void syncActiveCamera();

    auto spawnEntity(const SceneEntity& entity) -> Entity;
    void removeEntity(Entity entity);
    void queueDestroyEntity(Entity entity);
    auto addPointLight(const SceneLight& light) -> Entity;
    void removePointLight(Entity entity);
    auto addFogVolume(const SceneFogVolume& volume) -> Entity;
    void removeFogVolume(Entity entity);

    void setParent(Entity child, Entity parent);
    void setActiveCamera(Entity cameraEntity);
    [[nodiscard]] auto viewportExtent() const -> glm::uvec2;
    [[nodiscard]] auto screenPointToRay(const glm::vec2& screenPx, glm::vec3& outOrigin,
                                          glm::vec3& outDir) const -> bool;
    [[nodiscard]] auto worldToScreen(const glm::vec3& worldPos, glm::vec2& outPx) const -> bool;
    [[nodiscard]] auto meshLocalBounds(std::string_view assetPath, glm::vec3& outMin, glm::vec3& outMax) const
        -> bool;

    [[nodiscard]] auto elapsedTime() const -> float {
        return elapsedTime_;
    }
    [[nodiscard]] auto frameCount() const -> uint64_t {
        return frameCount_;
    }
    void savePersistentBytes(std::string_view key, std::vector<uint8_t> data);
    [[nodiscard]] auto loadPersistentBytes(std::string_view key) const -> const std::vector<uint8_t>*;
    void clearPersistentState();

    void rebuildPhysics();
    void startPhysicsRebuildAsync();
    void pollPhysicsRebuild();
    void cancelPhysicsRebuild();
    [[nodiscard]] auto physicsRebuildInProgress() const -> bool {
        return physicsBuildPending_;
    }
    [[nodiscard]] auto physicsRebuildElapsedSeconds() const -> double;
    void stepSimulation(float dt, bool runScripts = true);
    void stopPhysics();

    void stopScripts();

    void focusCameraOnScene();
    void resize(gfx::Extent2D extent);

    void renderToTarget(gfx::CommandEncoder& cmd, uint32_t slot, uint64_t frameIndex, float dt,
                        const blutmond::RenderTarget& target, float smoothedFrameMs);

    void applyTextureConfig(const TextureConfig& config);
    [[nodiscard]] auto taaEnabled() const -> bool;
    void setTaaEnabled(bool enabled);
    [[nodiscard]] auto textureLoadSettings() const -> blutmond::SceneLoadSettings;

    auto world() -> World& {
        return world_;
    }
    auto world() const -> const World& {
        return world_;
    }
    auto commands() -> CommandBuffer& {
        return commands_;
    }
    auto environment() -> SceneEnvironment& {
        return environment_;
    }
    auto environment() const -> const SceneEnvironment& {
        return environment_;
    }
    auto sceneName() -> std::string& {
        return sceneName_;
    }
    auto sceneName() const -> const std::string& {
        return sceneName_;
    }
    auto shaderConfig() -> SceneShaders& {
        return shaderConfig_;
    }
    auto shaderConfig() const -> const SceneShaders& {
        return shaderConfig_;
    }
    auto shaders() -> blutmond::ShaderSystem& {
        return view_->shaders();
    }
    auto postShaderEffect(std::string_view nameOrPath) -> blutmond::ShaderEffect*;
    auto entityShaderEffect(Entity entity) -> blutmond::ShaderEffect*;
    auto materialShaderEffect(std::string_view materialName) -> blutmond::ShaderEffect*;
    auto materialAsset(std::string_view assetName) -> blutmond::ShaderEffect*;
    auto materialAssetEffects(std::string_view assetName) const
        -> const std::vector<blutmond::ShaderEffect*>&;
    auto materialAssetNames() const -> std::vector<std::string>;
    auto findMaterialAsset(std::string_view name) -> SceneMaterialAsset*;
    auto findMaterialAsset(std::string_view name) const -> const SceneMaterialAsset*;
    auto findMaterialInstance(std::string_view name) -> SceneMaterialInstance*;
    auto findMaterialInstance(std::string_view name) const -> const SceneMaterialInstance*;
    auto resolveMaterialAsset(std::string_view name, SceneMaterialAsset& out) const -> bool;
    auto isLibraryMaterialAsset(std::string_view name) const -> bool;
    void reloadMaterialAssets();
    auto saveLibraryMaterialAsset(std::string_view name) -> bool;
    auto saveLibraryMaterialInstance(std::string_view name) -> bool;
    auto createMaterialInstance(std::string_view parentName, std::string_view instanceName) -> bool;
    void reloadShaders() {
        applyShaders();
    }
    void pollShaders();
    auto input() -> Input& {
        return input_;
    }
    auto input() const -> const Input& {
        return input_;
    }
    auto physics() -> PhysicsWorld& {
        return physics_;
    }
    auto activeScenePath() const -> const std::filesystem::path& {
        return activeScenePath_;
    }
    auto lastLoadError() const -> const std::string& {
        return lastLoadError_;
    }

    auto context() -> blutmond::Context& {
        return *ctx_;
    }
    auto context() const -> const blutmond::Context& {
        return *ctx_;
    }
    auto bindless() -> blutmond::Bindless& {
        return *bindless_;
    }
    auto upload() -> blutmond::UploadContext& {
        return *upload_;
    }
    auto scene() -> blutmond::Scene& {
        return *scene_;
    }
    auto scene() const -> const blutmond::Scene& {
        return *scene_;
    }
    auto view() -> blutmond::View& {
        return *view_;
    }
    auto view() const -> const blutmond::View& {
        return *view_;
    }
    auto renderer() -> blutmond::Renderer& {
        return *renderer_;
    }
    auto settings() -> blutmond::Settings& {
        return *settings_;
    }
    auto settings() const -> const blutmond::Settings& {
        return *settings_;
    }
    auto device() -> blutmond::Device* {
        return device_.get();
    }

   private:
    TextureConfig textures_;
    struct AdoptedState {
        blutmond::Context ctx;
        blutmond::UploadContext upload;
        blutmond::Bindless bindless;

        explicit AdoptedState(const blutmond::ContextConfig& cfg);
    };

    auto loadStructuredScene(const std::filesystem::path& path) -> bool;
    auto loadRawGltfScene(const std::filesystem::path& path) -> bool;
    auto applySceneData(const SceneData& data, bool forceReloadGpu) -> bool;
    auto createEntityFromDesc(const SceneEntity& desc, std::vector<SpawnedInstance> instances) -> Entity;
    void syncEntityRecursive(Entity entity, const glm::mat4& parentWorld, uint32_t depth);
    void flushPendingDestroys();
    void dispatchPhysicsEvents();
    void runScriptPhase(float dt, uint8_t phase);

    std::unique_ptr<blutmond::Device> device_;
    std::unique_ptr<AdoptedState> adopted_;
    blutmond::Context* ctx_ = nullptr;
    blutmond::UploadContext* upload_ = nullptr;
    blutmond::Bindless* bindless_ = nullptr;

    std::unique_ptr<blutmond::Settings> settings_;
    std::unique_ptr<blutmond::Scene> scene_;
    std::unique_ptr<blutmond::View> view_;
    std::unique_ptr<blutmond::ViewResources> viewResources_;
    std::unique_ptr<blutmond::Renderer> renderer_;
    std::thread physicsBuildThread_;
    std::atomic<bool> physicsBuildDone_{false};
    std::unique_ptr<PhysicsWorld> physicsBuildResult_;
    std::chrono::steady_clock::time_point physicsBuildStart_{};
    bool physicsBuildPending_ = false;
    std::chrono::steady_clock::time_point lastShaderPoll_{};
    std::chrono::steady_clock::time_point lastMaterialDirScan_{};

    World world_;
    CommandBuffer commands_;
    Input input_;
    PhysicsWorld physics_;
    GameModule gameModule_;
    std::vector<std::pair<Entity, blutmond::ShaderEffect*>> entityShaderEffects_;
    std::unordered_map<std::string, blutmond::ShaderEffect*> materialShaderEffects_;
    std::string gameModulePath_;
    std::string sceneName_ = "Untitled";
    SceneEnvironment environment_;
    SceneShaders shaderConfig_;
    std::vector<SceneMaterialAsset> materialLibrary_;
    std::vector<SceneMaterialInstance> materialInstanceLibrary_;
    std::vector<std::filesystem::path> materialLibraryFiles_;
    std::vector<std::filesystem::path> materialInstanceFiles_;
    std::unordered_map<std::string, std::filesystem::path> materialLibrarySources_;
    std::unordered_map<std::string, std::filesystem::path> materialInstanceSources_;
    std::unordered_map<std::string, std::vector<blutmond::ShaderEffect*>> materialAssetEffects_;
    std::vector<blutmond::LoadedTexture2D> shaderTextures_;
    std::vector<std::string> shaderDependencies_;
    std::unordered_map<std::string, std::filesystem::file_time_type> shaderMtimes_;
    std::filesystem::path activeScenePath_;
    std::string lastLoadError_;
    std::unordered_map<std::string, SubSceneNodeRange> loadedSubScenes_;
    std::vector<Entity> scriptScratch_;
    std::vector<Entity> pendingDestroyEntities_;
    std::unordered_map<std::string, std::vector<uint8_t>> persistentState_;
    gfx::Extent2D extent_{1280, 720};
    float fixedAccumulator_ = 0.0F;
    float elapsedTime_ = 0.0F;
    uint64_t frameCount_ = 0;
    bool physicsActive_ = false;
};

}  // namespace onora
