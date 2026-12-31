#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "scene/gltf_loader.hpp"

namespace onora {

inline constexpr const char* kGreyboxBoxAsset = "builtin://box";
inline constexpr const char* kGreyboxRampAsset = "builtin://ramp";

[[nodiscard]] auto isBuiltinMeshAsset(std::string_view path) -> bool;
[[nodiscard]] auto loadBuiltinCpuScene(const std::filesystem::path& path, std::string& error) -> std::optional<CpuScene>;

}  // namespace onora
