#include "core/application.h"

#include <csignal>

#include "core/engine_cfg.h"
#include "ecs/components.h"
#include "ecs/resources.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "renderer/light.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"
#include "windowing/window.h"

#include <GLFW/glfw3.h>
#include <atomic>
#include <print>

namespace {
std::atomic<bool> gRunning{true};
}

namespace onora {

struct AppContext {
    Window window;
    InputSystem input;
    KeybindManager keybinds;
    Renderer renderer;
    PhysicsWorld physics;
    SceneManager sceneManager;
    bool physicsEnabled{false};
    entt::entity camEntity{entt::null};
    JPH::BodyID camBody{};
};

Application::Application() : m_context(std::make_unique<AppContext>()) {}

Application::~Application() = default;

auto Application::getContext() -> AppContext& {
    return *m_context;
}

auto Application::run() -> int {
    struct SigAct {
        SigAct() {
            struct sigaction sa{};
            sa.sa_handler = [](int) -> void { gRunning.store(false); };
            sigemptyset(&sa.sa_mask);
            sa.sa_flags = 0;
            sigaction(SIGINT, &sa, nullptr);
            sigaction(SIGTERM, &sa, nullptr);
        }
    };
    static SigAct sSigAct;

    if (!m_context->window.initialize(1280, 720, "Onora Engine")) {
        std::println(stderr, "Failed to initialize window");
        return 1;
    }
    m_context->window.setInputSystem(&m_context->input);
    m_context->keybinds.load(EngineCfg::resourcesPath / "config" / "keybinds.json");

    if (!m_context->renderer.initialize(m_context->window.getNativeHandle())) {
        std::println(stderr, "Failed to initialize renderer");
        return 1;
    }

    world.registry.ctx().emplace<InputSystem*>(&m_context->input);
    world.registry.ctx().emplace<KeybindManager*>(&m_context->keybinds);
    world.registry.ctx().emplace<Window*>(&m_context->window);
    world.registry.ctx().emplace<Renderer*>(&m_context->renderer);
    world.registry.ctx().emplace<SceneManager*>(&m_context->sceneManager);
    world.registry.ctx().emplace<PhysicsWorld*>(&m_context->physics);
    world.registry.ctx().emplace<Time>(Time{.dt = 0.0f});
    world.registry.ctx().emplace<FixedTime>(FixedTime{});
    world.registry.ctx().emplace<MouseCaptured>(MouseCaptured{true});
    world.registry.ctx().emplace<CameraData>(CameraData{});
    world.registry.ctx().emplace<LightData>(LightData{});

    onInit();

    for (auto& plugin : m_plugins) {
        plugin->build(world, schedule);
    }

    schedule.runStage(world.registry, Stage::Startup);

    bool mouseCapturedFlag = true;
    glfwSetInputMode(m_context->window.getNativeHandle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    if (glfwRawMouseMotionSupported()) {
        glfwSetInputMode(m_context->window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    }

    double lastTime = glfwGetTime();
    bool firstFrame = true;
    float fixedDt = 1.0f / 60.0f;
    float accumulator = 0.0f;

    while (!m_context->window.shouldClose() && gRunning.load()) {
        {
            CpuScopeTimer timer(m_context->renderer.getProfiler().cpuInputPoll);
            m_context->window.pollEvents();
            m_context->input.update();
            m_context->keybinds.checkHotReload();
        }
        if (m_context->keybinds.toggleMouseJust(m_context->input)) {
            mouseCapturedFlag = !mouseCapturedFlag;
            glfwSetInputMode(m_context->window.getNativeHandle(), GLFW_CURSOR,
                             mouseCapturedFlag ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
            if (glfwRawMouseMotionSupported()) {
                glfwSetInputMode(m_context->window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION,
                                 mouseCapturedFlag ? GLFW_TRUE : GLFW_FALSE);
            }
        }
        if (m_context->keybinds.exitJust(m_context->input)) {
            break;
        }

        double currentTime = glfwGetTime();
        auto deltaTime = static_cast<float>(currentTime - lastTime);
        lastTime = currentTime;
        if (firstFrame) {
            deltaTime = 0.0f;
            firstFrame = false;
        }
        accumulator += deltaTime;

        world.registry.ctx().get<Time>().dt = deltaTime;
        world.registry.ctx().get<Time>().elapsed += deltaTime;
        world.registry.ctx().get<Time>().tick++;
        world.registry.ctx().get<MouseCaptured>().captured = mouseCapturedFlag;

        schedule.runStage(world.registry, Stage::PreUpdate);
        schedule.runStage(world.registry, Stage::Update);
        schedule.runStage(world.registry, Stage::PostUpdate);
        while (accumulator >= fixedDt) {
            schedule.runStage(world.registry, Stage::FixedUpdate);
            accumulator -= fixedDt;
        }

        if (m_context->physicsEnabled && world.registry.valid(m_context->camEntity) &&
            world.registry.all_of<TransformComponent>(m_context->camEntity)) {
            auto& tr = world.registry.get<TransformComponent>(m_context->camEntity);
            m_context->physics.moveKinematic(m_context->camBody, tr.position, tr.rotation);
            m_context->physics.update(deltaTime);
        } else if (m_context->physicsEnabled) {
            m_context->physics.update(deltaTime);
        }

        schedule.runStage(world.registry, Stage::Render);
        const auto& renderObjects =
            m_context->sceneManager.buildRenderObjects(&m_context->renderer.getMaterialManager());
        const auto& cameraUBO = world.registry.ctx().get<CameraData>();
        const auto& lightData = world.registry.ctx().get<LightData>();
        m_context->renderer.drawFrame(m_context->window.getNativeHandle(), renderObjects, cameraUBO, lightData);
    }

    vkDeviceWaitIdle(m_context->renderer.getDevice());
    m_context->renderer.getProfiler().printSummaryReport();
    onShutdown();
    m_context->sceneManager.destroy(m_context->renderer.getBufferManager());
    m_context->renderer.shutdown();
    if (m_context->physicsEnabled) {
        m_context->physics.shutdown();
    }
    m_context->window.shutdown();
    return 0;
}

}  // namespace onora
