#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace onora {

struct Entity {
    uint64_t raw = 0;

    static constexpr auto null() -> Entity {
        return Entity{0};
    }

    [[nodiscard]] constexpr auto index() const -> uint32_t {
        return static_cast<uint32_t>(raw & 0xFFFFFFFFULL);
    }

    [[nodiscard]] constexpr auto generation() const -> uint32_t {
        return static_cast<uint32_t>(raw >> 32U);
    }

    [[nodiscard]] constexpr auto isNull() const -> bool {
        return raw == 0;
    }

    [[nodiscard]] constexpr explicit operator bool() const {
        return raw != 0;
    }

    friend constexpr auto operator==(Entity a, Entity b) -> bool = default;
    friend constexpr auto operator<=>(Entity a, Entity b) -> std::strong_ordering = default;
};

constexpr auto makeEntity(uint32_t index, uint32_t generation) -> Entity {
    return Entity{(static_cast<uint64_t>(generation) << 32U) | static_cast<uint64_t>(index)};
}

class ISparseSet {
   public:
    ISparseSet() = default;
    virtual ~ISparseSet() = default;
    ISparseSet(const ISparseSet&) = delete;
    auto operator=(const ISparseSet&) -> ISparseSet& = delete;
    ISparseSet(ISparseSet&&) = delete;
    auto operator=(ISparseSet&&) -> ISparseSet& = delete;

    virtual void remove(Entity e) = 0;
    [[nodiscard]] virtual auto contains(Entity e) const -> bool = 0;
    virtual void clear() = 0;
    [[nodiscard]] virtual auto size() const -> size_t = 0;
    [[nodiscard]] virtual auto rawEntities() const -> const std::vector<Entity>& = 0;
};

template <typename T>
class SparseSet final : public ISparseSet {
   public:
    static constexpr uint32_t INVALID_DENSE = std::numeric_limits<uint32_t>::max();
    static constexpr size_t PAGE_SIZE = 4096;

    SparseSet() = default;
    ~SparseSet() override = default;

    template <typename... Args>
    auto emplace(Entity e, Args&&... args) -> T& {
        if (contains(e)) {
            std::fprintf(stderr, "onora::SparseSet::emplace: duplicate component for entity (%u, gen %u)\n", e.index(),
                         e.generation());
            std::abort();
        }
        const uint32_t denseIdx = static_cast<uint32_t>(dense_.size());
        setSparse(e.index(), denseIdx);
        entities_.push_back(e);
        dense_.emplace_back(std::forward<Args>(args)...);
        return dense_.back();
    }

    template <typename... Args>
    auto emplaceOrReplace(Entity e, Args&&... args) -> T& {
        if (contains(e)) {
            T& existing = get(e);
            existing = T(std::forward<Args>(args)...);
            return existing;
        }
        return emplace(e, std::forward<Args>(args)...);
    }

    void remove(Entity e) override {
        const uint32_t denseIdx = getSparse(e.index());
        if (denseIdx == INVALID_DENSE || entities_[denseIdx] != e) {
            return;
        }
        const uint32_t lastIdx = static_cast<uint32_t>(dense_.size() - 1);
        if (denseIdx != lastIdx) {
            const Entity movedEntity = entities_[lastIdx];
            entities_[denseIdx] = movedEntity;
            dense_[denseIdx] = std::move(dense_[lastIdx]);
            setSparse(movedEntity.index(), denseIdx);
        }
        entities_.pop_back();
        dense_.pop_back();
        setSparse(e.index(), INVALID_DENSE);
    }

    [[nodiscard]] auto contains(Entity e) const -> bool override {
        if (e.isNull()) {
            return false;
        }
        const uint32_t denseIdx = getSparse(e.index());
        return denseIdx != INVALID_DENSE && denseIdx < entities_.size() && entities_[denseIdx] == e;
    }

    [[nodiscard]] auto get(Entity e) -> T& {
        const uint32_t denseIdx = getSparse(e.index());
        if (denseIdx == INVALID_DENSE || denseIdx >= entities_.size() || entities_[denseIdx] != e) {
            std::fprintf(stderr, "onora::SparseSet::get: missing component for entity (%u, gen %u)\n", e.index(),
                         e.generation());
            std::abort();
        }
        return dense_[denseIdx];
    }

    [[nodiscard]] auto get(Entity e) const -> const T& {
        const uint32_t denseIdx = getSparse(e.index());
        if (denseIdx == INVALID_DENSE || denseIdx >= entities_.size() || entities_[denseIdx] != e) {
            std::fprintf(stderr, "onora::SparseSet::get: missing component for entity (%u, gen %u)\n", e.index(),
                         e.generation());
            std::abort();
        }
        return dense_[denseIdx];
    }

    [[nodiscard]] auto tryGet(Entity e) -> T* {
        if (!contains(e)) {
            return nullptr;
        }
        return &dense_[getSparse(e.index())];
    }

    [[nodiscard]] auto tryGet(Entity e) const -> const T* {
        if (!contains(e)) {
            return nullptr;
        }
        return &dense_[getSparse(e.index())];
    }

    void clear() override {
        sparsePages_.clear();
        entities_.clear();
        dense_.clear();
    }

    [[nodiscard]] auto size() const -> size_t override {
        return dense_.size();
    }

    [[nodiscard]] auto rawEntities() const -> const std::vector<Entity>& override {
        return entities_;
    }

    [[nodiscard]] auto entities() const -> const std::vector<Entity>& {
        return entities_;
    }

    [[nodiscard]] auto data() -> std::vector<T>& {
        return dense_;
    }

    [[nodiscard]] auto data() const -> const std::vector<T>& {
        return dense_;
    }

   private:
    [[nodiscard]] auto getSparse(uint32_t entityIndex) const -> uint32_t {
        const size_t page = static_cast<size_t>(entityIndex) / PAGE_SIZE;
        const size_t offset = static_cast<size_t>(entityIndex) % PAGE_SIZE;
        if (page >= sparsePages_.size() || sparsePages_[page] == nullptr) {
            return INVALID_DENSE;
        }
        return (*sparsePages_[page])[offset];
    }

    void setSparse(uint32_t entityIndex, uint32_t denseIdx) {
        const size_t page = static_cast<size_t>(entityIndex) / PAGE_SIZE;
        const size_t offset = static_cast<size_t>(entityIndex) % PAGE_SIZE;
        if (page >= sparsePages_.size()) {
            sparsePages_.resize(page + 1);
        }
        if (sparsePages_[page] == nullptr) {
            sparsePages_[page] = std::make_unique<std::vector<uint32_t>>(PAGE_SIZE, INVALID_DENSE);
        }
        (*sparsePages_[page])[offset] = denseIdx;
    }

    std::vector<std::unique_ptr<std::vector<uint32_t>>> sparsePages_;
    std::vector<Entity> entities_;
    std::vector<T> dense_;
};

template <typename... Ts>
struct With {};

template <typename... Ts>
struct Without {};

namespace detail {

template <typename T>
struct IsWith : std::false_type {};
template <typename... Ts>
struct IsWith<With<Ts...>> : std::true_type {};

template <typename T>
struct IsWithout : std::false_type {};
template <typename... Ts>
struct IsWithout<Without<Ts...>> : std::true_type {};

template <typename FetchTuple, typename WithTuple, typename WithoutTuple, typename... Rest>
struct SplitQueryArgs;

template <typename FetchTuple, typename WithTuple, typename WithoutTuple>
struct SplitQueryArgs<FetchTuple, WithTuple, WithoutTuple> {
    using Fetch = FetchTuple;
    using WithSet = WithTuple;
    using WithoutSet = WithoutTuple;
};

template <typename... FetchTs, typename... WithTs, typename... WithoutTs, typename Head, typename... Tail>
struct SplitQueryArgs<std::tuple<FetchTs...>, std::tuple<WithTs...>, std::tuple<WithoutTs...>, Head, Tail...> {
    static consteval auto step() {
        if constexpr (IsWith<Head>::value) {
            return unpackWith(Head{});
        } else if constexpr (IsWithout<Head>::value) {
            return unpackWithout(Head{});
        } else {
            return SplitQueryArgs<std::tuple<FetchTs..., Head>, std::tuple<WithTs...>, std::tuple<WithoutTs...>,
                                  Tail...>{};
        }
    }

    template <typename... Us>
    static consteval auto unpackWith(With<Us...>) {
        return SplitQueryArgs<std::tuple<FetchTs...>, std::tuple<WithTs..., Us...>, std::tuple<WithoutTs...>,
                              Tail...>{};
    }

    template <typename... Us>
    static consteval auto unpackWithout(Without<Us...>) {
        return SplitQueryArgs<std::tuple<FetchTs...>, std::tuple<WithTs...>, std::tuple<WithoutTs..., Us...>,
                              Tail...>{};
    }

    using Next = decltype(step());
    using Fetch = typename Next::Fetch;
    using WithSet = typename Next::WithSet;
    using WithoutSet = typename Next::WithoutSet;
};

template <typename WorldPtr, typename FetchTuple, typename WithTuple, typename WithoutTuple>
class QueryImpl;

}  // namespace detail

class IResource {
   public:
    IResource() = default;
    virtual ~IResource() = default;
    IResource(const IResource&) = delete;
    auto operator=(const IResource&) -> IResource& = delete;
    IResource(IResource&&) = delete;
    auto operator=(IResource&&) -> IResource& = delete;
};

template <typename T>
class ResourceBox final : public IResource {
   public:
    template <typename... Args>
    explicit ResourceBox(Args&&... args) : value(std::forward<Args>(args)...) {}
    T value;
};

class IEventQueue {
   public:
    IEventQueue() = default;
    virtual ~IEventQueue() = default;
    IEventQueue(const IEventQueue&) = delete;
    auto operator=(const IEventQueue&) -> IEventQueue& = delete;
    IEventQueue(IEventQueue&&) = delete;
    auto operator=(IEventQueue&&) -> IEventQueue& = delete;

    virtual void swapBuffers() = 0;
    virtual void clear() = 0;
};

template <typename T>
class EventQueue final : public IEventQueue {
   public:
    void send(const T& ev) {
        current_.push_back(ev);
    }
    void send(T&& ev) {
        current_.push_back(std::move(ev));
    }

    [[nodiscard]] auto current() const -> const std::vector<T>& {
        return current_;
    }
    [[nodiscard]] auto previous() const -> const std::vector<T>& {
        return previous_;
    }

    void swapBuffers() override {
        previous_ = std::move(current_);
        current_.clear();
    }

    void clear() override {
        previous_.clear();
        current_.clear();
    }

   private:
    std::vector<T> previous_;
    std::vector<T> current_;
};

template <typename T>
class Res {
   public:
    explicit Res(const T& ref) : ptr_(&ref) {}
    [[nodiscard]] auto get() const -> const T& {
        return *ptr_;
    }
    [[nodiscard]] auto operator*() const -> const T& {
        return *ptr_;
    }
    [[nodiscard]] auto operator->() const -> const T* {
        return ptr_;
    }

   private:
    const T* ptr_;
};

template <typename T>
class ResMut {
   public:
    explicit ResMut(T& ref) : ptr_(&ref) {}
    [[nodiscard]] auto get() -> T& {
        return *ptr_;
    }
    [[nodiscard]] auto operator*() -> T& {
        return *ptr_;
    }
    [[nodiscard]] auto operator->() -> T* {
        return ptr_;
    }

   private:
    T* ptr_;
};

template <typename T>
class EventWriter {
   public:
    explicit EventWriter(EventQueue<T>& queue) : queue_(&queue) {}
    void send(const T& ev) {
        queue_->send(ev);
    }
    void send(T&& ev) {
        queue_->send(std::move(ev));
    }

   private:
    EventQueue<T>* queue_;
};

template <typename T>
class EventReader {
   public:
    explicit EventReader(const EventQueue<T>* queue) : queue_(queue) {}

    [[nodiscard]] auto empty() const -> bool {
        return queue_ == nullptr || (queue_->previous().empty() && queue_->current().empty());
    }

    template <typename Fn>
    void each(Fn&& fn) const {
        if (queue_ == nullptr) {
            return;
        }
        for (const T& ev : queue_->previous()) {
            fn(ev);
        }
        for (const T& ev : queue_->current()) {
            fn(ev);
        }
    }

   private:
    const EventQueue<T>* queue_;
};

class World {
   public:
    World() = default;
    ~World() = default;
    World(const World&) = delete;
    auto operator=(const World&) -> World& = delete;
    World(World&&) = default;
    auto operator=(World&&) -> World& = default;

    auto create() -> Entity {
        uint32_t idx = 0;
        if (!freeIndices_.empty()) {
            idx = freeIndices_.back();
            freeIndices_.pop_back();
        } else {
            idx = static_cast<uint32_t>(generations_.size());
            generations_.push_back(1);
        }
        aliveFlags_.resize(generations_.size(), 0);
        aliveFlags_[idx] = 1;
        ++aliveCount_;
        return makeEntity(idx, generations_[idx]);
    }

    void destroy(Entity e) {
        if (!valid(e)) {
            return;
        }
        for (const auto& [type, poolPtr] : pools_) {
            (void)type;
            poolPtr->remove(e);
        }
        const uint32_t idx = e.index();
        aliveFlags_[idx] = 0;
        uint32_t nextGen = generations_[idx] + 1U;
        if (nextGen == 0) {
            nextGen = 1;
        }
        generations_[idx] = nextGen;
        freeIndices_.push_back(idx);
        --aliveCount_;
    }

    [[nodiscard]] auto valid(Entity e) const -> bool {
        if (e.isNull()) {
            return false;
        }
        const uint32_t idx = e.index();
        return idx < generations_.size() && aliveFlags_[idx] != 0 && generations_[idx] == e.generation();
    }

    template <typename T, typename... Args>
    auto emplace(Entity e, Args&&... args) -> T& {
        if (!valid(e)) {
            std::fprintf(stderr, "onora::World::emplace: invalid entity (%u, gen %u)\n", e.index(), e.generation());
            std::abort();
        }
        return ensurePool<T>().emplace(e, std::forward<Args>(args)...);
    }

    template <typename T, typename... Args>
    auto emplaceOrReplace(Entity e, Args&&... args) -> T& {
        if (!valid(e)) {
            std::fprintf(stderr, "onora::World::emplaceOrReplace: invalid entity (%u, gen %u)\n", e.index(),
                         e.generation());
            std::abort();
        }
        return ensurePool<T>().emplaceOrReplace(e, std::forward<Args>(args)...);
    }

    template <typename T>
    void remove(Entity e) {
        if (!valid(e)) {
            return;
        }
        if (auto* p = findPool<T>()) {
            p->remove(e);
        }
    }

    template <typename T>
    [[nodiscard]] auto has(Entity e) const -> bool {
        if (!valid(e)) {
            return false;
        }
        const auto* p = findPool<T>();
        return p != nullptr && p->contains(e);
    }

    template <typename T>
    [[nodiscard]] auto get(Entity e) -> T& {
        if (!valid(e)) {
            std::fprintf(stderr, "onora::World::get: invalid entity (%u, gen %u)\n", e.index(), e.generation());
            std::abort();
        }
        return ensurePool<T>().get(e);
    }

    template <typename T>
    [[nodiscard]] auto get(Entity e) const -> const T& {
        if (!valid(e)) {
            std::fprintf(stderr, "onora::World::get: invalid entity (%u, gen %u)\n", e.index(), e.generation());
            std::abort();
        }
        const auto* p = findPool<T>();
        if (p == nullptr) {
            std::fprintf(stderr, "onora::World::get: pool does not exist for entity (%u, gen %u)\n", e.index(),
                         e.generation());
            std::abort();
        }
        return p->get(e);
    }

    template <typename T>
    [[nodiscard]] auto tryGet(Entity e) -> T* {
        if (!valid(e)) {
            return nullptr;
        }
        auto* p = findPool<T>();
        return p != nullptr ? p->tryGet(e) : nullptr;
    }

    template <typename T>
    [[nodiscard]] auto tryGet(Entity e) const -> const T* {
        if (!valid(e)) {
            return nullptr;
        }
        const auto* p = findPool<T>();
        return p != nullptr ? p->tryGet(e) : nullptr;
    }

    template <typename T>
    [[nodiscard]] auto pool() -> SparseSet<T>& {
        return ensurePool<T>();
    }

    template <typename T>
    [[nodiscard]] auto pool() const -> const SparseSet<T>* {
        return findPool<T>();
    }

    template <typename T>
    [[nodiscard]] auto tryPool() -> SparseSet<T>* {
        return findPool<T>();
    }

    template <typename T>
    [[nodiscard]] auto tryPool() const -> const SparseSet<T>* {
        return findPool<T>();
    }

    template <typename... Args>
    [[nodiscard]] auto query();

    template <typename... Args>
    [[nodiscard]] auto query() const;

    template <typename... Components, typename Fn>
    void each(Fn&& fn) {
        static_assert(sizeof...(Components) >= 1, "World::each requires at least one component");
        auto poolsTuple = std::tuple<SparseSet<Components>*...>{findPool<Components>()...};
        bool anyNull = ((std::get<SparseSet<Components>*>(poolsTuple) == nullptr) || ...);
        if (anyNull) {
            return;
        }

        size_t minSize = std::numeric_limits<size_t>::max();
        const std::vector<Entity>* drivingEntities = nullptr;
        (
            [&] {
                auto* p = std::get<SparseSet<Components>*>(poolsTuple);
                if (p->size() < minSize) {
                    minSize = p->size();
                    drivingEntities = &p->entities();
                }
            }(),
            ...);

        if (drivingEntities == nullptr || minSize == 0) {
            return;
        }

        const std::vector<Entity> snapshot = *drivingEntities;
        for (const Entity e : snapshot) {
            if (!valid(e)) {
                continue;
            }
            const bool hasAll = (std::get<SparseSet<Components>*>(poolsTuple)->contains(e) && ...);
            if (!hasAll) {
                continue;
            }
            if constexpr (std::is_invocable_v<Fn, Entity, Components&...>) {
                fn(e, std::get<SparseSet<Components>*>(poolsTuple)->get(e)...);
            } else {
                fn(std::get<SparseSet<Components>*>(poolsTuple)->get(e)...);
            }
        }
    }

    template <typename... Components, typename Fn>
    void each(Fn&& fn) const {
        static_assert(sizeof...(Components) >= 1, "World::each requires at least one component");
        auto poolsTuple = std::tuple<const SparseSet<Components>*...>{findPool<Components>()...};
        bool anyNull = ((std::get<const SparseSet<Components>*>(poolsTuple) == nullptr) || ...);
        if (anyNull) {
            return;
        }

        size_t minSize = std::numeric_limits<size_t>::max();
        const std::vector<Entity>* drivingEntities = nullptr;
        (
            [&] {
                const auto* p = std::get<const SparseSet<Components>*>(poolsTuple);
                if (p->size() < minSize) {
                    minSize = p->size();
                    drivingEntities = &p->entities();
                }
            }(),
            ...);

        if (drivingEntities == nullptr || minSize == 0) {
            return;
        }

        for (const Entity e : *drivingEntities) {
            if (!valid(e)) {
                continue;
            }
            const bool hasAll = (std::get<const SparseSet<Components>*>(poolsTuple)->contains(e) && ...);
            if (!hasAll) {
                continue;
            }
            if constexpr (std::is_invocable_v<Fn, Entity, const Components&...>) {
                fn(e, std::get<const SparseSet<Components>*>(poolsTuple)->get(e)...);
            } else {
                fn(std::get<const SparseSet<Components>*>(poolsTuple)->get(e)...);
            }
        }
    }

    template <typename T, typename... Args>
    auto insertResource(Args&&... args) -> T& {
        auto box = std::make_unique<ResourceBox<T>>(std::forward<Args>(args)...);
        T* raw = &box->value;
        resources_[std::type_index(typeid(T))] = std::move(box);
        return *raw;
    }

    template <typename T>
    void removeResource() {
        resources_.erase(std::type_index(typeid(T)));
    }

    template <typename T>
    [[nodiscard]] auto hasResource() const -> bool {
        return resources_.contains(std::type_index(typeid(T)));
    }

    template <typename T>
    [[nodiscard]] auto resource() -> T& {
        auto it = resources_.find(std::type_index(typeid(T)));
        if (it == resources_.end()) {
            std::fprintf(stderr, "onora::World::resource: missing resource '%s'\n", typeid(T).name());
            std::abort();
        }
        return static_cast<ResourceBox<T>*>(it->second.get())->value;
    }

    template <typename T>
    [[nodiscard]] auto resource() const -> const T& {
        const auto it = resources_.find(std::type_index(typeid(T)));
        if (it == resources_.end()) {
            std::fprintf(stderr, "onora::World::resource: missing resource '%s'\n", typeid(T).name());
            std::abort();
        }
        return static_cast<const ResourceBox<T>*>(it->second.get())->value;
    }

    template <typename T>
    [[nodiscard]] auto tryResource() -> T* {
        const auto it = resources_.find(std::type_index(typeid(T)));
        return it != resources_.end() ? &static_cast<ResourceBox<T>*>(it->second.get())->value : nullptr;
    }

    template <typename T>
    [[nodiscard]] auto tryResource() const -> const T* {
        const auto it = resources_.find(std::type_index(typeid(T)));
        return it != resources_.end() ? &static_cast<const ResourceBox<T>*>(it->second.get())->value : nullptr;
    }

    template <typename T>
    auto ensureEventQueue() -> EventQueue<T>& {
        const std::type_index key(typeid(T));
        auto it = eventQueues_.find(key);
        if (it == eventQueues_.end()) {
            auto created = std::make_unique<EventQueue<T>>();
            auto* raw = created.get();
            eventQueues_.emplace(key, std::move(created));
            return *raw;
        }
        return *static_cast<EventQueue<T>*>(it->second.get());
    }

    template <typename T>
    [[nodiscard]] auto findEventQueue() const -> const EventQueue<T>* {
        const auto it = eventQueues_.find(std::type_index(typeid(T)));
        if (it == eventQueues_.end()) {
            return nullptr;
        }
        return static_cast<const EventQueue<T>*>(it->second.get());
    }

    template <typename T>
    void sendEvent(const T& ev) {
        ensureEventQueue<T>().send(ev);
    }

    template <typename T>
    void sendEvent(T&& ev) {
        ensureEventQueue<T>().send(std::move(ev));
    }

    void swapAllEvents() {
        for (const auto& [type, qPtr] : eventQueues_) {
            (void)type;
            qPtr->swapBuffers();
        }
    }

    [[nodiscard]] auto aliveCount() const -> size_t {
        return aliveCount_;
    }

    void clear() {
        for (const auto& [type, poolPtr] : pools_) {
            (void)type;
            poolPtr->clear();
        }
        for (const auto& [type, qPtr] : eventQueues_) {
            (void)type;
            qPtr->clear();
        }
        generations_.clear();
        aliveFlags_.clear();
        freeIndices_.clear();
        aliveCount_ = 0;
    }

   private:
    template <typename T>
    auto ensurePool() -> SparseSet<T>& {
        const std::type_index key(typeid(T));
        auto it = pools_.find(key);
        if (it == pools_.end()) {
            auto created = std::make_unique<SparseSet<T>>();
            auto* raw = created.get();
            pools_.emplace(key, std::move(created));
            return *raw;
        }
        return *static_cast<SparseSet<T>*>(it->second.get());
    }

    template <typename T>
    auto findPool() -> SparseSet<T>* {
        const auto it = pools_.find(std::type_index(typeid(T)));
        if (it == pools_.end()) {
            return nullptr;
        }
        return static_cast<SparseSet<T>*>(it->second.get());
    }

    template <typename T>
    auto findPool() const -> const SparseSet<T>* {
        const auto it = pools_.find(std::type_index(typeid(T)));
        if (it == pools_.end()) {
            return nullptr;
        }
        return static_cast<const SparseSet<T>*>(it->second.get());
    }

    std::unordered_map<std::type_index, std::unique_ptr<ISparseSet>> pools_;
    std::unordered_map<std::type_index, std::unique_ptr<IResource>> resources_;
    std::unordered_map<std::type_index, std::unique_ptr<IEventQueue>> eventQueues_;
    std::vector<uint32_t> generations_;
    std::vector<uint8_t> aliveFlags_;
    std::vector<uint32_t> freeIndices_;
    size_t aliveCount_ = 0;
};

namespace detail {

template <typename WorldPtr, typename... FetchTs, typename... WithTs, typename... WithoutTs>
class QueryImpl<WorldPtr, std::tuple<FetchTs...>, std::tuple<WithTs...>, std::tuple<WithoutTs...>> {
   public:
    static constexpr bool kConstWorld = std::is_const_v<std::remove_pointer_t<WorldPtr>>;

    template <typename T>
    using RawComp = std::remove_const_t<T>;

    template <typename T>
    using PoolPtr =
        std::conditional_t<kConstWorld || std::is_const_v<T>, const SparseSet<RawComp<T>>*, SparseSet<RawComp<T>>*>;

    template <typename T>
    using FetchRef = std::conditional_t<kConstWorld || std::is_const_v<T>, const RawComp<T>&, RawComp<T>&>;

    using Item = std::tuple<Entity, FetchRef<FetchTs>...>;

    class Iterator {
       public:
        Iterator(const QueryImpl* query, const size_t idx) : query_(query), idx_(idx) {
            advanceToValid();
        }

        auto operator*() const -> Item {
            const Entity e = (*query_->driving_)[idx_];
            return Item{e, std::get<PoolPtr<FetchTs>>(query_->fetchPools_)->get(e)...};
        }

        auto operator++() -> Iterator& {
            ++idx_;
            advanceToValid();
            return *this;
        }

        auto operator!=(const Iterator& other) const -> bool {
            return idx_ != other.idx_;
        }

       private:
        void advanceToValid() {
            if (query_->driving_ == nullptr) {
                return;
            }
            const size_t n = query_->driving_->size();
            while (idx_ < n) {
                const Entity e = (*query_->driving_)[idx_];
                if (query_->matches(e)) {
                    break;
                }
                ++idx_;
            }
        }

        const QueryImpl* query_;
        size_t idx_;
    };

    explicit QueryImpl(WorldPtr world)
        : world_(world),
          fetchPools_(world->template tryPool<RawComp<FetchTs>>()...),
          withPools_(world->template tryPool<RawComp<WithTs>>()...),
          withoutPools_(world->template tryPool<RawComp<WithoutTs>>()...) {
        const bool missingFetch = ((std::get<PoolPtr<FetchTs>>(fetchPools_) == nullptr) || ...);
        const bool missingWith = ((std::get<const SparseSet<RawComp<WithTs>>*>(withPools_) == nullptr) || ...);
        if (missingFetch || missingWith) {
            driving_ = nullptr;
            return;
        }

        size_t minSize = std::numeric_limits<size_t>::max();
        (
            [&] {
                const auto* p = std::get<PoolPtr<FetchTs>>(fetchPools_);
                if (p->size() < minSize) {
                    minSize = p->size();
                    driving_ = &p->entities();
                }
            }(),
            ...);
        (
            [&] {
                const auto* p = std::get<const SparseSet<RawComp<WithTs>>*>(withPools_);
                if (p->size() < minSize) {
                    minSize = p->size();
                    driving_ = &p->entities();
                }
            }(),
            ...);
        if (minSize == 0) {
            driving_ = nullptr;
        }
    }

    [[nodiscard]] auto begin() const -> Iterator {
        return Iterator(this, 0);
    }

    [[nodiscard]] auto end() const -> Iterator {
        return Iterator(this, driving_ != nullptr ? driving_->size() : 0);
    }

    [[nodiscard]] auto empty() const -> bool {
        return !(begin() != end());
    }

    [[nodiscard]] auto count() const -> size_t {
        size_t c = 0;
        for (auto it = begin(); it != end(); ++it) {
            ++c;
        }
        return c;
    }

    [[nodiscard]] auto single() const -> std::optional<Item> {
        auto it = begin();
        if (!(it != end())) {
            return std::nullopt;
        }
        return *it;
    }

    template <typename Fn>
    void each(Fn&& fn) const {
        if (driving_ == nullptr) {
            return;
        }
        for (const Entity e : *driving_) {
            if (!matches(e)) {
                continue;
            }
            if constexpr (std::is_invocable_v<Fn, Entity, FetchRef<FetchTs>...>) {
                fn(e, std::get<PoolPtr<FetchTs>>(fetchPools_)->get(e)...);
            } else {
                fn(std::get<PoolPtr<FetchTs>>(fetchPools_)->get(e)...);
            }
        }
    }

   private:
    [[nodiscard]] auto matches(const Entity e) const -> bool {
        if (!world_->valid(e)) {
            return false;
        }
        const bool hasFetch = (std::get<PoolPtr<FetchTs>>(fetchPools_)->contains(e) && ...);
        if (!hasFetch) {
            return false;
        }
        if constexpr (sizeof...(WithTs) > 0) {
            const bool hasWith = (std::get<const SparseSet<RawComp<WithTs>>*>(withPools_)->contains(e) && ...);
            if (!hasWith) {
                return false;
            }
        }
        if constexpr (sizeof...(WithoutTs) > 0) {
            const bool hasAnyWithout = ((std::get<const SparseSet<RawComp<WithoutTs>>*>(withoutPools_) != nullptr &&
                                         std::get<const SparseSet<RawComp<WithoutTs>>*>(withoutPools_)->contains(e)) ||
                                        ...);
            if (hasAnyWithout) {
                return false;
            }
        }
        return true;
    }

    WorldPtr world_;
    std::tuple<PoolPtr<FetchTs>...> fetchPools_;
    std::tuple<const SparseSet<RawComp<WithTs>>*...> withPools_;
    std::tuple<const SparseSet<RawComp<WithoutTs>>*...> withoutPools_;
    const std::vector<Entity>* driving_ = nullptr;
};

}  // namespace detail

template <typename... Args>
using Query =
    detail::QueryImpl<World*, typename detail::SplitQueryArgs<std::tuple<>, std::tuple<>, std::tuple<>, Args...>::Fetch,
                      typename detail::SplitQueryArgs<std::tuple<>, std::tuple<>, std::tuple<>, Args...>::WithSet,
                      typename detail::SplitQueryArgs<std::tuple<>, std::tuple<>, std::tuple<>, Args...>::WithoutSet>;

template <typename... Args>
using ConstQuery =
    detail::QueryImpl<const World*,
                      typename detail::SplitQueryArgs<std::tuple<>, std::tuple<>, std::tuple<>, Args...>::Fetch,
                      typename detail::SplitQueryArgs<std::tuple<>, std::tuple<>, std::tuple<>, Args...>::WithSet,
                      typename detail::SplitQueryArgs<std::tuple<>, std::tuple<>, std::tuple<>, Args...>::WithoutSet>;

template <typename... Args>
auto World::query() {
    return Query<Args...>(this);
}

template <typename... Args>
auto World::query() const {
    return ConstQuery<Args...>(this);
}

class CommandBuffer {
   public:
    void destroyEntity(Entity e) {
        commands_.push_back([e](World& w) { w.destroy(e); });
    }

    void defer(std::function<void(World&)> fn) {
        commands_.push_back(std::move(fn));
    }

    void flush(World& world) {
        std::vector<std::function<void(World&)>> pending = std::move(commands_);
        commands_.clear();
        for (const auto& cmd : pending) {
            cmd(world);
        }
    }

    void clear() {
        commands_.clear();
    }

    [[nodiscard]] auto empty() const -> bool {
        return commands_.empty();
    }

   private:
    std::vector<std::function<void(World&)>> commands_;
};

using Commands = CommandBuffer;

enum class ScheduleStage : uint8_t {
    First,
    PreUpdate,
    FixedUpdate,
    Update,
    LateUpdate,
    PostUpdate,
    PreRender,
};

namespace detail {

template <typename Param>
struct SystemParamTraits;

template <>
struct SystemParamTraits<World&> {
    static auto fetch(World& w, CommandBuffer& cmds) -> World& {
        (void)cmds;
        return w;
    }
};

template <>
struct SystemParamTraits<const World&> {
    static auto fetch(World& w, CommandBuffer& cmds) -> const World& {
        (void)cmds;
        return w;
    }
};

template <>
struct SystemParamTraits<CommandBuffer&> {
    static auto fetch(World& w, CommandBuffer& cmds) -> CommandBuffer& {
        (void)w;
        return cmds;
    }
};

template <typename FetchTuple, typename WithTuple, typename WithoutTuple>
struct SystemParamTraits<detail::QueryImpl<World*, FetchTuple, WithTuple, WithoutTuple>> {
    static auto fetch(World& w, CommandBuffer& cmds) -> detail::QueryImpl<World*, FetchTuple, WithTuple, WithoutTuple> {
        (void)cmds;
        return detail::QueryImpl<World*, FetchTuple, WithTuple, WithoutTuple>(&w);
    }
};

template <typename FetchTuple, typename WithTuple, typename WithoutTuple>
struct SystemParamTraits<detail::QueryImpl<const World*, FetchTuple, WithTuple, WithoutTuple>> {
    static auto fetch(World& w, CommandBuffer& cmds)
        -> detail::QueryImpl<const World*, FetchTuple, WithTuple, WithoutTuple> {
        (void)cmds;
        return detail::QueryImpl<const World*, FetchTuple, WithTuple, WithoutTuple>(&w);
    }
};

template <typename T>
struct SystemParamTraits<Res<T>> {
    static auto fetch(World& w, CommandBuffer& cmds) -> Res<T> {
        (void)cmds;
        return Res<T>(w.resource<T>());
    }
};

template <typename T>
struct SystemParamTraits<ResMut<T>> {
    static auto fetch(World& w, CommandBuffer& cmds) -> ResMut<T> {
        (void)cmds;
        return ResMut<T>(w.resource<T>());
    }
};

template <typename T>
struct SystemParamTraits<EventWriter<T>> {
    static auto fetch(World& w, CommandBuffer& cmds) -> EventWriter<T> {
        (void)cmds;
        return EventWriter<T>(w.ensureEventQueue<T>());
    }
};

template <typename T>
struct SystemParamTraits<EventReader<T>> {
    static auto fetch(World& w, CommandBuffer& cmds) -> EventReader<T> {
        (void)cmds;
        return EventReader<T>(w.findEventQueue<T>());
    }
};

template <typename T>
struct CallableTraits;

template <typename Ret, typename... Args>
struct CallableTraits<Ret (*)(Args...)> {
    using ArgsTuple = std::tuple<Args...>;
};

template <typename C, typename Ret, typename... Args>
struct CallableTraits<Ret (C::*)(Args...) const> {
    using ArgsTuple = std::tuple<Args...>;
};

template <typename C, typename Ret, typename... Args>
struct CallableTraits<Ret (C::*)(Args...)> {
    using ArgsTuple = std::tuple<Args...>;
};

template <typename F, typename... Args>
void invokeSystemImpl(F& fn, World& w, CommandBuffer& cmds, std::tuple<Args...>) {
    fn(SystemParamTraits<Args>::fetch(w, cmds)...);
}

}  // namespace detail

class Schedule {
   public:
    template <typename Fn>
    void addSystem(const ScheduleStage stage, Fn&& fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_pointer_v<Decayed>) {
            using Traits = detail::CallableTraits<Decayed>;
            systems_[static_cast<size_t>(stage)].push_back(
                [f = std::forward<Fn>(fn)](World& w, CommandBuffer& cmds) mutable {
                    detail::invokeSystemImpl(f, w, cmds, typename Traits::ArgsTuple{});
                });
        } else {
            using Traits = detail::CallableTraits<decltype(&Decayed::operator())>;
            systems_[static_cast<size_t>(stage)].push_back(
                [f = std::forward<Fn>(fn)](World& w, CommandBuffer& cmds) mutable {
                    detail::invokeSystemImpl(f, w, cmds, typename Traits::ArgsTuple{});
                });
        }
    }

    void runStage(const ScheduleStage stage, World& world, CommandBuffer& cmds) {
        for (auto& sys : systems_[static_cast<size_t>(stage)]) {
            sys(world, cmds);
        }
        cmds.flush(world);
    }

    void clear() {
        for (auto& list : systems_) {
            list.clear();
        }
    }

   private:
    static constexpr size_t kStageCount = 7;
    std::vector<std::function<void(World&, CommandBuffer&)>> systems_[kStageCount];
};

}  // namespace onora

namespace std {
template <>
struct hash<onora::Entity> {
    auto operator()(onora::Entity e) const noexcept -> size_t {
        return std::hash<uint64_t>{}(e.raw);
    }
};
}  // namespace std
