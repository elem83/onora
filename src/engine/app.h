#pragma once
#include "ecs/plugin.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "renderer/renderer.h"
#include "scene/scene_manager.h"
#include "windowing/window.h"

#include <memory>
#include <string>
#include <vector>

class App {
   public:
    App();
    ~App();
    auto addPlugin(std::unique_ptr<Plugin> plugin) -> App&;
    auto run(const std::string& scenePath, bool isPhysics) -> int;
    World world;
    Schedule schedule;

   private:
    void setupResources(float dt, bool mouseCaptured);
    InputSystem m_input;
    KeybindManager m_keybinds;
    Window m_window;
    Renderer m_renderer;
    PhysicsWorld m_physics;
    SceneManager m_sceneManager;
    std::vector<std::unique_ptr<Plugin>> m_plugins;
    std::string m_scenePath;
    bool m_isPhysics{false};
};
