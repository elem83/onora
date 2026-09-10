#pragma once
#include "ecs/plugin.h"

struct CubeChasePlugin : Plugin {
    void build(World& world, Schedule& schedule) override;
};
