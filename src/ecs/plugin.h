#pragma once
#include "ecs/schedule.h"
#include "ecs/world.h"

struct Plugin {
    virtual ~Plugin() = default;
    virtual void build(World& world, Schedule& schedule) = 0;
};
