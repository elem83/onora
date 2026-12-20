#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "runtime/materials/graph.hpp"
#include "runtime/scene_file.hpp"

namespace onora::materials {

struct CompileError {
    uint64_t guid = 0;
    std::string message;
};

struct CompileStats {
    uint32_t uniformBytes = 0;
    uint32_t textureSamples = 0;
    uint32_t nodeCount = 0;
    uint32_t emittedNodeCount = 0;
    float compileMs = 0.0F;
};

struct CompiledVariant {
    std::string source;
    std::vector<SceneShaderParam> params;
    std::vector<SceneShaderTexture> textures;
    std::vector<SceneShaderFeature> features;
    uint64_t variantHash = 0;
    CompileStats stats;
};

auto compileMaterialGraph(const MaterialGraph& graph) -> std::expected<CompiledVariant, std::vector<CompileError>>;

}
