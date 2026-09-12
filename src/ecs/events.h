#pragma once
#include <vector>

template <typename T>
struct Events {
    auto emit(T event) -> void {
        m_pending.push_back(std::move(event));
    }
    template <typename... Args>
    auto emplace(Args&&... args) -> void {
        m_pending.emplace_back(std::forward<Args>(args)...);
    }
    [[nodiscard]] auto empty() const -> bool {
        return m_pending.empty();
    }
    [[nodiscard]] auto size() const -> size_t {
        return m_pending.size();
    }
    [[nodiscard]] auto peek() const -> const std::vector<T>& {
        return m_pending;
    }
    auto drain() -> std::vector<T> {
        std::vector<T> out;
        out.swap(m_pending);
        return out;
    }
    auto clear() -> void {
        m_pending.clear();
    }

   private:
    std::vector<T> m_pending;
};
