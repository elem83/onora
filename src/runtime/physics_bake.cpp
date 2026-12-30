#include "runtime/physics_bake.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <glm/glm.hpp>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/RegisterTypes.h>

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include <blutmond.hpp>
#include <print>
#include <scene/fbx_loader.hpp>

namespace onora {

void ensureJoltInitialized() {
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

namespace {

auto mangledAssetName(const std::string& assetPath) -> std::string {
    std::string mangled;
    mangled.reserve(assetPath.size());
    for (const char ch : assetPath) {
        mangled.push_back(ch == '/' || ch == '\\' ? '_' : ch);
    }
    return mangled;
}

auto reportProgress(const PhysicsBakeOptions& options, const float fraction, const std::string_view stage) -> void {
    if (options.progress) {
        options.progress(fraction, stage);
    }
}

}

auto bakedPhysicsPath(const std::string& assetPath, const std::filesystem::path& outputDir) -> std::filesystem::path {
    return outputDir / (mangledAssetName(assetPath) + ".joltbin");
}

auto bakedPreviewPath(const std::string& assetPath, const std::filesystem::path& outputDir) -> std::filesystem::path {
    return outputDir / (mangledAssetName(assetPath) + ".preview.gltf");
}

namespace {

struct CellKey {
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
    auto operator==(const CellKey& other) const -> bool = default;
};

struct CellKeyHash {
    auto operator()(const CellKey& key) const noexcept -> size_t {
        size_t h = static_cast<size_t>(static_cast<uint32_t>(key.x)) * 0x9E3779B97F4A7C15ULL;
        h ^= static_cast<size_t>(static_cast<uint32_t>(key.y)) * 0xC2B2AE3D27D4EB4FULL;
        h ^= static_cast<size_t>(static_cast<uint32_t>(key.z)) * 0x165667B19E3779F9ULL;
        h ^= h >> 29U;
        return h;
    }
};

struct DecimatedMesh {
    std::vector<glm::vec3> vertices;
    std::vector<uint32_t> indices;
};

auto decimateByClustering(const std::vector<glm::vec3>& positions, const std::vector<uint32_t>& indices,
                          const float cellSize) -> DecimatedMesh {
    std::unordered_map<CellKey, uint32_t, CellKeyHash> cellToCluster;
    cellToCluster.reserve(positions.size() / 2 + 1);
    std::vector<glm::vec3> sums;
    std::vector<uint32_t> counts;
    sums.reserve(positions.size() / 2 + 1);
    counts.reserve(positions.size() / 2 + 1);
    std::vector<uint32_t> vertCluster(positions.size(), 0);

    const auto invCell = 1.0F / std::max(cellSize, 1e-5F);
    for (size_t i = 0; i < positions.size(); ++i) {
        const glm::vec3& p = positions[i];
        const CellKey key{static_cast<int32_t>(std::floor(p.x * invCell)),
                          static_cast<int32_t>(std::floor(p.y * invCell)),
                          static_cast<int32_t>(std::floor(p.z * invCell))};
        const auto it = cellToCluster.find(key);
        uint32_t cluster = 0;
        if (it == cellToCluster.end()) {
            cluster = static_cast<uint32_t>(sums.size());
            cellToCluster.emplace(key, cluster);
            sums.push_back(glm::vec3{0.0F});
            counts.push_back(0);
        } else {
            cluster = it->second;
        }
        vertCluster[i] = cluster;
        sums[cluster] += p;
        counts[cluster] += 1;
    }

    DecimatedMesh out;
    out.vertices.reserve(sums.size());
    for (size_t i = 0; i < sums.size(); ++i) {
        out.vertices.push_back(sums[i] / static_cast<float>(std::max(counts[i], 1U)));
    }
    out.indices.reserve(indices.size());
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t a = vertCluster[indices[i]];
        const uint32_t b = vertCluster[indices[i + 1]];
        const uint32_t c = vertCluster[indices[i + 2]];
        if (a == b || b == c || a == c) {
            continue;
        }
        const glm::vec3 ab = out.vertices[b] - out.vertices[a];
        const glm::vec3 ac = out.vertices[c] - out.vertices[a];
        if (glm::dot(glm::cross(ab, ac), glm::cross(ab, ac)) < 1e-12F) {
            continue;
        }
        out.indices.push_back(a);
        out.indices.push_back(b);
        out.indices.push_back(c);
    }
    return out;
}

auto writePreviewGltf(const DecimatedMesh& decimated, const std::string& assetPath,
                      const std::filesystem::path& outputDir, const std::string_view suffix = ".preview")
    -> std::expected<std::filesystem::path, std::string> {
    const std::filesystem::path binPath = outputDir / (mangledAssetName(assetPath) + std::string{suffix} + ".bin");
    const std::filesystem::path gltfPath = outputDir / (mangledAssetName(assetPath) + std::string{suffix} + ".gltf");

    glm::vec3 boundsMin = decimated.vertices.empty() ? glm::vec3{0.0F} : decimated.vertices.front();
    glm::vec3 boundsMax = boundsMin;
    for (const glm::vec3& p : decimated.vertices) {
        boundsMin = glm::min(boundsMin, p);
        boundsMax = glm::max(boundsMax, p);
    }

    std::ofstream bin(binPath, std::ios::binary);
    if (!bin) {
        return std::unexpected(std::string{"cannot write '"} + binPath.string() + "'");
    }
    for (const glm::vec3& p : decimated.vertices) {
        bin.write(reinterpret_cast<const char*>(&p), sizeof(glm::vec3));
    }
    for (const uint32_t idx : decimated.indices) {
        bin.write(reinterpret_cast<const char*>(&idx), sizeof(uint32_t));
    }
    if (!bin.good()) {
        return std::unexpected(std::string{"failed writing '"} + binPath.string() + "'");
    }
    bin.close();

    const size_t positionBytes = decimated.vertices.size() * sizeof(glm::vec3);
    const size_t indexBytes = decimated.indices.size() * sizeof(uint32_t);
    const std::string binName = binPath.filename().string();
    const std::string json = std::format(
        R"json({{
  "asset": {{"version": "2.0", "generator": "gltf_physics_bake"}},
  "scene": 0,
  "scenes": [{{"nodes": [0]}}],
  "nodes": [{{"mesh": 0}}],
  "meshes": [{{"primitives": [{{"attributes": {{"POSITION": 0}}, "indices": 1}}]}}],
  "accessors": [
    {{"bufferView": 0, "componentType": 5126, "count": {}, "type": "VEC3", "min": [{}, {}, {}], "max": [{}, {}, {}]}},
    {{"bufferView": 1, "componentType": 5125, "count": {}, "type": "SCALAR"}}
  ],
  "bufferViews": [
    {{"buffer": 0, "byteOffset": 0, "byteLength": {}, "target": 34962}},
    {{"buffer": 0, "byteOffset": {}, "byteLength": {}, "target": 34963}}
  ],
  "buffers": [{{"uri": "{}", "byteLength": {}}}]
}})json",
        decimated.vertices.size(), boundsMin.x, boundsMin.y, boundsMin.z, boundsMax.x, boundsMax.y, boundsMax.z,
        decimated.indices.size(), positionBytes, positionBytes, indexBytes, binName, positionBytes + indexBytes);

    std::ofstream out(gltfPath, std::ios::binary);
    if (!out) {
        return std::unexpected(std::string{"cannot write '"} + gltfPath.string() + "'");
    }
    out << json;
    if (!out.good()) {
        return std::unexpected(std::string{"failed writing '"} + gltfPath.string() + "'");
    }
    return gltfPath;
}

}

auto bakePhysicsShape(const std::filesystem::path& gltfPath, const PhysicsBakeOptions& options)
    -> std::expected<PhysicsBakeStats, std::string> {
    const auto t0 = std::chrono::steady_clock::now();

    reportProgress(options, 0.02F, "Loading glTF");
    auto cpu = loadScene(gltfPath);
    if (!cpu) {
        return std::unexpected(cpu.error());
    }

    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;
    uint32_t sourceTriangles = 0;
    for (const CpuEntity& ce : cpu->entities) {
        if (ce.meshGroupIndex >= cpu->meshGroups.size()) {
            continue;
        }
        const MeshInput& mesh = cpu->meshGroups[ce.meshGroupIndex].mesh;
        const uint32_t base = static_cast<uint32_t>(positions.size());
        for (const glm::vec3& p : mesh.positions) {
            positions.push_back(glm::vec3{ce.world * glm::vec4{p, 1.0F}});
        }
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            indices.push_back(base + mesh.indices[i]);
            indices.push_back(base + mesh.indices[i + 1]);
            indices.push_back(base + mesh.indices[i + 2]);
            sourceTriangles += 1;
        }
    }
    if (positions.empty() || indices.empty()) {
        return std::unexpected(std::string{"no triangles in '"} + gltfPath.string() + "'");
    }

    reportProgress(options, 0.15F, std::format("Decimating {} triangles", sourceTriangles));
    float cellSize = std::max(options.cellSize, 1e-4F);
    DecimatedMesh decimated = decimateByClustering(positions, indices, cellSize);
    for (uint32_t iter = 0; iter < 10 && decimated.indices.size() / 3 > options.maxTriangles; ++iter) {
        cellSize *= 1.6F;
        reportProgress(options, 0.15F + 0.05F * static_cast<float>(iter + 1),
                       std::format("Decimating (cell {:.2f} m)", cellSize));
        decimated = decimateByClustering(positions, indices, cellSize);
    }
    if (decimated.indices.empty()) {
        return std::unexpected(std::string{"decimation produced no triangles for '"} + gltfPath.string() + "'");
    }

    reportProgress(options, 0.70F, "Building mesh shape");
    ensureJoltInitialized();

    JPH::VertexList vertices;
    vertices.reserve(decimated.vertices.size());
    for (const glm::vec3& p : decimated.vertices) {
        vertices.push_back(JPH::Float3(p.x, p.y, p.z));
    }
    JPH::IndexedTriangleList triangles;
    triangles.reserve(decimated.indices.size() / 3);
    for (size_t i = 0; i + 2 < decimated.indices.size(); i += 3) {
        triangles.push_back(JPH::IndexedTriangle(decimated.indices[i], decimated.indices[i + 1],
                                                 decimated.indices[i + 2], 0));
    }

    JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) {
        return std::unexpected(std::string{"MeshShape creation failed for '"} + gltfPath.string() +
                               "': " + result.GetError().c_str());
    }
    const JPH::ShapeRefC shape = result.Get();

    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    JPH::StreamOutWrapper streamOut(stream);
    shape->SaveBinaryState(streamOut);
    if (!stream.good() && !stream.eof()) {
        return std::unexpected(std::string{"failed to serialize shape for '"} + gltfPath.string() + "'");
    }

    const std::filesystem::path outPath = bakedPhysicsPath(gltfPath.string(), options.outputDir);
    if (outPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
        if (ec) {
            return std::unexpected(std::string{"cannot create '"} + outPath.parent_path().string() +
                                   "': " + ec.message());
        }
    }
    reportProgress(options, 0.85F, "Writing baked shape");
    std::ofstream out(outPath, std::ios::binary);
    if (!out) {
        return std::unexpected(std::string{"cannot write '"} + outPath.string() + "'");
    }
    out.write("ONP1", 4);
    out << stream.rdbuf();
    if (!out.good()) {
        return std::unexpected(std::string{"failed writing '"} + outPath.string() + "'");
    }
    out.close();

    reportProgress(options, 0.92F, "Writing preview mesh");
    auto preview = writePreviewGltf(decimated, gltfPath.string(), options.outputDir);
    if (!preview) {
        return std::unexpected(preview.error());
    }

    PhysicsBakeStats stats;
    stats.sourceTriangles = sourceTriangles;
    stats.bakedTriangles = static_cast<uint32_t>(decimated.indices.size() / 3);
    stats.bakedVertices = static_cast<uint32_t>(decimated.vertices.size());
    stats.cellSizeUsed = cellSize;
    stats.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    stats.outputPath = outPath;
    stats.previewPath = *preview;
    reportProgress(options, 1.0F, "Done");

    if (options.verbose) {
        std::println("gltf_physics_bake: baked '{}' -> '{}': {} source triangles, {} baked triangles, {} vertices, "
                     "cell {:.3f} m, {:.2f}s",
                     gltfPath.string(), outPath.string(), stats.sourceTriangles, stats.bakedTriangles,
                      stats.bakedVertices, stats.cellSizeUsed, stats.seconds);
    }
    return stats;
}

}
