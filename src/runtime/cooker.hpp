#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace onora {

struct CookOptions {
    std::filesystem::path cacheDir = "cache/textures";
    uint32_t maxTextureSize = 2048;
    int pruneDays = 30;   // stale blobs older than this are removed; <= 0 disables
    bool verbose = false;
};

// Encodes the textures of every scene under `inputs` (files or directories, *.gltf / *.glb) into the
// BC cache. No Vulkan device is created, so this runs on a build machine or in CI.
//
// Returns the process exit code: 0 when every scene cooked, 1 when any failed. A scene that fails is
// reported and skipped so one broken asset does not hide the rest.
auto cookAssetTree(std::span<const std::filesystem::path> inputs, const CookOptions& options) -> int;

}  // namespace onora
