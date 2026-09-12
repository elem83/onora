#pragma once
#include <random>

struct Timer {
    float duration{1.0f};
    float elapsed{0.0f};
    bool repeating{false};
    bool finished{false};

    auto tick(float dt) -> bool {
        if (finished && !repeating) {
            return false;
        }
        elapsed += dt;
        if (elapsed < duration) {
            return false;
        }
        if (repeating) {
            elapsed = 0.0f;
        } else {
            finished = true;
        }
        return true;
    }
    auto reset() -> void {
        elapsed = 0.0f;
        finished = false;
    }
    [[nodiscard]] auto progress() const -> float {
        return duration > 0.0f ? elapsed / duration : 1.0f;
    }
};

struct Rng {
    std::mt19937 engine{std::random_device{}()};
    auto range(float lo, float hi) -> float {
        return std::uniform_real_distribution<float>(lo, hi)(engine);
    }
    auto range(int lo, int hi) -> int {
        return std::uniform_int_distribution<int>(lo, hi)(engine);
    }
    auto chance(float probability) -> bool {
        return std::bernoulli_distribution(probability)(engine);
    }
};
