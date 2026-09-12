#pragma once
#include <entt/entt.hpp>

struct Time {
    float dt{0.0f};
    float elapsed{0.0f};
    uint64_t tick{0};
};

struct FixedTime {
    float dt{1.0f / 60.0f};
    float accumulator{0.0f};
};

struct MouseCaptured {
    bool captured{true};
};
struct ShouldExit {
    bool exit{false};
};
struct SimPaused {
    bool paused{false};
};
