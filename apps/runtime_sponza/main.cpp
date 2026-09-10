#include "core/entrypoint.h"
#include "games/sponza/plugin.h"
#include "plugins/camera_plugin.h"
#include "plugins/render_plugin.h"
#include "plugins/scene_plugin.h"

class SponzaApp : public onora::Application {
   public:
    void onInit() override {
        addPlugin<RenderPlugin>();
        addPlugin<CameraPlugin>();
        addPlugin<ScenePlugin>("assets/scenes/sponza.scene.json");
        addPlugin<SponzaPlugin>();
    }
};

namespace onora {
auto createApplication(const std::filesystem::path&) -> Application* {
    return new SponzaApp();
}
}  // namespace onora
