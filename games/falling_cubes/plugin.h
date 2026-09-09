#pragma once
#include "ecs/plugin.h"

struct FallingCubesPlugin : Plugin {
    void build(World& world, Schedule& schedule) override;
};
