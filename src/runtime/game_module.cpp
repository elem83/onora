#include "runtime/game_module.hpp"
#include "runtime/script.hpp"

#include "pal/runtime/path.hpp"

#include <array>
#include <atomic>
#include <string>
#include <string_view>
#include <print>
#include <utility>
#include <vector>


namespace onora {

namespace {

auto nextShadowCounter() -> uint64_t {
    static std::atomic<uint64_t> counter{0};
    return counter.fetch_add(1U, std::memory_order_relaxed);
}

auto executableDir() -> std::filesystem::path {
    return onora::path::executablePath().parent_path();
}

auto platformModuleFilename(const std::filesystem::path& requested) -> std::filesystem::path {
#if defined(__APPLE__)
    constexpr std::string_view suffix = ".dylib";
#elif defined(_WIN32)
    constexpr std::string_view suffix = ".dll";
#else
    constexpr std::string_view suffix = ".so";
#endif
    std::string stem = requested.filename().stem().string();
#if defined(_WIN32)
    if (stem.starts_with("lib")) {
        stem.erase(0, 3);
    }
#endif
    return std::filesystem::path(stem + std::string{suffix});
}

auto resolveModulePath(const std::filesystem::path& requested) -> std::filesystem::path {
    if (requested.empty()) {
        return {};
    }
    std::error_code ec;
    if (std::filesystem::exists(requested, ec)) {
        return requested;
    }
    const std::filesystem::path exeDir = executableDir();
    const std::filesystem::path filename = requested.filename();
    const std::filesystem::path platformFilename = platformModuleFilename(requested);
    std::vector<std::filesystem::path> candidates;
    if (!exeDir.empty()) {
        candidates.push_back(exeDir / requested);
        candidates.push_back(exeDir / filename);
        candidates.push_back(exeDir / platformFilename);
    }
    candidates.push_back(std::filesystem::path("build") / requested);
    candidates.push_back(std::filesystem::path("build") / filename);
    candidates.push_back(std::filesystem::path("build") / platformFilename);
    candidates.push_back(platformFilename);

    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate, ec)) {
            return candidate;
        }
    }
    return requested;
}

}  // namespace

GameModule::~GameModule() {
    if (imp.is_loaded()) {
        imp.unload();
    }
    if (!shadowPath_.empty()) {
        std::error_code ec;
        std::filesystem::remove(shadowPath_, ec);
        shadowPath_.clear();
    }
}

GameModule::GameModule(GameModule&& other) noexcept
    : imp(std::exchange(other.imp, {})),
      unregisterFn_(std::exchange(other.unregisterFn_, nullptr)),
      requestedPath_(std::move(other.requestedPath_)),
      resolvedPath_(std::move(other.resolvedPath_)),
      shadowPath_(std::move(other.shadowPath_)) {
        other.imp = {};
}

auto GameModule::operator=(GameModule&& other) noexcept -> GameModule& {
    if (this != &other) {
        if (imp.is_loaded()) {
            imp.unload();
        }
        if (!shadowPath_.empty()) {
            std::error_code ec;
            std::filesystem::remove(shadowPath_, ec);
        }
        imp = std::exchange(other.imp, {});
        unregisterFn_ = std::exchange(other.unregisterFn_, nullptr);
        requestedPath_ = std::move(other.requestedPath_);
        resolvedPath_ = std::move(other.resolvedPath_);
        shadowPath_ = std::move(other.shadowPath_);
    }
    return *this;
}

auto GameModule::load(const std::filesystem::path& path, ScriptRegistry& registry) -> bool {
    unload(registry);
    if (path.empty()) {
        return false;
    }

    const std::filesystem::path resolved = resolveModulePath(path);
    std::filesystem::path loadTarget = resolved;
    std::filesystem::path createdShadow;

    std::error_code ec;
    if (std::filesystem::exists(resolved, ec)) {
        const uint64_t seq = nextShadowCounter();
        const std::filesystem::path shadowDir = std::filesystem::temp_directory_path(ec);
        if (!ec) {
            const std::string shadowName =
                "onora_mod_" + std::to_string(onora::game_module::getpid()) + "_" + std::to_string(seq) + "_" +
                resolved.filename().string();
            const std::filesystem::path candidate = shadowDir / shadowName;
            if (std::filesystem::copy_file(resolved, candidate, std::filesystem::copy_options::overwrite_existing, ec)) {
                loadTarget = candidate;
                createdShadow = candidate;
            }
        }
    }

    if (!imp.load(loadTarget)) {
        imp.unload();
        if (!createdShadow.empty()) {
            std::filesystem::remove(createdShadow, ec);
        }
        return false;
    }

    using RegisterFn = void (*)(ScriptRegistry*);
    auto* regFn = reinterpret_cast<RegisterFn>(imp.get_sym("onoraRegisterModule"));
    auto* unregFn = reinterpret_cast<RegisterFn>(imp.get_sym("onoraUnregisterModule"));
    if (regFn == nullptr) {
        std::println(stderr, "onora: module '{}' missing symbol 'onoraRegisterModule'", resolved.string());
        imp.unload();
        if (!createdShadow.empty()) {
            std::filesystem::remove(createdShadow, ec);
        }
        return false;
    }

    regFn(&registry);
    unregisterFn_ = unregFn;
    requestedPath_ = path;
    resolvedPath_ = resolved;
    shadowPath_ = std::move(createdShadow);
    std::println("onora: loaded game module '{}'", resolved.string());
    return true;
}

void GameModule::unload(ScriptRegistry& registry) {
    if (!imp.is_loaded()) {
        return;
    }
    if (unregisterFn_ != nullptr) {
        unregisterFn_(&registry);
    }
    imp.unload();
    unregisterFn_ = nullptr;
    if (!shadowPath_.empty()) {
        std::error_code ec;
        std::filesystem::remove(shadowPath_, ec);
        shadowPath_.clear();
    }
}

auto GameModule::reload(ScriptRegistry& registry) -> bool {
    if (requestedPath_.empty()) {
        return false;
    }
    const std::filesystem::path pathCopy = requestedPath_;
    return load(pathCopy, registry);
}

}  // namespace onora
