#pragma once
#include <entt/entt.hpp>

struct World {
    entt::registry registry;
    template <typename T, typename... Args>
    T& emplaceResource(Args&&... args) {
        return registry.ctx().emplace<T>(std::forward<Args>(args)...);
    }
    template <typename T>
    T& resource() {
        return registry.ctx().get<T>();
    }
    template <typename T>
    const T& resource() const {
        return registry.ctx().get<T>();
    }
    template <typename T>
    T* tryResource() {
        return registry.ctx().find<T>();
    }
    template <typename T>
    bool hasResource() const {
        return registry.ctx().contains<T>();
    }
    template <typename T>
    void removeResource() {
        registry.ctx().erase<T>();
    }
};
