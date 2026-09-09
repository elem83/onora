#pragma once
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
    auto loadAsync(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                   MaterialManager& matManager, VkCommandBuffer cmd) -> std::future<bool>;
    auto switchScene(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                     MaterialManager& matManager, VkCommandBuffer cmd) -> bool;
    auto clear(BufferManager& bufferManager) -> void;
    auto destroy(BufferManager& bufferManager) -> void;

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

   private:
    auto createEntityRecursive(const EntityDesc& desc, entt::entity parent, BufferManager& bufferManager,
                               TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd)
        -> entt::entity;
    auto applyTransformDesc(entt::entity e, const TransformDesc& td) -> void;
    auto createPrimitiveMesh(const MeshDesc& md, BufferManager& bufferManager, MaterialManager& matManager,
                             TextureManager& texManager, VkCommandBuffer cmd) -> int;

    entt::registry m_registry;
    entt::registry* m_externalRegistry{nullptr};
    std::vector<MeshData> m_meshes;
    std::vector<RenderObject> m_renderObjects;
    std::string m_loadedPath;
    EnvironmentDesc m_environment;
    bool m_hasEnvironment{false};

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
