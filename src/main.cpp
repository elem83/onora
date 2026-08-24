#include "input/input.h"
#include "renderer/renderer.h"
#include "windowing/window.h"

#include <GLFW/glfw3.h>
#include <print>

auto main() -> int {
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

    while (!window.shouldClose()) {
        window.pollEvents();
        input.update();

        if (input.isJustPressed(GLFW_KEY_ESCAPE)) {
            break;
        }

        renderer.drawFrame(window.getNativeHandle());
    }

    renderer.shutdown();
    window.shutdown();
    return 0;
}
