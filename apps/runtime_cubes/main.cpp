#include "core/entrypoint.h"
#include "games/falling_cubes/plugin.h"
#include "plugins/camera_plugin.h"
#include "plugins/physics_plugin.h"
#include "plugins/render_plugin.h"
#include "plugins/scene_plugin.h"

class CubesApp : public onora::Application {
   public:
    void onInit() override {
        addPlugin<RenderPlugin>();
        addPlugin<CameraPlugin>();
        addPlugin<PhysicsPlugin>();
        addPlugin<ScenePlugin>("assets/scenes/physics_cubes.scene.json");
        addPlugin<FallingCubesPlugin>();
    }
};

namespace onora {
auto createApplication(const std::filesystem::path&) -> Application* {
    return new CubesApp();
}
}  // namespace onora
