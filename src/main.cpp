#include <csignal>
#include <cstdlib>

#include <atomic>
#include <glm/glm.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include "ecs/camera_system.h"
#include "ecs/resources.h"
#include "ecs/schedule.h"
#include "ecs/systems.h"
#include "ecs/transform_system.h"
#include "ecs/world.h"
#include "game/falling_cubes_game.h"
#include "game/game_logic.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "renderer/light.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"
#include "windowing/window.h"

#include <GLFW/glfw3.h>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <memory>
#include <numbers>
#include <print>
#include <string>
#include <vector>

namespace {
std::atomic<bool> gRunning{true};
}

struct NullGame final : IGameLogic {
    void onInit(SceneManager&, Renderer&, PhysicsWorld&, entt::entity) override {}
    void onUpdate(float, InputSystem&, const KeybindManager&, SceneManager&, PhysicsWorld&, entt::entity,
                  bool) override {}
};

auto main(int argc, char** argv) -> int {
    std::string scenePath = "assets/scenes/sponza.scene.json";
    bool isPhysics = false;
    if (argc > 1) {
        std::string arg = argv[1];
        if (arg.ends_with(".json"))
            scenePath = arg;
        else if (arg == "2" || arg == "physics" || arg == "cubes") {
            scenePath = "assets/scenes/physics_cubes.scene.json";
            isPhysics = true;
        } else if (arg == "1" || arg == "sponza")
            scenePath = "assets/scenes/sponza.scene.json";
        else {
            char* end = nullptr;
            long v = std::strtol(arg.c_str(), &end, 10);
            if (end != arg.c_str() && v == 2) {
                scenePath = "assets/scenes/physics_cubes.scene.json";
                isPhysics = true;
            }
        }
    }
    if (scenePath.find("physics") != std::string::npos)
        isPhysics = true;
    struct SigAct {
        SigAct() {
            struct sigaction sa{};
            sa.sa_handler = [](int) { gRunning.store(false); };
            sigemptyset(&sa.sa_mask);
            sa.sa_flags = 0;
            sigaction(SIGINT, &sa, nullptr);
            sigaction(SIGTERM, &sa, nullptr);
        }
    };
    static SigAct s_sigAct;
    InputSystem input;
    KeybindManager keybinds;
    keybinds.load("assets/config/keybinds.json");
    Window window;
    if (!window.initialize(1280, 720, "Onora Engine")) {
        std::println(stderr, "Failed to initialize window");
        return 1;
    }
    window.setInputSystem(&input);
    while (gRunning.load()) {
        bool needRestart = false;
        std::println("Onora Engine v{} [scene={}]", VERSION, scenePath);
        Renderer renderer;
        if (!renderer.initialize(window.getNativeHandle())) {
            std::println(stderr, "Failed to initialize renderer");
            return 1;
        }
        PhysicsWorld physics;
        JPH::BodyID camBody;
        if (isPhysics && !physics.init()) {
            std::println(stderr, "Failed to init physics");
            renderer.shutdown();
            return 1;
        }
        SceneManager sceneManager;
        {
            VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
            bool ok = sceneManager.load(scenePath, renderer.getBufferManager(), renderer.getTextureManager(),
                                        renderer.getMaterialManager(), cmd);
            renderer.endSingleTimeCommands(cmd);
            renderer.getTextureManager().freePendingStaging();
            if (!ok) {
                std::println(stderr, "Failed to load scene {}", scenePath);
                renderer.shutdown();
                return 1;
            }
        }
        auto& registry = sceneManager.getRegistry();
        registry.ctx().emplace<InputSystem*>(&input);
        registry.ctx().emplace<KeybindManager*>(&keybinds);
        registry.ctx().emplace<Time>(Time{0.0f});
        registry.ctx().emplace<MouseCaptured>(MouseCaptured{true});
        entt::entity camEntity = ensureActiveCamera(registry, isPhysics);
        if (isPhysics) {
            auto& tr = registry.get<TransformComponent>(camEntity);
            camBody = physics.createSphere(0.4f, tr.position, true);
            if (!registry.all_of<PhysicsBodyComponent>(camEntity))
                registry.emplace<PhysicsBodyComponent>(camEntity);
            auto& pb = registry.get<PhysicsBodyComponent>(camEntity);
            pb.bodyId = camBody.GetIndexAndSequenceNumber();
            pb.isValid = true;
            if (!registry.all_of<RigidbodyComponent>(camEntity)) {
                RigidbodyComponent rb;
                rb.shape = RigidbodyComponent::Shape::Sphere;
                rb.radius = 0.4f;
                rb.isKinematic = true;
                rb.isStatic = false;
                registry.emplace<RigidbodyComponent>(camEntity, rb);
            }
        }
        std::unique_ptr<IGameLogic> game;
        if (isPhysics)
            game = std::make_unique<FallingCubesGame>();
        else
            game = std::make_unique<NullGame>();
        game->onInit(sceneManager, renderer, physics, camEntity);
        renderer.getMaterialManager().uploadToGpu();
        renderer.updateMaterialSsboDescriptor();
        for (uint32_t i = 0; i < renderer.getMaterialManager().getMaterialCount(); i++)
            renderer.createMaterialDescriptorSet(i);
        {
            VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
            std::string sky = "assets/sky.hdr";
            if (sceneManager.hasEnvironment() && sceneManager.getEnvironment().skyHdr)
                sky = *sceneManager.getEnvironment().skyHdr;
            auto envTexOpt = renderer.getTextureManager().loadFromHDR(sky, cmd);
            if (envTexOpt) {
                renderer.getIblManager().precompute(cmd, *envTexOpt, renderer.getTextureManager(),
                                                    renderer.getCommandPool(), renderer.getGraphicsQueue(),
                                                    [&]() { window.pollEvents(); });
            } else
                std::println(stderr, "warning: failed to load {}, IBL disabled", sky);
            renderer.endSingleTimeCommands(cmd);
            renderer.getTextureManager().freePendingStaging();
        }
        renderer.updateIBLDescriptors();
        renderer.updateSkyboxDescriptor();
        auto buildLightData = [&](entt::registry& reg) -> LightData {
            LightData ld{};
            ld.ambientAndIntensity = glm::vec4(0.03f, 0.03f, 0.03f, 1.0f);
            std::vector<std::pair<LightComponent, glm::vec3>> lights;
            lights.reserve(16);
            for (auto e : reg.view<LightComponent>()) {
                auto l = reg.get<LightComponent>(e);
                glm::vec3 pos{0.0f};
                if (reg.all_of<TransformComponent>(e))
                    pos = reg.get<TransformComponent>(e).position;
                lights.emplace_back(l, pos);
            }
            if (!lights.empty()) {
                ld.lightCount = std::min<uint32_t>(static_cast<uint32_t>(lights.size()), 16u);
                for (uint32_t i = 0; i < ld.lightCount; i++) {
                    auto& [l, pos] = lights[i];
                    if (l.type == LightComponent::Type::Directional) {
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
                if (sceneManager.hasEnvironment() && sceneManager.getEnvironment().ambient) {
                    auto amb = *sceneManager.getEnvironment().ambient;
                    float intens = sceneManager.getEnvironment().ambientIntensity.value_or(1.0f);
                    ld.ambientAndIntensity = glm::vec4(amb[0] * intens, amb[1] * intens, amb[2] * intens, 1.0f);
                }
            } else {
                ld.lightCount = 2;
                ld.lights[0].positionAndType =
                    glm::vec4(std::numbers::inv_sqrt3_v<float>, std::numbers::inv_sqrt3_v<float>,
                              std::numbers::inv_sqrt3_v<float>, 0.0f);
                ld.lights[0].colorAndIntensity = glm::vec4(1.0f, 1.0f, 1.0f, 3.0f);
                ld.lights[0].directionAndRange =
                    glm::vec4(-std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>,
                              -std::numbers::inv_sqrt3_v<float>, 0.0f);
                if (isPhysics) {
                    ld.lights[1].positionAndType = glm::vec4(-2.0f, 4.0f, 2.0f, 1.0f);
                    ld.lights[1].colorAndIntensity = glm::vec4(1.0f, 0.8f, 0.6f, 8.0f);
                    ld.lights[1].directionAndRange = glm::vec4(0.0f, -1.0f, 0.0f, 25.0f);
                } else {
                    ld.lights[1].positionAndType = glm::vec4(-2.0f, 2.0f, 2.0f, 1.0f);
                    ld.lights[1].colorAndIntensity = glm::vec4(1.0f, 0.8f, 0.6f, 5.0f);
                    ld.lights[1].directionAndRange = glm::vec4(0.0f, -1.0f, 0.0f, 20.0f);
                }
            }
            return ld;
        };
        LightData lightData = buildLightData(registry);
        sceneManager.enableHotReload(scenePath, &renderer.getBufferManager(), &renderer.getTextureManager(),
                                     &renderer.getMaterialManager(), renderer.getDevice(), renderer.getGraphicsQueue(),
                                     renderer.getCommandPool());
        Schedule schedule;
        schedule.addSystem(cameraControlSystem);
        schedule.addSystem(cameraShakeSystem);
        game->registerSystems(schedule);
        double lastTime = glfwGetTime();
        bool firstFrame = true;
        bool mouseCapturedFlag = true;
        glfwSetInputMode(window.getNativeHandle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        if (glfwRawMouseMotionSupported())
            glfwSetInputMode(window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
        while (!window.shouldClose() && gRunning.load() && !needRestart) {
            {
                CpuScopeTimer timer(renderer.getProfiler().cpuInputPoll);
                window.pollEvents();
                input.update();
                keybinds.checkHotReload();
            }
            if (sceneManager.consumeHotReload()) {
                game->onShutdown(sceneManager, physics);
                vkDeviceWaitIdle(renderer.getDevice());
                physics.clearBodies();
                renderer.clearMaterialDescriptorSets();
                renderer.getMaterialManager().clear();
                renderer.getTextureManager().clearNonDefaults();
                VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
                sceneManager.switchScene(scenePath, renderer.getBufferManager(), renderer.getTextureManager(),
                                         renderer.getMaterialManager(), cmd);
                renderer.endSingleTimeCommands(cmd);
                renderer.getTextureManager().freePendingStaging();
                camEntity = ensureActiveCamera(registry, isPhysics);
                if (isPhysics) {
                    auto& tr = registry.get<TransformComponent>(camEntity);
                    camBody = physics.createSphere(0.4f, tr.position, true);
                    if (!registry.all_of<PhysicsBodyComponent>(camEntity))
                        registry.emplace<PhysicsBodyComponent>(camEntity);
                    auto& pb = registry.get<PhysicsBodyComponent>(camEntity);
                    pb.bodyId = camBody.GetIndexAndSequenceNumber();
                    pb.isValid = true;
                }
                game->onInit(sceneManager, renderer, physics, camEntity);
                renderer.getMaterialManager().uploadToGpu();
                renderer.updateMaterialSsboDescriptor();
                for (uint32_t i = 0; i < renderer.getMaterialManager().getMaterialCount(); i++)
                    renderer.createMaterialDescriptorSet(i);
                lightData = buildLightData(registry);
                std::println("Onora: hot reloaded (smooth) {}", scenePath);
                lastTime = glfwGetTime();
                firstFrame = true;
                continue;
            }
            if (keybinds.toggleMouseJust(input)) {
                mouseCapturedFlag = !mouseCapturedFlag;
                glfwSetInputMode(window.getNativeHandle(), GLFW_CURSOR,
                                 mouseCapturedFlag ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
                if (glfwRawMouseMotionSupported())
                    glfwSetInputMode(window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION,
                                     mouseCapturedFlag ? GLFW_TRUE : GLFW_FALSE);
                std::println("Onora: mouse {}", mouseCapturedFlag ? "captured" : "released");
            }
            if (keybinds.exitJust(input))
                break;
            if (keybinds.reloadJust(input)) {
                needRestart = true;
                break;
            }
            double currentTime = glfwGetTime();
            auto deltaTime = static_cast<float>(currentTime - lastTime);
            lastTime = currentTime;
            if (firstFrame) {
                deltaTime = 0.0f;
                firstFrame = false;
            }
            if (isPhysics)
                deltaTime = std::min(deltaTime, 1.0f / 30.0f);
            {
                CpuScopeTimer timer(renderer.getProfiler().cpuCameraUpdate);
                registry.ctx().get<Time>().dt = deltaTime;
                registry.ctx().get<MouseCaptured>().captured = mouseCapturedFlag;
                schedule.run(registry);
            }
            game->onUpdate(deltaTime, input, keybinds, sceneManager, physics, camEntity, mouseCapturedFlag);
            if (isPhysics && registry.valid(camEntity) && registry.all_of<TransformComponent>(camEntity)) {
                auto& tr = registry.get<TransformComponent>(camEntity);
                physics.moveKinematic(camBody, tr.position, tr.rotation);
                physics.update(deltaTime);
            } else if (isPhysics) {
                physics.update(deltaTime);
            }
            float aspect = static_cast<float>(renderer.getSwapchainExtent().width) /
                           static_cast<float>(renderer.getSwapchainExtent().height);
            CameraData cameraUBO{};
            {
                entt::entity active = camEntity;
                if (active == entt::null || !registry.valid(active))
                    active = getActiveCamera(registry);
                if (active != entt::null && registry.all_of<TransformComponent>(active)) {
                    auto& tr = registry.get<TransformComponent>(active);
                    auto* ctrl =
                        registry.all_of<CameraController>(active) ? &registry.get<CameraController>(active) : nullptr;
                    auto* cam =
                        registry.all_of<CameraComponent>(active) ? &registry.get<CameraComponent>(active) : nullptr;
                    if (ctrl)
                        cameraUBO.view = getCameraView(tr, *ctrl);
                    else
                        cameraUBO.view =
                            glm::lookAt(tr.position, tr.position + glm::vec3(0, 0, -1), glm::vec3(0, 1, 0));
                    if (cam)
                        cameraUBO.projection = getCameraProjection(*cam, aspect);
                    else {
                        auto proj = glm::perspective(glm::radians(60.0f), aspect, 0.1f, 100.0f);
                        proj[1][1] *= -1.0f;
                        cameraUBO.projection = proj;
                    }
                    cameraUBO.position = glm::vec4(tr.position, 1.0f);
                } else {
                    cameraUBO.view = glm::mat4(1.0f);
                    cameraUBO.projection = glm::perspective(glm::radians(60.0f), aspect, 0.1f, 100.0f);
                    cameraUBO.projection[1][1] *= -1.0f;
                    cameraUBO.position = glm::vec4(0, 0, 3, 1);
                }
            }
            auto& renderObjects = sceneManager.buildRenderObjects(&renderer.getMaterialManager());
            renderer.drawFrame(window.getNativeHandle(), renderObjects, cameraUBO, lightData);
        }
        sceneManager.disableHotReload();
        vkDeviceWaitIdle(renderer.getDevice());
        if (needRestart)
            std::println("Onora: hot reload -> restarting from 0 (window kept)");
        else
            renderer.getProfiler().printSummaryReport();
        game->onShutdown(sceneManager, physics);
        if (isPhysics) {
            physics.clearBodies();
        }
        sceneManager.destroy(renderer.getBufferManager());
        renderer.shutdown();
        if (isPhysics)
            physics.shutdown();
        if (!needRestart)
            break;
        if (!gRunning.load())
            break;
        if (window.shouldClose())
            break;
    }
    window.shutdown();
    return 0;
}
