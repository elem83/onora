#pragma once
#include <filesystem>

namespace onora {

struct EngineCfg {
    static auto init(const std::filesystem::path& exeDir) -> void;
    static inline std::filesystem::path resourcesPath;
    static inline std::filesystem::path shaderDir;
};

}  // namespace onora
