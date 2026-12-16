#pragma once

#include <filesystem>
#include "pal/runtime/game_module_imp.hpp"

namespace onora {

class ScriptRegistry;

class GameModule {
   public:
    GameModule() = default;
    ~GameModule();
    GameModule(const GameModule&) = delete;
    auto operator=(const GameModule&) -> GameModule& = delete;
    GameModule(GameModule&& other) noexcept;
    auto operator=(GameModule&& other) noexcept -> GameModule&;

    auto load(const std::filesystem::path& path, ScriptRegistry& registry) -> bool;
    void unload(ScriptRegistry& registry);
    auto reload(ScriptRegistry& registry) -> bool;

    [[nodiscard]] auto isLoaded() const -> bool {
        return imp.is_loaded();
    }
    [[nodiscard]] auto path() const -> const std::filesystem::path& {
        return requestedPath_;
    }
    [[nodiscard]] auto resolvedPath() const -> const std::filesystem::path& {
        return resolvedPath_;
    }

   private:
    onora::game_module::GameModuleImp imp;
    void (*unregisterFn_)(ScriptRegistry*) = nullptr;
    std::filesystem::path requestedPath_;
    std::filesystem::path resolvedPath_;
    std::filesystem::path shadowPath_;
};

}  // namespace onora
