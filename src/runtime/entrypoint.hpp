#pragma once

#include "runtime/application.hpp"

#include <memory>

extern auto onora::createApplication(int argc, char** argv) -> std::unique_ptr<onora::Application>;

auto main(int argc, char** argv) -> int {
    auto app = onora::createApplication(argc, argv);
    return app->run();
}
