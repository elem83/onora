#pragma once
#include "core/components/all.h"

#include <entt/entt.hpp>

inline auto updateWorldTransforms(entt::registry& registry) -> void {
    thread_local std::vector<entt::entity> roots;
    thread_local std::vector<std::pair<entt::entity, glm::mat4>> stack;
    auto view = registry.view<TransformComponent>();
    roots.clear();
    stack.clear();
    size_t hint = registry.storage<TransformComponent>().size();
    if (roots.capacity() < hint) {
        roots.reserve(hint);
    }
    if (stack.capacity() < hint) {
        stack.reserve(hint);
    }
    for (auto e : view) {
        auto& t = view.get<TransformComponent>(e);
        if (t.parent == entt::null || !registry.valid(t.parent) || !registry.all_of<TransformComponent>(t.parent)) {
            roots.push_back(e);
        }
    }
    for (auto r : roots) {
        auto& tr = view.get<TransformComponent>(r);
        tr.world = tr.localMatrix();
        stack.emplace_back(r, tr.world);
    }
    while (!stack.empty()) {
        auto [entity, parentWorld] = stack.back();
        stack.pop_back();
        if (!registry.all_of<HierarchyComponent>(entity)) {
            continue;
        }
        auto& h = registry.get<HierarchyComponent>(entity);
        for (auto child : h.children) {
            if (!registry.valid(child) || !registry.all_of<TransformComponent>(child)) {
                continue;
            }
            auto& ct = registry.get<TransformComponent>(child);
            ct.world = parentWorld * ct.localMatrix();
            stack.emplace_back(child, ct.world);
        }
    }
}
