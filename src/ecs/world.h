#pragma once
#include "ecs/entity.h"
#include "ecs/events.h"

#include <entt/entt.hpp>

struct World {
    entt::registry registry;
    template <typename T, typename... Args>
    auto emplaceResource(Args&&... args) -> T& {
        return registry.ctx().emplace<T>(std::forward<Args>(args)...);
    }
    template <typename T>
    auto resource() -> T& {
        return registry.ctx().get<T>();
    }
    template <typename T>
    [[nodiscard]] auto resource() const -> const T& {
        return registry.ctx().get<T>();
    }
    template <typename T>
    auto tryResource() -> T* {
        return registry.ctx().find<T>();
    }
    template <typename T>
    [[nodiscard]] auto hasResource() const -> bool {
        return registry.ctx().contains<T>();
    }
    template <typename T>
    auto removeResource() -> void {
        registry.ctx().erase<T>();
    }
    template <typename T>
    auto events() -> Events<T>& {
        if (!registry.ctx().contains<Events<T>>()) {
            registry.ctx().emplace<Events<T>>();
        }
        return registry.ctx().get<Events<T>>();
    }
    auto create() -> Entity {
        return Entity{&registry, registry.create()};
    }
    auto destroy(Entity e) -> void {
        e.destroy();
    }
};
