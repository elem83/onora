#pragma once
#include <entt/entt.hpp>

struct Entity {
    entt::registry* registry{nullptr};
    entt::entity id{entt::null};

    [[nodiscard]] auto valid() const -> bool {
        return registry != nullptr && registry->valid(id);
    }
    explicit operator bool() const {
        return valid();
    }
    auto operator==(const Entity&) const -> bool = default;

    template <typename C, typename... Args>
    auto emplace(Args&&... args) -> C& {
        return registry->emplace<C>(id, std::forward<Args>(args)...);
    }
    template <typename C>
    auto get() -> C& {
        return registry->get<C>(id);
    }
    template <typename C>
    [[nodiscard]] auto get() const -> const C& {
        return registry->get<C>(id);
    }
    template <typename C>
    [[nodiscard]] auto has() const -> bool {
        return valid() && registry->all_of<C>(id);
    }
    template <typename C>
    auto remove() -> void {
        if (valid()) {
            registry->remove<C>(id);
        }
    }
    auto destroy() -> void {
        if (valid()) {
            registry->destroy(id);
        }
    }
};

inline auto toEntity(entt::registry& reg, entt::entity e) -> Entity {
    return Entity{&reg, e};
}
