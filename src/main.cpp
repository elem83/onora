#include <csignal>

#include "input/input.h"
#include "renderer/light.h"
#include "renderer/renderer.h"
#include "scene/camera.h"
#include "scene/scene.h"
#include "windowing/window.h"

#include <GLFW/glfw3.h>
#include <atomic>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <numbers>
#include <print>

namespace {
std::atomic<bool> gRunning{true};
}

auto main() -> int {
    std::signal(SIGINT, [](int) -> void { gRunning.store(false); });
    std::signal(SIGTERM, [](int) -> void { gRunning.store(false); });

    std::println("Onora Engine v{}", VERSION);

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

    Scene scene;
    {
        VkCommandBuffer cmd = renderer.beginSingleTimeCommands();

        if (!scene.loadGLB("assets/sponza.glb", renderer.getBufferManager(), renderer.getTextureManager(),
                           renderer.getMaterialManager(), cmd)) {
            std::println(stderr, "Failed to load sponza");
            renderer.shutdown();
            return 1;
        }
        scene.computeWorldTransforms();

        // if (!scene.loadGLB("assets/refrigerator.glb", renderer.getBufferManager(), renderer.getTextureManager(),
        //                    renderer.getMaterialManager(), cmd)) {
        //     std::println(stderr, "Failed to load refrigerator");
        //     renderer.shutdown();
        //     return 1;
        // }
        //
        // size_t helmetRootBegin = scene.getRootNodes().size();
        // if (!scene.loadGLB("assets/helmet.glb", renderer.getBufferManager(), renderer.getTextureManager(),
        //                    renderer.getMaterialManager(), cmd)) {
        //     std::println(stderr, "Failed to load helmet");
        //     renderer.shutdown();
        //     return 1;
        // }
        //
        // if (!scene.loadGLB("assets/helmet.glb", renderer.getBufferManager(), renderer.getTextureManager(),
        //                    renderer.getMaterialManager(), cmd)) {
        //     std::println(stderr, "Failed to load helmet");
        //     renderer.shutdown();
        //     return 1;
        // }
        // size_t helmetRootEnd = scene.getRootNodes().size();
        // std::vector<uint32_t> helmetProtoRoots(scene.getRootNodes().begin() + helmetRootBegin,
        //                                        scene.getRootNodes().begin() + helmetRootEnd);
        //
        // auto makeXf = [](int i) {
        //     int col = i % 10;
        //     int row = i / 10;
        //     glm::vec3 pos = glm::vec3((col - 4.5f) * 1.8f, 0.0f, (row - 2.0f) * 1.8f - 3.0f);
        //     float angle = static_cast<float>(i) * 17.0f;
        //     return glm::translate(glm::mat4(1.0f), pos) *
        //            glm::rotate(glm::mat4(1.0f), glm::radians(angle), glm::vec3(0, 1, 0)) *
        //            glm::scale(glm::mat4(1.0f), glm::vec3(0.9f));
        // };
        //
        // for (int i = 1; i < 50; ++i) {
        //     scene.instantiate(helmetProtoRoots, makeXf(i));
        // }
        // {
        //     glm::mat4 xf0 = makeXf(0);
        //     auto& nodes = scene.getNodesMutable();
        //     for (uint32_t r : helmetProtoRoots) {
        //         nodes[r].localTransform = xf0 * nodes[r].localTransform;
        //     }
        // }
        // scene.computeWorldTransforms();

        renderer.endSingleTimeCommands(cmd);
        renderer.getTextureManager().freePendingStaging();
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

    Camera camera;
    camera.position = glm::vec3(0.0f, 0.0f, 3.0f);

    LightData lightData{};
    lightData.ambientAndIntensity = glm::vec4(0.03f, 0.03f, 0.03f, 1.0f);
    lightData.lightCount = 2;
    lightData.lights[0].positionAndType = glm::vec4(std::numbers::inv_sqrt3_v<float>, std::numbers::inv_sqrt3_v<float>,
                                                    std::numbers::inv_sqrt3_v<float>, 0.0f);
    lightData.lights[0].colorAndIntensity = glm::vec4(1.0f, 1.0f, 1.0f, 3.0f);
    lightData.lights[0].directionAndRange = glm::vec4(
        -std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>, -std::numbers::inv_sqrt3_v<float>, 0.0f);

    lightData.lights[1].positionAndType = glm::vec4(-2.0f, 2.0f, 2.0f, 1.0f);
    lightData.lights[1].colorAndIntensity = glm::vec4(1.0f, 0.8f, 0.6f, 5.0f);
    lightData.lights[1].directionAndRange = glm::vec4(0.0f, -1.0f, 0.0f, 20.0f);

    double lastTime = glfwGetTime();
    bool firstFrame = true;

    bool mouseCaptured = true;
    glfwSetInputMode(window.getNativeHandle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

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
            std::println("Onora: mouse {}", mouseCaptured ? "captured" : "released");
        }
        if (input.isJustPressed(GLFW_KEY_ESCAPE)) {
            break;
        }

        double currentTime = glfwGetTime();
        auto deltaTime = static_cast<float>(currentTime - lastTime);
        lastTime = currentTime;
        if (firstFrame) {
            deltaTime = 0.0f;
            firstFrame = false;
        }

        {
            CpuScopeTimer timer(renderer.getProfiler().cpuCameraUpdate);
            int forward = 0;
            int right = 0;
            int up = 0;
            if (input.isKeyDown(GLFW_KEY_W)) {
                forward += 1;
            }
            if (input.isKeyDown(GLFW_KEY_S)) {
                forward -= 1;
            }
            if (input.isKeyDown(GLFW_KEY_D)) {
                right += 1;
            }
            if (input.isKeyDown(GLFW_KEY_A)) {
                right -= 1;
            }
            if (input.isKeyDown(GLFW_KEY_SPACE)) {
                up += 1;
            }
            if (input.isKeyDown(GLFW_KEY_LEFT_SHIFT)) {
                up -= 1;
            }
            camera.processKeyboard(forward, right, up, deltaTime);

            double mx, my;
            input.getMouseDelta(mx, my);
            if (mouseCaptured && (mx != 0.0 || my != 0.0)) {
                camera.processMouse(static_cast<float>(mx), static_cast<float>(-my));
            }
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
