#pragma once
#include <entt/entt.hpp>
#include <functional>
#include <map>
#include <vector>

enum class Stage { Startup, PreUpdate, Update, PostUpdate, FixedUpdate, Render };

using System = std::function<void(entt::registry&)>;

class Schedule {
   public:
    void addSystem(Stage stage, System sys) {
        m_systems[stage].emplace_back(std::move(sys));
    }
    void addSystem(System sys) {
        addSystem(Stage::Update, std::move(sys));
    }
    void runStage(entt::registry& reg, Stage stage) const {
        auto it = m_systems.find(stage);
        if (it == m_systems.end())
            return;
        for (auto& s : it->second)
            s(reg);
    }
    void run(entt::registry& reg) const {
        runStage(reg, Stage::Update);
    }
    void clear() {
        m_systems.clear();
    }
    void clearStage(Stage s) {
        m_systems.erase(s);
    }

   private:
    std::map<Stage, std::vector<System>> m_systems;
};
