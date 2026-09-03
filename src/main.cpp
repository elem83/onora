#include <csignal>
#include <cstdlib>

#include "input/input.h"
#include "physics/physics.h"
#include "renderer/light.h"
#include "renderer/renderer.h"
#include "scene/camera.h"
#include "scene/scene.h"
#include "windowing/window.h"

#include <GLFW/glfw3.h>
#include <atomic>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <numbers>
#include <print>
#include <random>
#include <string>
#include <vector>

namespace {
std::atomic<bool> gRunning{true};
}

static auto setupSponzaScene(Scene& scene, Renderer& renderer) -> bool {
    VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
    if (!scene.loadGLB("assets/sponza.glb", renderer.getBufferManager(), renderer.getTextureManager(),
                       renderer.getMaterialManager(), cmd)) {
        std::println(stderr, "Failed to load sponza");
        renderer.endSingleTimeCommands(cmd);
        return false;
    }
    scene.computeWorldTransforms();
    renderer.endSingleTimeCommands(cmd);
    renderer.getTextureManager().freePendingStaging();
    return true;
}

static auto setupPhysicsScene(Scene& scene, Renderer& renderer, PhysicsWorld& physics, std::vector<uint32_t>& cubeNodes,
                              JPH::BodyID& outCamBody, Camera& camera) -> bool {
    std::mt19937 rng{std::random_device{}() << 16 ^ std::random_device{}()};
    std::uniform_real_distribution<float> off(-1.5f, 1.5f);

    {
        VkCommandBuffer cmd = renderer.beginSingleTimeCommands();

        constexpr uint32_t TEX_W = 512, TEX_H = 512;
        std::vector<uint8_t> pixels(static_cast<size_t>(TEX_W) * TEX_H * 4);
        for (uint32_t y = 0; y < TEX_H; y++) {
            for (uint32_t x = 0; x < TEX_W; x++) {
                bool cx = ((x / 64) % 2) == 0;
                bool cy = ((y / 64) % 2) == 0;
                bool checker = cx ^ cy;
                uint8_t r = checker ? 235 : 30;
                uint8_t g = checker ? 64 : 30;
                uint8_t b = checker ? 52 : 30;
                if ((x % 64 == 0) || (y % 64 == 0)) {
                    r = 255;
                    g = 255;
                    b = 255;
                }
                size_t idx = static_cast<size_t>(y) * TEX_W * 4 + static_cast<size_t>(x) * 4;
                pixels[idx + 0] = r;
                pixels[idx + 1] = g;
                pixels[idx + 2] = b;
                pixels[idx + 3] = 255;
            }
        }
        uint32_t checkerTex = renderer.getTextureManager().loadFromPixels(pixels.data(), TEX_W, TEX_H, 4, cmd, true);

        constexpr uint32_t GROUND_TEX_W = 256, GROUND_TEX_H = 256;
        std::vector<uint8_t> groundPixels(static_cast<size_t>(GROUND_TEX_W) * GROUND_TEX_H * 4);
        for (uint32_t y = 0; y < GROUND_TEX_H; y++) {
            for (uint32_t x = 0; x < GROUND_TEX_W; x++) {
                bool checker = ((x / 32) % 2) ^ ((y / 32) % 2);
                uint8_t c = checker ? 180 : 90;
                size_t idx = static_cast<size_t>(y) * GROUND_TEX_W * 4 + static_cast<size_t>(x) * 4;
                groundPixels[idx + 0] = c;
                groundPixels[idx + 1] = c;
                groundPixels[idx + 2] = c;
                groundPixels[idx + 3] = 255;
            }
        }
        uint32_t groundTex =
            renderer.getTextureManager().loadFromPixels(groundPixels.data(), GROUND_TEX_W, GROUND_TEX_H, 4, cmd, true);

        scene.addPlane(renderer.getBufferManager(), renderer.getMaterialManager(), groundTex, glm::vec4(1.0f), 0.0f,
                       0.9f, glm::mat4(1.0f), glm::vec2(15.0f, 15.0f));

        uint32_t sharedMat =
            scene.createSharedMaterial(renderer.getMaterialManager(), checkerTex, glm::vec4(1.0f), 0.0f, 0.5f);
        uint32_t sharedMesh = scene.createSharedCubeMesh(renderer.getBufferManager(), sharedMat, glm::vec3(0.5f));

        constexpr uint32_t CUBE_COUNT = 10000;
        cubeNodes.reserve(CUBE_COUNT);
        for (uint32_t i = 0; i < CUBE_COUNT; i++) {
            glm::vec3 pos(off(rng), 5.0f + i * 0.6f, off(rng));
            glm::mat4 tr = glm::translate(glm::mat4(1.0f), pos);
            tr *= glm::mat4_cast(glm::quat(glm::vec3(off(rng) * 0.5f, off(rng) * 0.5f, 0)));
            uint32_t nodeIdx = scene.addCubeInstance(sharedMesh, tr);
            cubeNodes.push_back(nodeIdx);
        }
        scene.updateRenderObjects(&renderer.getMaterialManager());

        renderer.endSingleTimeCommands(cmd);
        renderer.getTextureManager().freePendingStaging();
    }

    scene.updateRenderObjects(&renderer.getMaterialManager());

    {
        auto& nodes = scene.getNodesMutable();
        physics.createBox(glm::vec3(15.0f, 2.0f, 15.0f), glm::vec3(0, -2.0f, 0), glm::quat(1, 0, 0, 0), true, 0.05f,
                          0.6f);
        for (uint32_t nid : cubeNodes) {
            glm::mat4& world = nodes[nid].worldTransform;
            glm::vec3 pos(world[3]);
            glm::quat rot = glm::quat_cast(world);
            auto bid = physics.createBox(glm::vec3(0.5f), pos, rot, false, 0.3f, 0.5f);
            physics.addSynced(bid, &world);
            nodes[nid].localTransform = world;
        }
    }

    camera.position = glm::vec3(6.0f, 6.0f, 9.0f);
    camera.yaw = -125.0f;
    camera.pitch = -28.0f;
    outCamBody = physics.createSphere(0.4f, camera.position, true);
    return true;
}

auto main(int argc, char** argv) -> int {
    int sceneMode = 1;
    if (argc > 1) {
        std::string arg = argv[1];
        if (arg == "2" || arg == "physics" || arg == "cubes")
            sceneMode = 2;
        else if (arg == "1" || arg == "sponza")
            sceneMode = 1;
        else {
            char* end = nullptr;
            long v = std::strtol(arg.c_str(), &end, 10);
            if (end != arg.c_str() && v == 2)
                sceneMode = 2;
        }
    }

    std::signal(SIGINT, [](int) -> void { gRunning.store(false); });
    std::signal(SIGTERM, [](int) -> void { gRunning.store(false); });

    std::println("Onora Engine v{} [scene={}]", VERSION, sceneMode == 2 ? "physics" : "sponza");

    InputSystem input;
    Window window;

    if (!window.initialize(1280, 720, "Onora Engine")) {
        std::println(stderr, "Failed to initialize window");
        return 1;
    }

    window.setInputSystem(&input);

    Renderer renderer;
    if (!renderer.initialize(window.getNativeHandle())) {
        std::println(stderr, "Failed to initialize renderer");
        return 1;
    }

    PhysicsWorld physics;
    std::vector<uint32_t> cubeNodes;
    JPH::BodyID camBody;
    bool isPhysics = (sceneMode == 2);
    if (isPhysics) {
        if (!physics.init()) {
            std::println(stderr, "Failed to init physics");
            return 1;
        }
    }

    Scene scene;
    Camera camera;

    if (isPhysics) {
        if (!setupPhysicsScene(scene, renderer, physics, cubeNodes, camBody, camera)) {
            renderer.shutdown();
            return 1;
        }
    } else {
        camera.position = glm::vec3(0.0f, 0.0f, 3.0f);
        if (!setupSponzaScene(scene, renderer)) {
            renderer.shutdown();
            return 1;
        }
    }

    renderer.getMaterialManager().uploadToGpu();
    renderer.updateMaterialSsboDescriptor();

    {
        auto& matMgr = renderer.getMaterialManager();
        for (uint32_t i = 0; i < matMgr.getMaterialCount(); i++) {
            renderer.createMaterialDescriptorSet(i);
        }
    }

    {
        VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
        auto envTexOpt = renderer.getTextureManager().loadFromHDR("assets/sky.hdr", cmd);
        if (envTexOpt) {
            renderer.getIblManager().precompute(cmd, *envTexOpt, renderer.getTextureManager(),
                                                renderer.getCommandPool(), renderer.getGraphicsQueue(),
                                                [&]() -> void { window.pollEvents(); });
        } else {
            std::println(stderr, "warning: failed to load sky.hdr, IBL disabled");
        }
        renderer.endSingleTimeCommands(cmd);
        renderer.getTextureManager().freePendingStaging();
    }

    renderer.updateIBLDescriptors();
    renderer.updateSkyboxDescriptor();

    LightData lightData{};
    lightData.ambientAndIntensity = glm::vec4(0.03f, 0.03f, 0.03f, 1.0f);
    lightData.lightCount = 2;
    lightData.lights[0].positionAndType = glm::vec4(std::numbers::inv_sqrt3_v<float>, std::numbers::inv_sqrt3_v<float>,
                                                    std::numbers::inv_sqrt3_v<float>, 0.0f);
    lightData.lights[0].colorAndIntensity = glm::vec4(1.0f, 1.0f, 1.0f, 3.0f);
    lightData.lights[0].directionAndRange = glm::vec4(
        -std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>, 0.0f);
    if (isPhysics) {
        lightData.lights[1].positionAndType = glm::vec4(-2.0f, 4.0f, 2.0f, 1.0f);
        lightData.lights[1].colorAndIntensity = glm::vec4(1.0f, 0.8f, 0.6f, 8.0f);
        lightData.lights[1].directionAndRange = glm::vec4(0.0f, -1.0f, 0.0f, 25.0f);
    } else {
        lightData.lights[1].positionAndType = glm::vec4(-2.0f, 2.0f, 2.0f, 1.0f);
        lightData.lights[1].colorAndIntensity = glm::vec4(1.0f, 0.8f, 0.6f, 5.0f);
        lightData.lights[1].directionAndRange = glm::vec4(0.0f, -1.0f, 0.0f, 20.0f);
    }

    double lastTime = glfwGetTime();
    bool firstFrame = true;

    bool mouseCaptured = true;
    glfwSetInputMode(window.getNativeHandle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    if (glfwRawMouseMotionSupported()) {
        glfwSetInputMode(window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    }

    while (!window.shouldClose() && gRunning.load()) {
        {
            CpuScopeTimer timer(renderer.getProfiler().cpuInputPoll);
            window.pollEvents();
            input.update();
        }

        if (input.isJustPressed(GLFW_KEY_TAB)) {
            mouseCaptured = !mouseCaptured;
            glfwSetInputMode(window.getNativeHandle(), GLFW_CURSOR,
                             mouseCaptured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
            if (glfwRawMouseMotionSupported()) {
                glfwSetInputMode(window.getNativeHandle(), GLFW_RAW_MOUSE_MOTION,
                                 mouseCaptured ? GLFW_TRUE : GLFW_FALSE);
            }
            std::println("Onora: mouse {}", mouseCaptured ? "captured" : "released");
        }
        if (input.isJustPressed(GLFW_KEY_ESCAPE)) {
            break;
        }
        if (isPhysics && input.isJustPressed(GLFW_KEY_R)) {
            auto& nodes = scene.getNodesMutable();
            for (uint32_t nid : cubeNodes) {
                glm::vec3 rnd((rand() % 100) / 100.0f * 2 - 1, 0, (rand() % 100) / 100.0f * 2 - 1);
                nodes[nid].worldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(rnd.x, 7.0f, rnd.z));
            }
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
            int forward = 0;
            int right = 0;
            int up = 0;
            if (input.isKeyDown(GLFW_KEY_W))
                forward += 1;
            if (input.isKeyDown(GLFW_KEY_S))
                forward -= 1;
            if (input.isKeyDown(GLFW_KEY_D))
                right += 1;
            if (input.isKeyDown(GLFW_KEY_A))
                right -= 1;
            if (input.isKeyDown(GLFW_KEY_SPACE))
                up += 1;
            if (input.isKeyDown(GLFW_KEY_LEFT_SHIFT))
                up -= 1;
            camera.processKeyboard(forward, right, up, deltaTime);

            double mx, my;
            input.getMouseDelta(mx, my);
            if (mouseCaptured && (mx != 0.0 || my != 0.0)) {
                camera.processMouse(static_cast<float>(mx), static_cast<float>(-my));
            }
            if (isPhysics && camera.position.y < -20.0f)
                camera.position.y = -20.0f;
        }

        if (isPhysics) {
            physics.moveKinematic(camBody, camera.position, glm::quat(1, 0, 0, 0));
            if (input.isJustPressed(GLFW_MOUSE_BUTTON_LEFT) && mouseCaptured) {
                glm::vec3 origin = camera.position;
                glm::vec3 dir = camera.getFront();
                auto hit = physics.rayCast(origin + dir * 0.5f, dir, 50.0f);
                if (!hit.IsInvalid()) {
                    physics.applyImpulse(hit, dir * 10.0f + glm::vec3(0, 2, 0));
                    std::println("hit cube -> impulse");
                }
            }
            if (input.isJustPressed(GLFW_MOUSE_BUTTON_RIGHT) && mouseCaptured) {
                glm::vec3 origin = camera.position;
                glm::vec3 dir = camera.getFront();
                auto hit = physics.rayCast(origin + dir * 0.5f, dir, 50.0f);
                if (!hit.IsInvalid()) {
                    physics.applyImpulse(hit, -dir * 8.0f);
                    std::println("hit cube -> pull");
                }
            }
            physics.update(deltaTime);
            scene.updateRenderObjects();
        }

        float aspect = static_cast<float>(renderer.getSwapchainExtent().width) /
                       static_cast<float>(renderer.getSwapchainExtent().height);
        CameraData cameraUBO{};
        cameraUBO.view = camera.getViewMatrix();
        cameraUBO.projection = camera.getProjectionMatrix(aspect);
        cameraUBO.position = glm::vec4(camera.position, 1.0f);

        const auto& renderObjects = scene.getRenderObjects();
        renderer.drawFrame(window.getNativeHandle(), renderObjects, cameraUBO, lightData);
    }

    vkDeviceWaitIdle(renderer.getDevice());
    renderer.getProfiler().printSummaryReport();
    scene.destroy(renderer.getBufferManager());
    renderer.shutdown();
    window.shutdown();
    return 0;
}
