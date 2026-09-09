#pragma once
#include "ecs/plugin.h"
#include "ecs/schedule.h"
#include "ecs/world.h"

#include <filesystem>
#include <memory>
#include <vector>

namespace onora {

struct AppContext;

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

   private:
    std::vector<std::unique_ptr<Plugin>> m_plugins;
    std::unique_ptr<AppContext> m_context;
};

auto createApplication(const std::filesystem::path& exeDir) -> Application*;

}  // namespace onora
