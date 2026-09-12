#include <cstdio>

#include "scene/scene_manager.h"

#include <print>

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::println(stderr, "scene_test FAIL {}:{}: {}", __FILE__, __LINE__, #cond); \
            return 1;                                                                     \
        }                                                                                 \
    } while (0)

auto main() -> int {
    SceneManager sm;

    EntityDesc root;
    root.name = "Root";
    TransformDesc t;
    t.position = std::array<float, 3>{1.0f, 2.0f, 3.0f};
    t.rotation = std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f};
    t.scale = std::array<float, 3>{1.0f, 1.0f, 1.0f};
    root.transform = t;
    root.id = 1234;

    EntityDesc child;
    child.name = "ChildWithJoint";
    RigidbodyDesc rb;
    rb.shape = "box";
    rb.isStatic = false;
    child.rigidbody = rb;
    JointDesc jd;
    jd.type = "point";
    jd.connected = "LaterSibling";
    child.joint = jd;
    root.children.push_back(child);

    EntityDesc sibling;
    sibling.name = "LaterSibling";
    sibling.id = 9999;
    RigidbodyDesc rb2;
    rb2.shape = "sphere";
    sibling.rigidbody = rb2;
    root.children.push_back(sibling);

    SceneFile file;
    file.name = "test";
    file.entities.push_back(root);

    std::string err;
    if (!saveSceneFile("/tmp/opencode/scene_rt.json", file, err)) {
        std::println(stderr, "save failed: {}", err);
        return 1;
    }
    SceneFile back;
    if (!loadSceneFile("/tmp/opencode/scene_rt.json", back, err)) {
        std::println(stderr, "load failed: {}", err);
        return 1;
    }
    CHECK(back.entities.size() == 1);
    CHECK(back.entities[0].id && *back.entities[0].id == 1234);
    CHECK(back.entities[0].children.size() == 2);
    CHECK(back.entities[0].children[0].joint);
    CHECK(back.entities[0].children[0].joint->connected &&
          *back.entities[0].children[0].joint->connected == "LaterSibling");
    CHECK(back.entities[1 - 1].children[1].id && *back.entities[0].children[1].id == 9999);

    auto out = sm.serialize(nullptr);
    (void)out;
    if (!sm.save("/tmp/opencode/scene_empty.json", nullptr)) {
        std::println(stderr, "empty save failed");
        return 1;
    }
    CHECK(sm.findByName("nope") == entt::null);
    CHECK(sm.findById(424242) == entt::null);
    CHECK(sm.getId(entt::null) == std::nullopt);

    entt::entity parent = sm.registry().create();
    sm.registry().emplace<SceneOwnedTag>(parent);
    sm.registry().emplace<IdComponent>(parent, sm.generateId());
    auto& ptr = sm.registry().emplace<TransformComponent>(parent);
    sm.registry().emplace<NameComponent>(parent, "P");
    sm.registry().emplace<HierarchyComponent>(parent);
    entt::entity kid = sm.registry().create();
    sm.registry().emplace<SceneOwnedTag>(kid);
    sm.registry().emplace<IdComponent>(kid, sm.generateId());
    auto& ktr = sm.registry().emplace<TransformComponent>(kid);
    ktr.parent = parent;
    sm.registry().emplace<NameComponent>(kid, "K");
    auto& kh = sm.registry().emplace<HierarchyComponent>(kid);
    kh.parent = parent;
    sm.registry().get<HierarchyComponent>(parent).children.push_back(kid);
    (void)ptr;

    uint64_t kidId = sm.registry().get<IdComponent>(kid).id;
    CHECK(sm.findById(kidId) == kid);
    CHECK(sm.findByName("K") == kid);
    CHECK(sm.getId(kid) && *sm.getId(kid) == kidId);

    sm.destroyEntity(parent, nullptr);
    CHECK(!sm.registry().valid(parent));
    CHECK(sm.registry().valid(kid));
    CHECK(sm.registry().get<TransformComponent>(kid).parent == entt::null);

    auto snap = sm.serialize(nullptr);
    CHECK(snap.entities.size() == 1);
    CHECK(snap.entities[0].name && *snap.entities[0].name == "K");
    CHECK(snap.entities[0].id && *snap.entities[0].id == kidId);

    BufferManager bufMgr;
    TextureManager texMgr;
    MaterialManager matMgr;
    sm.registry().ctx().emplace<glm::vec3>(glm::vec3(0, -9.81f, 0));

    SceneFile hub;
    hub.name = "hub";
    hub.environment = EnvironmentDesc{};
    hub.environment->ambient = std::array<float, 3>{0.1f, 0.1f, 0.1f};
    hub.environment->ambientIntensity = 2.0f;
    hub.gravity = std::array<float, 3>{0.0f, -9.81f, 0.0f};
    EntityDesc hubRoot;
    hubRoot.name = "HubRoot";
    hubRoot.transform = t;
    EntityDesc portalEnt;
    portalEnt.name = "PortalToDungeon";
    PortalDesc portal;
    portal.targetScene = "dungeon";
    portal.targetSpawn = "DungeonEntry";
    portal.makeActive = true;
    portal.additive = true;
    portalEnt.portal = portal;
    hubRoot.children.push_back(portalEnt);
    hub.entities.push_back(hubRoot);
    CHECK(saveSceneFile("/tmp/opencode/scene_hub.json", hub, err));

    SceneFile dungeon;
    dungeon.name = "dungeon";
    dungeon.environment = EnvironmentDesc{};
    dungeon.environment->ambient = std::array<float, 3>{0.5f, 0.0f, 0.0f};
    dungeon.gravity = std::array<float, 3>{0.0f, -3.0f, 0.0f};
    EntityDesc dunRoot;
    dunRoot.name = "DungeonRoot";
    EntityDesc spawn;
    spawn.name = "SpawnPoint";
    spawn.tag = "Spawn:DungeonEntry";
    dunRoot.children.push_back(spawn);
    dungeon.entities.push_back(dunRoot);
    CHECK(saveSceneFile("/tmp/opencode/scene_dungeon.json", dungeon, err));

    CHECK(sm.load("/tmp/opencode/scene_hub.json", bufMgr, texMgr, matMgr, VK_NULL_HANDLE));
    SceneHandle hubHandle = sm.activeScene();
    CHECK(hubHandle != INVALID_SCENE);
    CHECK(sm.loadedSceneCount() == 1);
    CHECK(sm.findSceneByPath("/tmp/opencode/scene_hub.json") == hubHandle);

    SceneHandle dunHandle =
        sm.loadAdditive("/tmp/opencode/scene_dungeon.json", bufMgr, texMgr, matMgr, VK_NULL_HANDLE, false, false);
    CHECK(dunHandle != INVALID_SCENE && dunHandle != hubHandle);
    CHECK(sm.loadedSceneCount() == 2);
    CHECK(sm.activeScene() == hubHandle);

    entt::entity hubEnt = sm.findByName("HubRoot");
    entt::entity dunEnt = sm.findByName("DungeonRoot");
    CHECK(hubEnt != entt::null && dunEnt != entt::null);
    CHECK(sm.registry().get<BelongsToScene>(hubEnt).scene == hubHandle);
    CHECK(sm.registry().get<BelongsToScene>(dunEnt).scene == dunHandle);
    CHECK(sm.sceneSimulatesEntity(hubEnt));
    CHECK(!sm.sceneSimulates(dunHandle));
    sm.setSceneSimulate(dunHandle, true);
    CHECK(sm.sceneSimulatesEntity(dunEnt));

    SceneFile hubSer = sm.serializeScene(hubHandle, nullptr);
    CHECK(hubSer.entities.size() == 1);
    CHECK(hubSer.entities[0].children.size() == 1);
    CHECK(hubSer.entities[0].children[0].portal);
    CHECK(hubSer.entities[0].children[0].portal->targetScene == "dungeon");
    CHECK(hubSer.entities[0].children[0].portal->targetSpawn &&
          *hubSer.entities[0].children[0].portal->targetSpawn == "DungeonEntry");
    CHECK(hubSer.environment && hubSer.environment->ambientIntensity && *hubSer.environment->ambientIntensity == 2.0f);

    auto all = sm.serializeAllScenes(nullptr);
    CHECK(all.size() == 2);

    auto sky = sm.setActiveScene(dunHandle);
    CHECK(!sky);
    CHECK(sm.activeScene() == dunHandle);
    CHECK(sm.getEnvironment().ambient && (*sm.getEnvironment().ambient)[0] == 0.5f);
    CHECK(sm.registry().ctx().get<glm::vec3>().y == -3.0f);
    CHECK(sm.registry().ctx().get<ActiveScene>().handle == dunHandle);

    sm.requestSceneLoad("elsewhere", true, false, true);
    CHECK(sm.registry().ctx().get<SceneRequestQueue>().pending.size() == 1);

    entt::entity keeper = sm.findByName("HubRoot");
    sm.registry().emplace<DontDestroyOnLoadTag>(keeper);
    CHECK(sm.unloadScene(hubHandle, nullptr, bufMgr));
    CHECK(sm.loadedSceneCount() == 1);
    CHECK(sm.registry().valid(keeper));
    CHECK(sm.registry().get<BelongsToScene>(keeper).scene == INVALID_SCENE);
    CHECK(sm.findByName("PortalToDungeon") == entt::null);
    CHECK(sm.activeScene() == dunHandle);
    CHECK(!sm.unloadScene(9999, nullptr, bufMgr));
    CHECK(sm.getSceneInfo(9999) == nullptr);
    CHECK(!sm.setActiveScene(9999));

    std::println("scene_test: PASS");
    return 0;
}
