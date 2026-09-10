#pragma once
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
};
