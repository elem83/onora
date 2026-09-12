#pragma once
#include <cstdint>

#include "core/components/all.h"
#include "renderer/buffer_manager.h"
#include "renderer/material_manager.h"
#include "renderer/mesh_loader.h"
#include "renderer/texture_manager.h"
#include "scene/scene_file.h"

#include <atomic>
#include <entt/entt.hpp>
#include <future>
#include <glm/mat4x4.hpp>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <vulkan/vulkan.h>

struct RenderObject {
    MeshPrimitive* mesh = nullptr;
    glm::mat4 transform{1.0f};
    uint32_t material{0};
    uint64_t sortKey{0};
};

struct HotReloadContext {
    BufferManager* bufferManager{nullptr};
    TextureManager* texManager{nullptr};
    MaterialManager* matManager{nullptr};
    VkDevice device{VK_NULL_HANDLE};
    VkQueue queue{VK_NULL_HANDLE};
    VkCommandPool pool{VK_NULL_HANDLE};
};

class PhysicsWorld;

using SceneHandle = uint32_t;
inline constexpr SceneHandle INVALID_SCENE = 0;

struct BelongsToScene {
    SceneHandle scene{INVALID_SCENE};
};

struct PortalComponent {
    std::string targetScene;
    std::string targetSpawn;
    bool makeActive{true};
    bool additive{false};
};

struct SceneLoadRequest {
    std::string path;
    bool additive{true};
    bool makeActive{true};
    bool simulate{true};
};

struct SceneRequestQueue {
    std::vector<SceneLoadRequest> pending;
};

struct SceneEvent {
    enum class Type : uint8_t { None = 0, Loaded, Unloaded, ActiveChanged };
    Type type{Type::None};
    SceneHandle scene{INVALID_SCENE};
};

struct ActiveScene {
    SceneHandle handle{INVALID_SCENE};
};

struct SceneSnapshot {
    std::string path;
    SceneFile file;
    bool simulate{true};
};

struct SceneInfo {
    SceneHandle handle{INVALID_SCENE};
    std::string path;
    std::string name;
    bool loaded{false};
    bool simulate{true};
    size_t meshBase{0};
    size_t meshCount{0};
    EnvironmentDesc environment;
    bool hasEnvironment{false};
    std::optional<std::array<float, 3>> gravity;
};

class SceneManager {
   public:
    SceneManager();
    ~SceneManager();

    SceneManager(const SceneManager&) = delete;
    auto operator=(const SceneManager&) -> SceneManager& = delete;

    auto setRegistry(entt::registry& reg) -> void {
        m_externalRegistry = &reg;
    }
    [[nodiscard]] auto registry() -> entt::registry& {
        return m_externalRegistry ? *m_externalRegistry : m_registry;
    }
    [[nodiscard]] auto registry() const -> const entt::registry& {
        return m_externalRegistry ? *m_externalRegistry : m_registry;
    }

    auto load(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
              MaterialManager& matManager, VkCommandBuffer cmd) -> bool;
    auto loadFromData(const SceneFile& file, const std::string& path, BufferManager& bufferManager,
                      TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd) -> bool;
    [[deprecated("Unsafe: touches registry + GPU from worker thread. Parse JSON async instead.")]] auto loadAsync(
        const std::string& path, BufferManager& bufferManager, TextureManager& texManager, MaterialManager& matManager,
        VkCommandBuffer cmd) -> std::future<bool>;
    auto switchScene(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                     MaterialManager& matManager, VkCommandBuffer cmd) -> bool;
    auto switchScene(const std::string& path, PhysicsWorld& physics, BufferManager& bufferManager,
                     TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd) -> bool;
    auto loadAdditive(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                      MaterialManager& matManager, VkCommandBuffer cmd, bool makeActive = true, bool simulate = true)
        -> SceneHandle;
    auto unloadScene(SceneHandle handle, PhysicsWorld* physics, BufferManager& bufferManager) -> bool;
    auto setActiveScene(SceneHandle handle) -> std::optional<std::string>;
    [[nodiscard]] auto activeScene() const -> SceneHandle;
    [[nodiscard]] auto sceneSimulates(SceneHandle handle) const -> bool;
    auto setSceneSimulate(SceneHandle handle, bool simulate) -> void;
    [[nodiscard]] auto findSceneByPath(const std::string& path) const -> SceneHandle;
    [[nodiscard]] auto getSceneInfo(SceneHandle handle) const -> const SceneInfo*;
    [[nodiscard]] auto loadedSceneCount() const -> size_t;
    auto clear(BufferManager& bufferManager) -> void;
    auto clear(PhysicsWorld& physics, BufferManager& bufferManager) -> void;
    auto clear(PhysicsWorld* physics, BufferManager& bufferManager, bool preservePersistent) -> void;
    auto clearAll(BufferManager& bufferManager) -> void;
    auto clearAll(PhysicsWorld* physics, BufferManager& bufferManager) -> void;
    auto destroy(BufferManager& bufferManager) -> void;

    auto destroyEntity(entt::entity e, PhysicsWorld* physics = nullptr) -> void;
    auto invalidatePhysicsHandles() -> void;

    [[nodiscard]] auto serialize(const MaterialManager* matManager = nullptr) const -> SceneFile;
    [[nodiscard]] auto serializeScene(SceneHandle handle, const MaterialManager* matManager = nullptr) const
        -> SceneFile;
    [[nodiscard]] auto serializeAllScenes(const MaterialManager* matManager = nullptr) const
        -> std::vector<SceneSnapshot>;
    auto save(const std::string& path, const MaterialManager* matManager = nullptr) const -> bool;

    [[nodiscard]] auto findById(uint64_t id) const -> entt::entity;
    [[nodiscard]] auto findByName(const std::string& name) const -> entt::entity;
    [[nodiscard]] auto findByTag(const std::string& tag) const -> entt::entity;
    [[nodiscard]] auto findAllByTag(const std::string& tag) const -> std::vector<entt::entity>;
    [[nodiscard]] auto getId(entt::entity e) const -> std::optional<uint64_t>;

    auto updateWorldTransforms() -> void;
    auto buildRenderObjects(const MaterialManager* matManager) -> const std::vector<RenderObject>&;

    auto enableHotReload(const std::string& path, const HotReloadContext& ctx) -> void;
    auto enableHotReload(const std::string& path, BufferManager* bufferManager, TextureManager* texManager,
                         MaterialManager* matManager, VkDevice device, VkQueue queue, VkCommandPool pool) -> void;
    auto disableHotReload() -> void;
    auto pollHotReload() -> void;
    auto consumeHotReload() -> bool;

    auto instantiatePrefab(const std::string& glbPath, const glm::mat4& transform, BufferManager& bufferManager,
                           TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd)
        -> std::vector<entt::entity>;
    auto instantiateScene(const std::string& scenePath, BufferManager& bufferManager, TextureManager& texManager,
                          MaterialManager& matManager, VkCommandBuffer cmd) -> entt::entity;

    auto addMesh(MeshData&& mesh) -> uint32_t;
    [[nodiscard]] auto getMeshes() const -> const std::vector<MeshData>& {
        return m_meshes;
    }
    [[nodiscard]] auto getRenderObjects() const -> const std::vector<RenderObject>& {
        return m_renderObjects;
    }
    [[nodiscard]] auto getLoadedPath() const -> const std::string& {
        return m_loadedPath;
    }
    [[nodiscard]] auto getEnvironment() const -> const EnvironmentDesc& {
        return m_environment;
    }
    [[nodiscard]] auto hasEnvironment() const -> bool {
        return m_hasEnvironment;
    }
    auto requestSceneLoad(const std::string& path, bool additive = true, bool makeActive = true, bool simulate = true)
        -> void;
    [[nodiscard]] auto sceneSimulatesEntity(entt::entity e) const -> bool;
    [[nodiscard]] auto generateId() -> uint64_t;

   private:
    struct PendingJoint {
        entt::entity e{entt::null};
        std::optional<uint64_t> id;
        std::optional<std::string> name;
    };

    auto createEntityRecursive(const EntityDesc& desc, entt::entity parent, BufferManager& bufferManager,
                               TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd,
                               SceneHandle scene = INVALID_SCENE) -> entt::entity;
    auto resolvePendingJoints() -> void;
    auto applyTransformDesc(entt::entity e, const TransformDesc& td) -> void;
    auto createPrimitiveMesh(const MeshDesc& md, BufferManager& bufferManager, MaterialManager& matManager,
                             TextureManager& texManager, VkCommandBuffer cmd) -> int;
    auto serializeEntity(entt::entity e, const MaterialManager* matManager) const -> EntityDesc;
    auto loadFromDataImpl(const SceneFile& file, const std::string& path, BufferManager& bufferManager,
                          TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd, bool additive,
                          bool makeActive, bool simulate) -> SceneHandle;
    auto resolveSkyPath(const std::string& sky) const -> std::string;
    auto allocMeshSlot() -> uint32_t;
    auto pruneDeadHierarchyLinks() -> void;
    auto applySceneEnvironment(const SceneInfo& info) -> void;

    entt::registry m_registry;
    entt::registry* m_externalRegistry{nullptr};
    std::vector<MeshData> m_meshes;
    std::vector<SceneHandle> m_meshOwners;
    std::vector<RenderObject> m_renderObjects;
    std::string m_loadedPath;
    EnvironmentDesc m_environment;
    bool m_hasEnvironment{false};
    std::vector<PendingJoint> m_pendingJoints;
    uint64_t m_lastIssuedId{0};
    std::vector<SceneInfo> m_scenes;
    SceneHandle m_activeScene{INVALID_SCENE};
    SceneHandle m_nextHandle{1};
    std::vector<uint32_t> m_freeMeshes;

    std::atomic<bool> m_hotReloadEnabled{false};
    std::thread m_hotReloadThread;
    std::atomic<bool> m_hotReloadDirty{false};
    std::string m_hotReloadPath;
    BufferManager* m_hotReloadBufferManager{nullptr};
    TextureManager* m_hotReloadTexManager{nullptr};
    MaterialManager* m_hotReloadMatManager{nullptr};
    VkDevice m_hotReloadDevice{VK_NULL_HANDLE};
    VkQueue m_hotReloadQueue{VK_NULL_HANDLE};
    VkCommandPool m_hotReloadPool{VK_NULL_HANDLE};
    std::filesystem::file_time_type m_lastWriteTime{};
};
