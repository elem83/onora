#include "core/application.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <csignal>
#endif

#include "core/components/all.h"
#include "core/engine_cfg.h"
#include "ecs/resources.h"
#include "ecs/timer.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "plugins/camera_plugin.h"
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
};

Application::Application() : m_context(std::make_unique<AppContext>()) {}

Application::~Application() = default;

auto Application::getContext() -> AppContext& {
    return *m_context;
}

auto Application::enterEditMode() -> void {
    m_playMode = PlayMode::Editing;
    setPaused(false);
}

auto Application::resetClock() -> void {
    if (world.hasResource<Time>()) {
        world.resource<Time>() = Time{};
    }
    if (world.hasResource<FixedTime>()) {
        world.resource<FixedTime>() = FixedTime{};
    }
    m_accumulator = 0.0f;
    m_firstFrame = true;
}

auto Application::setPaused(bool paused) -> void {
    m_paused = paused;
    if (world.hasResource<SimPaused>()) {
        world.resource<SimPaused>().paused = paused;
    }
}

auto Application::beginPlay() -> void {
    if (m_playMode == PlayMode::Playing) {
        return;
    }
    auto& scene = m_context->sceneManager;
    m_editSnapshots = scene.serializeAllScenes(&m_context->renderer.getMaterialManager());
    m_snapshotActivePath = scene.getLoadedPath();
    m_hasSnapshot = true;
    resetClock();
    m_playMode = PlayMode::Playing;
    setPaused(false);
}

auto Application::restoreEditSnapshot() -> bool {
    if (!m_hasSnapshot) {
        return false;
    }
    auto& renderer = m_context->renderer;
    auto& scene = m_context->sceneManager;
    auto& physics = m_context->physics;
    vkDeviceWaitIdle(renderer.getDevice());
    renderer.clearMaterialDescriptorSets();
    renderer.getMaterialManager().clear();
    renderer.getTextureManager().clearNonDefaults();
    scene.clearAll(&physics, renderer.getBufferManager());
    SceneHandle activeHandle = INVALID_SCENE;
    for (auto& snap : m_editSnapshots) {
        VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
        bool ok = scene.loadFromData(snap.file, snap.path, renderer.getBufferManager(), renderer.getTextureManager(),
                                     renderer.getMaterialManager(), cmd);
        renderer.endSingleTimeCommands(cmd);
        renderer.getTextureManager().freePendingStaging();
        if (!ok) {
            return false;
        }
        SceneHandle handle = scene.findSceneByPath(snap.path);
        if (handle == INVALID_SCENE) {
            handle = scene.activeScene();
        }
        scene.setSceneSimulate(handle, snap.simulate);
        if (snap.path == m_snapshotActivePath) {
            activeHandle = handle;
        }
    }
    if (activeHandle != INVALID_SCENE) {
        if (auto sky = scene.setActiveScene(activeHandle); sky) {
            VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
            auto envTexOpt = renderer.getTextureManager().loadFromHDR(*sky, cmd);
            if (envTexOpt) {
                renderer.getIblManager().precompute(cmd, *envTexOpt, renderer.getTextureManager(),
                                                    renderer.getCommandPool(), renderer.getGraphicsQueue(),
                                                    []() -> void {});
            }
            renderer.endSingleTimeCommands(cmd);
            renderer.getTextureManager().freePendingStaging();
            renderer.updateIBLDescriptors();
            renderer.updateSkyboxDescriptor();
        }
    }
    ensureActiveCamera(world.registry, false);
    schedule.runStage(world.registry, Stage::Startup);
    renderer.getMaterialManager().uploadToGpu();
    renderer.updateMaterialSsboDescriptor();
    renderer.updateInstanceDescriptors();
    for (uint32_t i = 0; i < renderer.getMaterialManager().getMaterialCount(); i++) {
        renderer.createMaterialDescriptorSet(i);
    }
    resetClock();
    return true;
}

auto Application::endPlay() -> void {
    if (m_playMode != PlayMode::Playing) {
        return;
    }
    if (restoreEditSnapshot()) {
        m_playMode = PlayMode::Editing;
        setPaused(false);
    }
}

auto Application::run() -> int {
#if defined(_WIN32)
    SetConsoleCtrlHandler(
        [](DWORD ctrlType) -> BOOL {
            if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT) {
                gRunning.store(false);
                return TRUE;
            }
            return FALSE;
        },
        FALSE);
#else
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
#endif

    if (!m_context->window.initialize(1280, 720, "Onora Engine")) {
        std::println(stderr, "Failed to initialize window");
        return 1;
    }
    m_context->window.setInputSystem(&m_context->input);
    m_context->keybinds.load((EngineCfg::resourcesPath / "config" / "keybinds.json").string());

    if (!m_context->renderer.initialize(m_context->window.getNativeHandle())) {
        std::println(stderr, "Failed to initialize renderer");
        return 1;
    }

    world.emplaceResource<InputSystem*>(&m_context->input);
    world.emplaceResource<KeybindManager*>(&m_context->keybinds);
    world.emplaceResource<Window*>(&m_context->window);
    world.emplaceResource<Renderer*>(&m_context->renderer);
    world.emplaceResource<SceneManager*>(&m_context->sceneManager);
    world.emplaceResource<PhysicsWorld*>(&m_context->physics);
    world.emplaceResource<Time>(Time{.dt = 0.0f});
    world.emplaceResource<FixedTime>(FixedTime{});
    world.emplaceResource<MouseCaptured>(MouseCaptured{true});
    world.emplaceResource<SimPaused>(SimPaused{false});
    world.emplaceResource<Rng>(Rng{});
    world.emplaceResource<ActiveScene>(ActiveScene{INVALID_SCENE});
    world.emplaceResource<SceneEvent>(SceneEvent{});
    world.emplaceResource<SceneRequestQueue>(SceneRequestQueue{});
    world.emplaceResource<CameraData>(CameraData{});
    world.emplaceResource<LightData>(LightData{});
    world.emplaceResource<glm::vec3>(glm::vec3(0, -9.81f, 0));
    m_context->sceneManager.setRegistry(world.registry);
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
    float fixedDt = 1.0f / 60.0f;

    while (!m_context->window.shouldClose() && gRunning.load()) {
        if (m_playRequested) {
            m_playRequested = false;
            beginPlay();
        }
        if (m_stopRequested) {
            m_stopRequested = false;
            endPlay();
        }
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
        if (m_firstFrame) {
            deltaTime = 0.0f;
            m_firstFrame = false;
        }

        world.resource<Time>().dt = deltaTime;
        world.resource<Time>().elapsed += deltaTime;
        world.resource<Time>().tick++;
        bool wantCapture = mouseCapturedFlag && !m_paused;
        if (world.resource<MouseCaptured>().captured != wantCapture) {
            world.resource<MouseCaptured>().captured = wantCapture;
            glfwSetInputMode(m_context->window.getNativeHandle(), GLFW_CURSOR,
                             wantCapture ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
            if (glfwRawMouseMotionSupported()) {
                glfwSetInputMode(m_context->window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION,
                                 wantCapture ? GLFW_TRUE : GLFW_FALSE);
            }
        }

        bool simulate = m_playMode == PlayMode::Playing ? !m_paused : m_simulateInEdit;
        schedule.runStage(world.registry, Stage::PreUpdate);
        if (simulate) {
            schedule.runStage(world.registry, Stage::Update);
        }
        schedule.runStage(world.registry, Stage::PostUpdate);
        world.resource<FixedTime>().dt = fixedDt;
        if (simulate) {
            m_accumulator += deltaTime;
            while (m_accumulator >= fixedDt) {
                schedule.runStage(world.registry, Stage::FixedUpdate);
                m_accumulator -= fixedDt;
            }
        } else {
            m_accumulator = 0.0f;
        }

        schedule.runStage(world.registry, Stage::Render);
        const auto& renderObjects =
            m_context->sceneManager.buildRenderObjects(&m_context->renderer.getMaterialManager());
        const auto& cameraUBO = world.resource<CameraData>();
        const auto& lightData = world.resource<LightData>();
        m_context->renderer.drawFrame(m_context->window.getNativeHandle(), renderObjects, cameraUBO, lightData);
    }

    vkDeviceWaitIdle(m_context->renderer.getDevice());
    m_context->renderer.getProfiler().printSummaryReport();
    onShutdown();
    m_context->sceneManager.destroy(m_context->renderer.getBufferManager());
    m_context->renderer.shutdown();
    m_context->physics.shutdown();
    m_context->window.shutdown();
    return 0;
}

}  // namespace onora
