#include "runtime/cooker.hpp"

#include <algorithm>
#include <blutmond.hpp>
#include <cctype>
#include <format>
#include <print>
#include <system_error>
#include <vector>

namespace onora {
namespace {

auto isSceneFile(const std::filesystem::path& path) -> bool {
    std::string ext = path.extension().string();
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".gltf" || ext == ".glb" || ext == ".fbx";
}

// expands directories recursively; files are taken as-is. results are sorted so a cook is reproducible.
void collectScenes(const std::filesystem::path& input, std::vector<std::string>& out) {
    std::error_code ec;
    if (std::filesystem::is_directory(input, ec)) {
        std::vector<std::filesystem::path> found;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(input, ec)) {
            if (entry.is_regular_file() && isSceneFile(entry.path())) {
                found.push_back(entry.path());
            }
        }
        std::ranges::sort(found);
        for (const auto& path : found) {
            out.push_back(path.string());
        }
        return;
    }
    if (isSceneFile(input)) {
        out.push_back(input.string());
        return;
    }
    std::println(stderr, "onora_cook: skipping '{}': not a .gltf, .glb, or .fbx", input.string());
}

}  // namespace

auto cookAssetTree(std::span<const std::filesystem::path> inputs, const CookOptions& options) -> int {
    std::vector<std::string> scenes;
    for (const auto& input : inputs) {
        collectScenes(input, scenes);
    }
    if (scenes.empty()) {
        std::println(stderr, "onora_cook: no scenes found in the given inputs");
        return 2;
    }
    if (options.verbose) {
        for (const std::string& scene : scenes) {
            std::println("  {}", scene);
        }
    }

    const scene::CookStats stats =
        scene::cookTextures(scenes, options.maxTextureSize, options.cacheDir, options.pruneDays);
    std::println("onora_cook: {} scene(s): {} texture(s) encoded, {} skipped, {} failed, {} pruned, {:.1f}s",
                 scenes.size(), stats.encoded, stats.skipped, stats.failed, stats.pruned, stats.seconds);
    return stats.failed == 0 ? 0 : 1;
}

}  // namespace onora
