#include "core/entrypoint.h"
#include "plugins/camera_plugin.h"
#include "plugins/render_plugin.h"
#include "plugins/scene_plugin.h"

class EditorApp : public onora::Application {
   public:
    void onInit() override {
        addPlugin<RenderPlugin>();
        addPlugin<CameraPlugin>();
        addPlugin<ScenePlugin>("assets/scenes/sponza.scene.json");
    }
};

namespace onora {
auto createApplication(const std::filesystem::path&) -> Application* {
    return new EditorApp();
}
}  // namespace onora
