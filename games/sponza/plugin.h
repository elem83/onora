#pragma once
#include "ecs/plugin.h"

struct SponzaPlugin : Plugin {
    void build(World& world, Schedule& schedule) override;
};
