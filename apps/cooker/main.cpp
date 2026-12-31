#include "runtime/cooker.hpp"

#include <filesystem>
#include <print>
#include <string>
#include <vector>

namespace {

struct Args {
    std::vector<std::filesystem::path> inputs;
    onora::CookOptions options;
    bool help = false;
};

auto parse(int argc, char** argv) -> Args {
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            args.help = true;
        } else if (arg == "--cache-dir" && i + 1 < argc) {
            args.options.cacheDir = argv[++i];
        } else if (arg == "--max-size" && i + 1 < argc) {
            args.options.maxTextureSize = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (arg == "--prune-days" && i + 1 < argc) {
            args.options.pruneDays = std::stoi(argv[++i]);
        } else if (arg == "--verbose" || arg == "-v") {
            args.options.verbose = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::println(stderr, "onora_cook: unknown option '{}'", arg);
        } else {
            args.inputs.emplace_back(arg);
        }
    }
    return args;
}

}  // namespace

auto main(int argc, char** argv) -> int {
    const Args args = parse(argc, argv);
    if (args.help || args.inputs.empty()) {
        std::println("usage: onora_cook <scene.gltf|scene.fbx|dir>... [--cache-dir DIR] [--max-size N] [--prune-days N] [-v]");
        return args.help ? 0 : 2;
    }
    return onora::cookAssetTree(args.inputs, args.options);
}
