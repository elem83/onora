#pragma once
#include "core/engine_cfg.h"
#include "ecs/plugin.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "physics/physics.h"
#include "plugins/camera_plugin.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"
#include "windowing/window.h"

#include <filesystem>
#include <print>
#include <stdexcept>
#include <string>

inline auto reloadActiveSky(entt::registry& reg, const std::string& sky) -> void {
    auto* ren = reg.ctx().get<Renderer*>();
    auto* window = reg.ctx().get<Window*>();
    VkCommandBuffer cmd = ren->beginSingleTimeCommands();
    auto envTexOpt = ren->getTextureManager().loadFromHDR(sky, cmd);
    if (envTexOpt) {
        ren->getIblManager().precompute(cmd, *envTexOpt, ren->getTextureManager(), ren->getCommandPool(),
                                        ren->getGraphicsQueue(), [&]() -> void { window->pollEvents(); });
    } else {
        std::println(stderr, "warning: failed to load {}, IBL disabled", sky);
    }
    ren->endSingleTimeCommands(cmd);
    ren->getTextureManager().freePendingStaging();
    ren->updateIBLDescriptors();
    ren->updateSkyboxDescriptor();
}

class ScenePlugin : public Plugin {
   public:
    explicit ScenePlugin(std::string scenePath) : m_scenePath(std::move(scenePath)) {}

    void build(World& world, Schedule& schedule) override {
        std::filesystem::path resolved = m_scenePath;
        if (!std::filesystem::exists(resolved)) {
            if (std::filesystem::exists(onora::EngineCfg::resourcesPath / m_scenePath)) {
                resolved = onora::EngineCfg::resourcesPath / m_scenePath;
            } else if (m_scenePath.starts_with("assets/")) {
                auto sub = m_scenePath.substr(7);
                if (std::filesystem::exists(onora::EngineCfg::resourcesPath / sub)) {
                    resolved = onora::EngineCfg::resourcesPath / sub;
                }
            }
        }
        if (!std::filesystem::exists(resolved)) {
            throw std::runtime_error("ScenePlugin: could not find scene file: " + m_scenePath);
        }
        m_scenePath = std::filesystem::weakly_canonical(resolved).string();

        auto* renderer = world.registry.ctx().get<Renderer*>();
        auto* sceneManager = world.registry.ctx().get<SceneManager*>();
        sceneManager->setRegistry(world.registry);
        VkCommandBuffer cmd = renderer->beginSingleTimeCommands();
        bool ok = sceneManager->load(m_scenePath, renderer->getBufferManager(), renderer->getTextureManager(),
                                     renderer->getMaterialManager(), cmd);
        renderer->endSingleTimeCommands(cmd);
        renderer->getTextureManager().freePendingStaging();
        if (!ok) {
            throw std::runtime_error("ScenePlugin: failed to load scene: " + m_scenePath);
        }

        ensureActiveCamera(world.registry, false);
        if (!world.registry.ctx().contains<SceneRequestQueue>()) {
            world.registry.ctx().emplace<SceneRequestQueue>();
        }
        if (!world.registry.ctx().contains<SceneEvent>()) {
            world.registry.ctx().emplace<SceneEvent>();
        }

        HotReloadContext ctx{
            .bufferManager = &renderer->getBufferManager(),
            .texManager = &renderer->getTextureManager(),
            .matManager = &renderer->getMaterialManager(),
            .device = renderer->getDevice(),
            .queue = renderer->getGraphicsQueue(),
            .pool = renderer->getCommandPool(),
        };
        sceneManager->enableHotReload(m_scenePath, ctx);

        schedule.addSystem(Stage::PreUpdate, [&schedule](entt::registry& reg) -> void {
            if (!reg.ctx().contains<SceneRequestQueue>()) {
                return;
            }
            auto& queue = reg.ctx().get<SceneRequestQueue>();
            if (queue.pending.empty()) {
                return;
            }
            auto* sm = reg.ctx().get<SceneManager*>();
            auto* ren = reg.ctx().get<Renderer*>();
            if (!reg.ctx().contains<SceneEvent>()) {
                reg.ctx().emplace<SceneEvent>();
            }
            auto& event = reg.ctx().get<SceneEvent>();
            vkDeviceWaitIdle(ren->getDevice());
            for (auto& req : queue.pending) {
                if (!req.additive) {
                    auto& physicsPtr = reg.ctx().get<PhysicsWorld*>();
                    if (physicsPtr != nullptr) {
                        sm->clear(physicsPtr, ren->getBufferManager(), true);
                    } else {
                        sm->clear(ren->getBufferManager());
                    }
                }
                VkCommandBuffer c = ren->beginSingleTimeCommands();
                SceneHandle handle = sm->loadAdditive(req.path, ren->getBufferManager(), ren->getTextureManager(),
                                                      ren->getMaterialManager(), c, req.makeActive, req.simulate);
                ren->endSingleTimeCommands(c);
                ren->getTextureManager().freePendingStaging();
                event = SceneEvent{SceneEvent::Type::Loaded, handle};
                if (handle != INVALID_SCENE && req.makeActive) {
                    if (auto sky = sm->setActiveScene(handle); sky) {
                        reloadActiveSky(reg, *sky);
                    }
                    event = SceneEvent{SceneEvent::Type::ActiveChanged, handle};
                }
            }
            queue.pending.clear();
            ensureActiveCamera(reg, false);
            schedule.runStage(reg, Stage::Startup);
            ren->getMaterialManager().uploadToGpu();
            ren->updateMaterialSsboDescriptor();
            ren->updateInstanceDescriptors();
            for (uint32_t i = 0; i < ren->getMaterialManager().getMaterialCount(); i++) {
                ren->createMaterialDescriptorSet(i);
            }
        });

        schedule.addSystem(Stage::PreUpdate, [path = m_scenePath, &schedule](entt::registry& reg) -> void {
            auto* sm = reg.ctx().get<SceneManager*>();
            if (sm->consumeHotReload()) {
                auto* ren = reg.ctx().get<Renderer*>();
                auto& physicsPtr = reg.ctx().get<PhysicsWorld*>();
                if (physicsPtr != nullptr) {
                    sm->clearAll(physicsPtr, ren->getBufferManager());
                } else {
                    sm->clearAll(ren->getBufferManager());
                }
                VkCommandBuffer c = ren->beginSingleTimeCommands();
                sm->load(path, ren->getBufferManager(), ren->getTextureManager(), ren->getMaterialManager(), c);
                ren->endSingleTimeCommands(c);
                ren->getTextureManager().freePendingStaging();
                ensureActiveCamera(reg, false);
                schedule.runStage(reg, Stage::Startup);
                ren->getMaterialManager().uploadToGpu();
                ren->updateMaterialSsboDescriptor();
                ren->updateInstanceDescriptors();
                for (uint32_t i = 0; i < ren->getMaterialManager().getMaterialCount(); i++) {
                    ren->createMaterialDescriptorSet(i);
                }
                std::println("Onora: hot reloaded (smooth) {}", path);
            }
        });
    }

   private:
    std::string m_scenePath;
};
