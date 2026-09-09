#include "core/engine_cfg.h"

#include <stdexcept>

namespace onora {

auto EngineCfg::init(const std::filesystem::path& exeDir) -> void {
    if (std::filesystem::exists(exeDir / "assets")) {
        resourcesPath = std::filesystem::weakly_canonical(exeDir / "assets");
    } else if (std::filesystem::exists(exeDir / ".." / "assets")) {
        resourcesPath = std::filesystem::weakly_canonical(exeDir / ".." / "assets");
    } else if (std::filesystem::exists(std::filesystem::current_path() / "assets")) {
        resourcesPath = std::filesystem::weakly_canonical(std::filesystem::current_path() / "assets");
    } else {
        throw std::runtime_error("EngineCfg::init: Failed to locate assets directory");
    }

    if (std::filesystem::exists(exeDir / "shaders")) {
        shaderDir = std::filesystem::weakly_canonical(exeDir / "shaders");
    } else if (std::filesystem::exists(exeDir / ".." / "shaders")) {
        shaderDir = std::filesystem::weakly_canonical(exeDir / ".." / "shaders");
    } else if (std::filesystem::exists(exeDir / ".." / "build_o3" / "shaders")) {
        shaderDir = std::filesystem::weakly_canonical(exeDir / ".." / "build_o3" / "shaders");
    } else if (std::filesystem::exists(std::filesystem::current_path() / "build_o3" / "shaders")) {
        shaderDir = std::filesystem::weakly_canonical(std::filesystem::current_path() / "build_o3" / "shaders");
    } else {
        throw std::runtime_error("EngineCfg::init: Failed to locate shaders directory");
    }
}

}  // namespace onora
