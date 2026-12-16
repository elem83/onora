#pragma once

#include "runtime/application.hpp"

#include <memory>

extern auto onora::createApplication(int argc, char** argv) -> std::unique_ptr<onora::Application>;

#include "pal/runtime/path.hpp"

auto main(int argc, char** argv) -> int {
    auto p = onora::path::executablePath();
    std::cout << "executable path: " << p << "\n";
    auto app = onora::createApplication(argc, argv);
    return app->run();
}
