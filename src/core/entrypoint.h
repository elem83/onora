#pragma once
#include "core/application.h"
#include "core/engine_cfg.h"

#include <filesystem>

extern auto onora::createApplication(const std::filesystem::path& exeDir) -> onora::Application*;

auto main(int argc, char** argv) -> int {
    auto exeDir = std::filesystem::weakly_canonical(argv[0]).parent_path();
    onora::EngineCfg::init(exeDir);
    auto* app = onora::createApplication(exeDir);
    int r = app->run();
    delete app;
    return r;
}
