#include <csignal>

#include "input/input.h"
#include "renderer/renderer.h"
#include "scene/camera.h"
#include "windowing/window.h"

#include <GLFW/glfw3.h>
#include <atomic>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <print>

namespace {
std::atomic<bool> g_running{true};
}

auto main() -> int {
    std::signal(SIGINT, [](int) { g_running.store(false); });
    std::signal(SIGTERM, [](int) { g_running.store(false); });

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

    MeshLoader meshLoader;
    meshLoader.init(renderer.getBufferManager());

    auto meshData = meshLoader.loadGLB("assets/helmet.glb");
    if (!meshData) {
        std::println(stderr, "Failed to load helmet mesh");
        renderer.shutdown();
        return 1;
    }

    Camera camera;
    camera.position = glm::vec3(0.0f, 0.0f, 3.0f);

    double lastTime = glfwGetTime();
    bool firstFrame = true;

    glfwSetInputMode(window.getNativeHandle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    while (!window.shouldClose() && g_running.load()) {
        window.pollEvents();
        input.update();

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
        if (mx != 0.0 || my != 0.0) {
            camera.processMouse(static_cast<float>(mx), static_cast<float>(-my));
        }

        float aspect = static_cast<float>(renderer.getSwapchainExtent().width) /
                       static_cast<float>(renderer.getSwapchainExtent().height);
        CameraData cameraUBO{};
        cameraUBO.view = camera.getViewMatrix();
        cameraUBO.projection = camera.getProjectionMatrix(aspect);
        cameraUBO.position = glm::vec4(camera.position, 1.0f);

        std::vector<RenderObject> renderObjects;
        glm::mat4 model = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        for (auto& prim : meshData->primitives) {
            RenderObject obj{};
            obj.mesh = &prim;
            obj.transform = model;
            renderObjects.push_back(obj);
        }

        renderer.drawFrame(window.getNativeHandle(), renderObjects, cameraUBO);
    }

    vkDeviceWaitIdle(renderer.getDevice());

    meshLoader.destroyMesh(*meshData);
    meshLoader.destroy();
    renderer.shutdown();
    window.shutdown();
    return 0;
}
