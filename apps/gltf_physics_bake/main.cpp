#include <cstdint>
#include <filesystem>
#include <print>
#include <string>
#include <vector>

#include "runtime/physics_bake.hpp"

namespace {

struct Args {
    std::vector<std::filesystem::path> inputs;
    onora::PhysicsBakeOptions options;
    bool help = false;
};

auto parse(int argc, char** argv) -> Args {
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            args.help = true;
        } else if (arg == "--cell" && i + 1 < argc) {
            args.options.cellSize = std::stof(argv[++i]);
        } else if (arg == "--max-triangles" && i + 1 < argc) {
            args.options.maxTriangles = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (arg == "--out" && i + 1 < argc) {
            args.options.outputDir = argv[++i];
        } else if (arg == "--verbose" || arg == "-v") {
            args.options.verbose = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::println(stderr, "gltf_physics_bake: unknown option '{}'", arg);
        } else {
            args.inputs.emplace_back(arg);
        }
    }
    return args;
}

}

auto main(int argc, char** argv) -> int {
    Args args = parse(argc, argv);
    if (args.help || args.inputs.empty()) {
        std::println(
            "usage: gltf_physics_bake <scene.gltf|scene.glb|scene.fbx>... [--cell N] [--max-triangles N] [--out DIR] [-v]");
        return args.help ? 0 : 2;
    }
    args.options.verbose = true;
    uint32_t failed = 0;
    for (const std::filesystem::path& input : args.inputs) {
        auto stats = onora::bakePhysicsShape(input, args.options);
        if (!stats) {
            std::println(stderr, "gltf_physics_bake: bake failed for '{}': {}", input.string(), stats.error());
            ++failed;
        }
    }
    std::println("gltf_physics_bake: {} input(s), {} baked, {} failed", args.inputs.size(),
                 args.inputs.size() - failed, failed);
    return failed == 0 ? 0 : 1;
}
