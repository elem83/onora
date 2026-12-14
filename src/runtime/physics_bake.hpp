#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace onora {

void ensureJoltInitialized();

struct PhysicsBakeOptions {
    float cellSize = 0.30F;
    uint32_t maxTriangles = 120000;
    std::filesystem::path outputDir = "cache/physics";
    bool verbose = false;
    std::function<void(float, std::string_view)> progress;
};

struct PhysicsBakeStats {
    uint32_t sourceTriangles = 0;
    uint32_t bakedTriangles = 0;
    uint32_t bakedVertices = 0;
    float cellSizeUsed = 0.0F;
    double seconds = 0.0;
    std::filesystem::path outputPath;
    std::filesystem::path previewPath;
};

auto bakedPhysicsPath(const std::string& assetPath, const std::filesystem::path& outputDir) -> std::filesystem::path;

auto bakedPreviewPath(const std::string& assetPath, const std::filesystem::path& outputDir) -> std::filesystem::path;

auto bakePhysicsShape(const std::filesystem::path& gltfPath, const PhysicsBakeOptions& options)
    -> std::expected<PhysicsBakeStats, std::string>;

}
