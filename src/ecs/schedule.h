#pragma once
#include <cstdint>

#include <entt/entt.hpp>
#include <functional>
#include <map>
#include <vector>

enum class Stage : std::uint8_t {
    Startup,      // NOLINT(readability-identifier-naming)
    PreUpdate,    // NOLINT(readability-identifier-naming)
    Update,       // NOLINT(readability-identifier-naming)
    PostUpdate,   // NOLINT(readability-identifier-naming)
    FixedUpdate,  // NOLINT(readability-identifier-naming)
    Render        // NOLINT(readability-identifier-naming)
};

using System = std::function<void(entt::registry&)>;

class Schedule {
   public:
    auto addSystem(Stage stage, System sys) -> void {
        m_systems[stage].emplace_back(std::move(sys));
    }
    auto addSystem(System sys) -> void {
        addSystem(Stage::Update, std::move(sys));
    }
    auto runStage(entt::registry& reg, Stage stage) const -> void {
        auto it = m_systems.find(stage);
        if (it == m_systems.end()) {
            return;
        }
        for (auto& s : it->second) {
            s(reg);
        }
    }
    auto run(entt::registry& reg) const -> void {
        runStage(reg, Stage::Update);
    }
    auto clear() -> void {
        m_systems.clear();
    }
    auto clearStage(Stage s) -> void {
        m_systems.erase(s);
    }

   private:
    std::map<Stage, std::vector<System>> m_systems;
};
