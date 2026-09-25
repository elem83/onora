#pragma once
#include "core/components/all.h"
#include "core/engine_cfg.h"
#include "ecs/plugin.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "renderer/light.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"
#include "windowing/window.h"

#include <algorithm>
#include <filesystem>
#include <numbers>
#include <print>
#include <vector>

class RenderPlugin : public Plugin {
   public:
    void build(World& world, Schedule& schedule) override {
        (void)world;
        schedule.addSystem(Stage::Startup, [](entt::registry& reg) -> void {
            auto* renderer = reg.ctx().get<Renderer*>();
            auto* sceneManager = reg.ctx().get<SceneManager*>();
            auto* window = reg.ctx().get<Window*>();

            renderer->getMaterialManager().uploadToGpu();
            renderer->updateMaterialSsboDescriptor();
            renderer->updateInstanceDescriptors();
            for (uint32_t i = 0; i < renderer->getMaterialManager().getMaterialCount(); i++) {
                renderer->createMaterialDescriptorSet(i);
            }

            VkCommandBuffer cmd = renderer->beginSingleTimeCommands();
            std::string sky = (onora::EngineCfg::resourcesPath / "sky.hdr").string();
            if (sceneManager->hasEnvironment() && sceneManager->getEnvironment().skyHdr) {
                const auto& envSky = *sceneManager->getEnvironment().skyHdr;
                if (std::filesystem::exists(envSky)) {
                    sky = envSky;
                } else if (std::filesystem::exists(onora::EngineCfg::resourcesPath / envSky)) {
                    sky = (onora::EngineCfg::resourcesPath / envSky).string();
                }
            }
            auto envTexOpt = renderer->getTextureManager().loadFromHDR(sky, cmd);
            if (envTexOpt) {
                renderer->getIblManager().precompute(cmd, *envTexOpt, renderer->getTextureManager(),
                                                     renderer->getCommandPool(), renderer->getGraphicsQueue(),
                                                     [&]() -> void { window->pollEvents(); });
            } else {
                std::println(stderr, "warning: failed to load {}, IBL disabled", sky);
            }
            renderer->endSingleTimeCommands(cmd);
            renderer->getTextureManager().freePendingStaging();
            renderer->updateIBLDescriptors();
            renderer->updateSkyboxDescriptor();
        });

        schedule.addSystem(Stage::Render, [](entt::registry& reg) -> void {
            auto& ld = reg.ctx().get<LightData>();
            ld = LightData{};
            ld.ambientAndIntensity = glm::vec4(0.03f, 0.03f, 0.03f, 1.0f);
            std::vector<std::pair<LightComponent, glm::vec3>> lights;
            lights.reserve(16);
            for (auto e : reg.view<LightComponent>()) {
                auto l = reg.get<LightComponent>(e);
                glm::vec3 pos{0.0f};
                if (reg.all_of<TransformComponent>(e)) {
                    pos = reg.get<TransformComponent>(e).position;
                }
                lights.emplace_back(l, pos);
            }
            auto* sceneManager = reg.ctx().contains<SceneManager*>() ? reg.ctx().get<SceneManager*>() : nullptr;
            if (!lights.empty()) {
                std::ranges::stable_sort(lights, [](auto& a, auto& b) -> bool {
                    return a.first.type == LightComponent::Type::DIRECTIONAL &&
                           b.first.type != LightComponent::Type::DIRECTIONAL;
                });
                ld.lightCount = std::min<uint32_t>(static_cast<uint32_t>(lights.size()), 16u);
                for (uint32_t i = 0; i < ld.lightCount; i++) {
                    auto& [l, pos] = lights[i];
                    if (l.type == LightComponent::Type::DIRECTIONAL) {
                        glm::vec3 dir = glm::normalize(l.direction);
                        ld.lights[i].positionAndType = glm::vec4(dir, 0.0f);
                        ld.lights[i].colorAndIntensity = glm::vec4(l.color, l.intensity);
                        ld.lights[i].directionAndRange = glm::vec4(dir, 0.0f);
                    } else {
                        ld.lights[i].positionAndType = glm::vec4(pos, 1.0f);
                        ld.lights[i].colorAndIntensity = glm::vec4(l.color, l.intensity);
                        ld.lights[i].directionAndRange = glm::vec4(glm::normalize(l.direction), l.range);
                    }
                }
                if (sceneManager && sceneManager->hasEnvironment() && sceneManager->getEnvironment().ambient) {
                    auto amb = *sceneManager->getEnvironment().ambient;
                    float intens = sceneManager->getEnvironment().ambientIntensity.value_or(1.0f);
                    ld.ambientAndIntensity = glm::vec4(amb[0] * intens, amb[1] * intens, amb[2] * intens, 1.0f);
                }
            } else {
                ld.lightCount = 2;
                ld.lights[0].positionAndType =
                    glm::vec4(-std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>,
                              -std::numbers::inv_sqrt3_v<float>, 0.0f);
                ld.lights[0].colorAndIntensity = glm::vec4(1.0f, 1.0f, 1.0f, 3.0f);
                ld.lights[0].directionAndRange =
                    glm::vec4(-std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>,
                              -std::numbers::inv_sqrt3_v<float>, 0.0f);
                ld.lights[1].positionAndType = glm::vec4(-2.0f, 2.0f, 2.0f, 1.0f);
                ld.lights[1].colorAndIntensity = glm::vec4(1.0f, 0.8f, 0.6f, 5.0f);
                ld.lights[1].directionAndRange = glm::vec4(0.0f, -1.0f, 0.0f, 20.0f);
            }
        });
    }
};
