#pragma once
#include "core/engine_cfg.h"
#include "ecs/plugin.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "plugins/camera_plugin.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"

#include <filesystem>
#include <print>
#include <stdexcept>
#include <string>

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

        HotReloadContext ctx{
            .bufferManager = &renderer->getBufferManager(),
            .texManager = &renderer->getTextureManager(),
            .matManager = &renderer->getMaterialManager(),
            .device = renderer->getDevice(),
            .queue = renderer->getGraphicsQueue(),
            .pool = renderer->getCommandPool(),
        };
        sceneManager->enableHotReload(m_scenePath, ctx);

        schedule.addSystem(Stage::PreUpdate, [path = m_scenePath](entt::registry& reg) -> void {
            auto* sm = reg.ctx().get<SceneManager*>();
            if (sm->consumeHotReload()) {
                auto* ren = reg.ctx().get<Renderer*>();
                vkDeviceWaitIdle(ren->getDevice());
                ren->clearMaterialDescriptorSets();
                ren->getMaterialManager().clear();
                ren->getTextureManager().clearNonDefaults();
                VkCommandBuffer c = ren->beginSingleTimeCommands();
                sm->switchScene(path, ren->getBufferManager(), ren->getTextureManager(), ren->getMaterialManager(), c);
                ren->endSingleTimeCommands(c);
                ren->getTextureManager().freePendingStaging();
                ensureActiveCamera(reg, false);
                ren->getMaterialManager().uploadToGpu();
                ren->updateMaterialSsboDescriptor();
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
