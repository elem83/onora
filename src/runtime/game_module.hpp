#pragma once

#include <filesystem>
#include <string>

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
        return handle_ != nullptr;
    }
    [[nodiscard]] auto path() const -> const std::filesystem::path& {
        return requestedPath_;
    }
    [[nodiscard]] auto resolvedPath() const -> const std::filesystem::path& {
        return resolvedPath_;
    }

   private:
    void* handle_ = nullptr;
    void (*unregisterFn_)(ScriptRegistry*) = nullptr;
    std::filesystem::path requestedPath_;
    std::filesystem::path resolvedPath_;
    std::filesystem::path shadowPath_;
};

}  // namespace onora
