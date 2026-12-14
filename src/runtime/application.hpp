#pragma once

#include <cstdint>

#include <blutmond.hpp>
#include <filesystem>
#include <imgui.h>
#include <memory>
#include <string>

#include "runtime/runtime.hpp"

struct GLFWwindow;

namespace onora {

enum class AppMode : uint8_t {
    Standalone,
    Editor,
};

struct ApplicationConfig {
    std::string title = "Onora";
    std::filesystem::path initialScene = "assets/cube.gltf";
    gfx::Extent2D extent{.width = 1280, .height = 720};
    AppMode mode = AppMode::Standalone;
    bool validationLayers = false;
    bool headless = false;
    bool taa = false;
    std::filesystem::path screenshotPath;
    uint32_t maxFrames = 0;
};

class Application {
   public:
    explicit Application(ApplicationConfig config);
    virtual ~Application();
    Application(const Application&) = delete;
    auto operator=(const Application&) -> Application& = delete;
    Application(Application&&) = delete;
    auto operator=(Application&&) -> Application& = delete;

    virtual void onInit() {}
    virtual void onUpdate(float dt) {
        (void)dt;
    }
    virtual void onUi() {}
    virtual void onShutdown() {}

    auto run() -> int;

    auto runtime() -> Runtime&;
    auto runtime() const -> const Runtime&;
    auto window() -> GLFWwindow*;
    auto smoothedFrameMs() const -> float {
        return smoothedMs_;
    }

    auto panelTextureId() const -> ImTextureID;
    auto panelExtent() const -> gfx::Extent2D {
        return panelExtent_;
    }
    void setDesiredPanelExtent(gfx::Extent2D extent);
    void setRenderViewPaused(bool paused) {
        renderViewPaused_ = paused;
    }
    auto renderViewPaused() const -> bool {
        return renderViewPaused_;
    }

   private:
    struct EditorHostState;

    auto runStandalone() -> int;
    auto runEditor() -> int;

    ApplicationConfig config_;
    std::unique_ptr<EditorHostState> editorHost_;
    std::unique_ptr<Runtime> runtime_;
    gfx::Extent2D panelExtent_{.width = 960, .height = 540};
    gfx::Extent2D desiredPanelExtent_{.width = 960, .height = 540};
    bool renderViewPaused_ = false;
    float smoothedMs_ = 16.67F;
};

auto createApplication(int argc, char** argv) -> std::unique_ptr<Application>;

}  // namespace onora
