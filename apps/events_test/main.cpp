#include "core/components/all.h"
#include "ecs/script.h"
#include "ecs/timer.h"
#include "ecs/world.h"
#include "physics/contact_events.h"
#include "physics/physics.h"

#include <print>

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            std::println(stderr, "events_test FAIL {}:{}: {}", __FILE__, __LINE__, #cond); \
            return 1;                                                                      \
        }                                                                                  \
    } while (0)

namespace {
struct Ping {
    int value{0};
};

struct FlagScript : public Script {
    bool started{false};
    int updates{0};
    auto onStart(World& world) -> void override {
        (void)world;
        started = true;
    }
    auto onUpdate(World& world, float dt) -> void override {
        (void)world;
        (void)dt;
        updates++;
    }
};
}  // namespace

auto main() -> int {
    World world;
    world.events<Ping>().emit(Ping{42});
    world.events<Ping>().emplace(7);
    CHECK(!world.events<Ping>().empty());
    CHECK(world.events<Ping>().size() == 2);
    auto pings = world.events<Ping>().drain();
    CHECK(pings.size() == 2);
    CHECK(pings[0].value == 42);
    CHECK(pings[1].value == 7);
    CHECK(world.events<Ping>().empty());

    Entity e = world.create();
    CHECK(e.valid());
    CHECK(static_cast<bool>(e));
    e.emplace<NameComponent>(e.id == entt::null ? "x" : "cube");
    CHECK(e.has<NameComponent>());
    CHECK(e.get<NameComponent>().name == "cube");
    CHECK(toEntity(world.registry, e.id) == e);
    world.destroy(e);
    CHECK(!e.valid());

    Timer once;
    once.duration = 0.1f;
    CHECK(!once.tick(0.05f));
    CHECK(once.tick(0.05f));
    CHECK(!once.tick(1.0f));
    Timer repeat;
    repeat.duration = 0.1f;
    repeat.repeating = true;
    CHECK(!repeat.tick(0.05f));
    CHECK(repeat.tick(0.06f));
    CHECK(!repeat.tick(0.05f));
    CHECK(repeat.tick(0.05f));

    FlagScript script;
    Schedule schedule;
    script.build(world, schedule);
    schedule.runStage(world.registry, Stage::Startup);
    CHECK(script.started);
    world.emplaceResource<Time>(Time{.dt = 1.0f / 60.0f});
    world.emplaceResource<FixedTime>(FixedTime{});
    schedule.runStage(world.registry, Stage::Update);
    schedule.runStage(world.registry, Stage::Update);
    CHECK(script.updates == 2);

    PhysicsWorld physics;
    CHECK(physics.init());
    entt::registry reg;
    entt::entity ground = reg.create();
    RigidbodyComponent groundRb;
    groundRb.isStatic = true;
    reg.emplace<RigidbodyComponent>(ground, groundRb);
    auto groundBid = physics.createBox(glm::vec3(5.0f, 0.5f, 5.0f), glm::vec3(0.0f, -0.5f, 0.0f), glm::quat(1, 0, 0, 0),
                                       true, 0.1f, 0.8f);
    physics.setBodyEntity(groundBid, ground);
    CHECK(physics.getBodyEntity(groundBid) == ground);

    entt::entity box = reg.create();
    RigidbodyComponent boxRb;
    reg.emplace<RigidbodyComponent>(box, boxRb);
    auto boxBid =
        physics.createBox(glm::vec3(0.5f), glm::vec3(0.0f, 0.4f, 0.0f), glm::quat(1, 0, 0, 0), false, 0.1f, 0.8f);
    physics.setBodyEntity(boxBid, box);

    physics.update(1.0f / 60.0f);
    emitContactEvents(reg, physics);
    auto enters = reg.ctx().get<Events<CollisionEnter>>().drain();
    CHECK(!enters.empty());
    bool foundPair = false;
    for (auto& ev : enters) {
        if ((ev.a == ground && ev.b == box) || (ev.a == box && ev.b == ground)) {
            foundPair = true;
        }
    }
    CHECK(foundPair);

    physics.update(1.0f / 60.0f);
    emitContactEvents(reg, physics);
    auto stays = reg.ctx().get<Events<CollisionStay>>().drain();
    CHECK(!stays.empty());

    physics.setBodyTransform(boxBid, glm::vec3(0.0f, 50.0f, 0.0f), glm::quat(1, 0, 0, 0));
    for (int i = 0; i < 5; i++) {
        physics.update(1.0f / 60.0f);
    }
    emitContactEvents(reg, physics);
    auto exits = reg.ctx().get<Events<CollisionExit>>().drain();
    CHECK(!exits.empty());

    entt::entity sensor = reg.create();
    RigidbodyComponent sensorRb;
    sensorRb.isSensor = true;
    reg.emplace<RigidbodyComponent>(sensor, sensorRb);
    auto sensorBid = physics.createBoxEx(glm::vec3(2.0f), glm::vec3(0.0f, 50.0f, 0.0f), glm::quat(1, 0, 0, 0), false,
                                         true, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false);
    physics.setBodyEntity(sensorBid, sensor);
    physics.update(1.0f / 60.0f);
    emitContactEvents(reg, physics);
    auto triggers = reg.ctx().get<Events<TriggerEnter>>().drain();
    bool foundTrigger = false;
    for (auto& ev : triggers) {
        if (ev.trigger == sensor && ev.other == box) {
            foundTrigger = true;
        }
    }
    CHECK(foundTrigger);
    physics.shutdown();

    std::println("events_test: PASS");
    return 0;
}
