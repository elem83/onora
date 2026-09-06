#pragma once
#include <entt/entt.hpp>
#include <functional>
#include <vector>

struct Commands {
    std::vector<std::function<void(entt::registry&)>> queue;
    void add(std::function<void(entt::registry&)> fn) {
        queue.emplace_back(std::move(fn));
    }
    entt::entity create() {
        entt::entity e = entt::null;
        add([&e](entt::registry& r) { e = r.create(); });
        return e;
    }
    void destroy(entt::entity e) {
        add([e](entt::registry& r) {
            if (r.valid(e))
                r.destroy(e);
        });
    }
    template <typename T, typename... Args>
    void emplace(entt::entity e, Args&&... args) {
        add([e, ... a = std::forward<Args>(args)](entt::registry& r) mutable {
            if (r.valid(e))
                r.emplace<T>(e, std::forward<Args>(a)...);
        });
    }
    void flush(entt::registry& r) {
        for (auto& f : queue)
            f(r);
        queue.clear();
    }
    void clear() {
        queue.clear();
    }
    [[nodiscard]] bool empty() const {
        return queue.empty();
    }
};
