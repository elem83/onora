#pragma once
#include "ecs/plugin.h"
#include "ecs/schedule.h"
#include "ecs/world.h"
#include "scene/scene_file.h"
#include "scene/scene_manager.h"

#include <filesystem>
#include <memory>
#include <vector>

namespace onora {

struct AppContext;

enum class PlayMode { Playing, Editing };

class Application {
   public:
    Application();
    virtual ~Application();

    virtual auto onInit() -> void {}
    virtual auto onShutdown() -> void {}
    auto run() -> int;

    World world;
    Schedule schedule;

    template <typename T, typename... A>
    auto addPlugin(A&&... args) -> T& {
        auto p = std::make_unique<T>(std::forward<A>(args)...);
        T& ref = *p;
        m_plugins.push_back(std::move(p));
        return ref;
    }
    auto addPlugin(std::unique_ptr<Plugin> p) -> void {
        m_plugins.push_back(std::move(p));
    }

    auto getContext() -> AppContext&;

    auto playMode() const -> PlayMode {
        return m_playMode;
    }
    auto isPlaying() const -> bool {
        return m_playMode == PlayMode::Playing;
    }
    auto isPaused() const -> bool {
        return m_paused;
    }
    auto enterEditMode() -> void;
    auto beginPlay() -> void;
    auto endPlay() -> void;
    auto requestPlay() -> void {
        m_playRequested = true;
    }
    auto requestStop() -> void {
        m_stopRequested = true;
    }
    auto setPaused(bool paused) -> void;
    auto setSimulateInEdit(bool simulate) -> void {
        m_simulateInEdit = simulate;
    }

   private:
    auto resetClock() -> void;
    auto restoreEditSnapshot() -> bool;

    std::vector<std::unique_ptr<Plugin>> m_plugins;
    std::unique_ptr<AppContext> m_context;
    PlayMode m_playMode{PlayMode::Playing};
    bool m_paused{false};
    bool m_simulateInEdit{false};
    bool m_playRequested{false};
    bool m_stopRequested{false};
    std::vector<SceneSnapshot> m_editSnapshots;
    std::string m_snapshotActivePath;
    bool m_hasSnapshot{false};
    float m_accumulator{0.0f};
    bool m_firstFrame{true};
};

auto createApplication(const std::filesystem::path& exeDir) -> Application*;

}  // namespace onora
