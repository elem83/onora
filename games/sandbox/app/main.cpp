#include <cstdint>
#include <cstdlib>

#include "runtime/application.hpp"
#include "runtime/entrypoint.hpp"

#if defined(ONORA_STATIC_GAME_MODULE)
#include "module/sandbox_scripts.hpp"
#endif

#include <GLFW/glfw3.h>
#include <filesystem>
#include <memory>
#include <print>
#include <string>
#include <string_view>
#include <vector>
#include <cmath>

namespace {

class SandboxGameApp final : public onora::Application {
   public:
    SandboxGameApp(onora::ApplicationConfig config, std::string moduleOverride,
                   std::vector<std::string> engineFlags)
        : onora::Application(std::move(config)), moduleOverride_(std::move(moduleOverride)),
          engineFlags_(std::move(engineFlags)) {}

    void onInit() override {
        auto& renderSettings = runtime().settings();
        for (size_t i = 0; i < engineFlags_.size(); ++i) {
            const std::string& flag = engineFlags_[i];
            if (flag == "--no-shadows") {
                renderSettings.noShadows = true;
            } else if (flag == "--no-gi" || flag == "--no-pgi") {
                renderSettings.noGi = true;
            } else if (flag == "--no-ao") {
                renderSettings.noAo = true;
            } else if (flag == "--no-ambient") {
                renderSettings.noAmbient = true;
            } else if (flag == "--hard-shadows") {
                renderSettings.hardShadows = true;
            } else if (flag == "--shadow-temporal") {
                renderSettings.shadowTemporal = true;
            } else if (flag == "--no-shadow-temporal") {
                renderSettings.noShadowTemporal = true;
            } else if (flag == "--fixed-exposure" && i + 1 < engineFlags_.size()) {
                const float ev = std::strtof(engineFlags_[++i].c_str(), nullptr);
                runtime().view().setFrozenExposure(std::exp2(ev));
            }
        }
#if defined(ONORA_STATIC_GAME_MODULE)
        onora::gameplay::registerSandboxScripts();
#else
        if (!moduleOverride_.empty()) {
            (void)runtime().loadGameModule(moduleOverride_);
        } else if (!runtime().gameModule().isLoaded()) {
            (void)runtime().loadGameModule(SANDBOX_GAME_MODULE_NAME);
        }
#endif
        const std::filesystem::path inputCfg{"assets/input.json"};
        if (std::filesystem::exists(inputCfg)) {
            if (const auto res = runtime().input().loadConfig(inputCfg); !res) {
                std::println("sandbox_game: failed to load '{}': {}", inputCfg.string(), res.error());
            }
        }
        runtime().input().setContextEnabled("Gameplay", true);
        runtime().input().setContextEnabled("Paused", false);
        std::println(
            "sandbox_game: started (WASD move, Shift sprint, Space jump, LMB fire, RMB/Lock look, R reset, Esc "
            "pause/unlock)");
    }

    void onUpdate(const float dt) override {
        (void)dt;
        auto& input = runtime().input();
        if (input.isActionPressed("Quit")) {
            if (GLFWwindow* win = window(); win != nullptr) {
                glfwSetWindowShouldClose(win, GLFW_TRUE);
            }
        }
    }

    void onShutdown() override {
        std::println("sandbox_game: shutdown");
    }

   private:
    std::string moduleOverride_;
    std::vector<std::string> engineFlags_;
};

}  // namespace

namespace onora {

auto createApplication(int argc, char** argv) -> std::unique_ptr<Application> {
    ApplicationConfig config{
        .title = "Onora - Sandbox Game",
        .initialScene = "assets/scenes/sandbox.scene.json",
        .extent = {.width = 1280, .height = 720},
        .mode = AppMode::Standalone,
    };
    std::string moduleOverride;
    std::vector<std::string> engineFlags;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--scene" && i + 1 < argc) {
            config.initialScene = argv[++i];
        } else if (arg == "--module" && i + 1 < argc) {
            moduleOverride = argv[++i];
        } else if (arg == "--frames" && i + 1 < argc) {
            config.maxFrames = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--screenshot" && i + 1 < argc) {
            config.screenshotPath = argv[++i];
            config.headless = true;
        } else if (arg == "--headless") {
            config.headless = true;
        } else if (arg == "--validation") {
            config.validationLayers = true;
        } else if (arg == "--taa") {
            config.taa = true;
        } else if (arg == "--no-taa") {
            config.taa = false;
        } else {
            engineFlags.push_back(std::string{arg});
        }
    }

    return std::make_unique<SandboxGameApp>(std::move(config), std::move(moduleOverride), std::move(engineFlags));
}

}  // namespace onora
