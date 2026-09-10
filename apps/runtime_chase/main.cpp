#include "core/entrypoint.h"
#include "games/cube_chase/plugin.h"
#include "plugins/camera_plugin.h"
#include "plugins/physics_plugin.h"
#include "plugins/render_plugin.h"
#include "plugins/scene_plugin.h"

class ChaseApp : public onora::Application {
   public:
    void onInit() override {
        addPlugin<RenderPlugin>();
        addPlugin<CameraPlugin>();
        addPlugin<PhysicsPlugin>();
        addPlugin<ScenePlugin>("assets/scenes/cube_chase.scene.json");
        addPlugin<CubeChasePlugin>();
    }
};

namespace onora {

auto createApplication(const std::filesystem::path&) -> Application* {
    return new ChaseApp();
}
}  // namespace onora
