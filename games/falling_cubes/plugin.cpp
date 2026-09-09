#include "plugin.h"

#include "components.h"

#include "core/components/all.h"
#include "ecs/resources.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "renderer/renderer.h"
#include "resources/primitive_mesh.h"
#include "scene/scene_manager.h"

#include <entt/entt.hpp>
#include <random>

static uint32_t gSharedMesh{UINT32_MAX};
static uint32_t gSharedMat{UINT32_MAX};
static std::vector<std::pair<entt::entity, JPH::BodyID>> gSynced;
static std::vector<entt::entity> gCubeEntities;

static void spawnCubes(entt::registry& reg, SceneManager& scene, Renderer& renderer, PhysicsWorld& physics,
                       uint32_t count) {
    auto& buf = renderer.getBufferManager();
    auto& texMgr = renderer.getTextureManager();
    auto& matMgr = renderer.getMaterialManager();
    if (gSharedMesh == UINT32_MAX) {
        VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
        constexpr uint32_t W = 512, H = 512;
        std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4);
        for (uint32_t y = 0; y < H; y++) {
            for (uint32_t x = 0; x < W; x++) {
                bool cx = ((x / 64) % 2) == 0, cy = ((y / 64) % 2) == 0;
                bool checker = cx ^ cy;
                uint8_t r = checker ? 235 : 30, g = checker ? 64 : 30, b = checker ? 52 : 30;
                if ((x % 64 == 0) || (y % 64 == 0))
                    r = g = b = 255;
                size_t idx = static_cast<size_t>(y) * W * 4 + static_cast<size_t>(x) * 4;
                px[idx + 0] = r;
                px[idx + 1] = g;
                px[idx + 2] = b;
                px[idx + 3] = 255;
            }
        }
        uint32_t tex = texMgr.loadFromPixels(px.data(), W, H, 4, cmd, true);
        PbrMaterial mat{};
        mat.albedoTexture = tex;
        mat.albedoFactor = glm::vec4(1.0f);
        mat.metallicFactor = 0.0f;
        mat.roughnessFactor = 0.5f;
        gSharedMat = matMgr.addMaterial(mat);
        auto [verts, idx] = buildCube(glm::vec3(0.5f));
        MeshData md;
        MeshPrimitive prim{};
        prim.vertexBuffer = buf.createVertexBuffer(verts);
        prim.indexBuffer = buf.createIndexBuffer(idx);
        prim.indexCount = static_cast<uint32_t>(idx.size());
        prim.materialIndex = gSharedMat;
        prim.aabbMin = glm::vec3(-0.5f);
        prim.aabbMax = glm::vec3(0.5f);
        prim.hasBounds = true;
        md.primitives.push_back(prim);
        gSharedMesh = scene.addMesh(std::move(md));
        renderer.endSingleTimeCommands(cmd);
        texMgr.freePendingStaging();
    }
    std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<float> off(-1.5f, 1.5f);
    for (uint32_t i = 0; i < count; i++) {
        glm::vec3 pos(off(rng), 5.0f + static_cast<float>(i) * 0.6f, off(rng));
        glm::quat rot(glm::vec3(off(rng) * 0.5f, off(rng) * 0.5f, 0.0f));
        entt::entity e = reg.create();
        auto& tr = reg.emplace<TransformComponent>(e);
        tr.position = pos;
        tr.rotation = rot;
        tr.scale = glm::vec3(1.0f);
        reg.emplace<NameComponent>(e, "cube");
        reg.emplace<HierarchyComponent>(e);
        reg.emplace<Velocity>(e, Velocity{glm::vec3(0)});
        const auto& meshes = scene.getMeshes();
        const auto& prim = meshes[gSharedMesh].primitives[0];
        MeshRendererComponent mrc;
        mrc.meshIndex = static_cast<int>(gSharedMesh);
        mrc.materialIndex = prim.materialIndex;
        mrc.aabbMin = prim.aabbMin;
        mrc.aabbMax = prim.aabbMax;
        mrc.hasBounds = true;
        reg.emplace<MeshRendererComponent>(e, mrc);
        RigidbodyComponent rb;
        rb.shape = RigidbodyComponent::Shape::BOX;
        rb.halfExtents = glm::vec3(0.5f);
        rb.isStatic = false;
        rb.restitution = 0.3f;
        rb.friction = 0.5f;
        reg.emplace<RigidbodyComponent>(e, rb);
        auto& pb = reg.emplace<PhysicsBodyComponent>(e);
        pb.isValid = false;
    }
    scene.updateWorldTransforms();
    physics.init();
    gSynced.clear(); gSynced.reserve(count + 10); gCubeEntities.clear(); gCubeEntities.reserve(count);
    for (auto e : reg.view<TransformComponent, RigidbodyComponent, PhysicsBodyComponent>()) {
        auto& rb = reg.get<RigidbodyComponent>(e);
        auto& pb = reg.get<PhysicsBodyComponent>(e);
        if (pb.isValid) continue;
        auto& tr = reg.get<TransformComponent>(e);
        bool isStatic = rb.isStatic;
        auto bid = physics.createBox(rb.halfExtents, tr.position, tr.rotation, isStatic, rb.restitution, rb.friction);
        pb.bodyId = bid.GetIndexAndSequenceNumber();
        pb.isValid = true;
        if (!isStatic) { gSynced.emplace_back(e, bid); gCubeEntities.push_back(e); }
    }
}

static void triggerShake(entt::registry& reg, float intensity, float duration) {
    for (auto e : reg.view<TransformComponent, CameraController, ActiveCameraTag>()) {
        if (reg.all_of<CameraShake>(e)) {
            reg.remove<CameraShake>(e);
        }
        reg.emplace<CameraShake>(
            e, CameraShake{.intensity = intensity, .duration = duration, .elapsed = 0.0f, .frequency = 25.0f});
    }
}

void FallingCubesPlugin::build(World& world, Schedule& schedule) {
    {
        auto* scene = world.registry.ctx().get<SceneManager*>();
        auto* renderer = world.registry.ctx().get<Renderer*>();
        auto* physics = world.registry.ctx().get<PhysicsWorld*>();
        if (scene && renderer && physics) {
            uint32_t n = 10000;
            if (auto* e = std::getenv("ONORA_CUBES")) n = static_cast<uint32_t>(std::atoi(e));
            spawnCubes(world.registry, *scene, *renderer, *physics, n);
        }
    }
    schedule.addSystem(Stage::Update, [](entt::registry& reg) {
        auto* physics = reg.ctx().find<PhysicsWorld*>();
        auto* input = reg.ctx().find<InputSystem*>();
        auto* keys = reg.ctx().find<KeybindManager*>();
        auto* mouse = reg.ctx().find<MouseCaptured>();
        if (!physics || !input || !keys || !mouse) return;
        bool mouseCaptured = (*mouse).captured;
        if ((*input)->isJustPressed((*keys)->resetKey())) {
            for (auto e : reg.view<TransformComponent, RigidbodyComponent>()) {
                auto& rb = reg.get<RigidbodyComponent>(e);
                if (rb.isStatic) {
                    continue;
                }
                auto& tr = reg.get<TransformComponent>(e);
                tr.position = glm::vec3(static_cast<float>(rand() % 100) / 100.0f * 2 - 1, 7.0f,
                                        static_cast<float>(rand() % 100) / 100.0f * 2 - 1);
                auto* pb = reg.try_get<PhysicsBodyComponent>(e);
                if (pb && pb->isValid) {
                    auto bid = JPH::BodyID(pb->bodyId);
                    (*physics)->getBodyTransform(bid);
                }
            }
        }
        entt::entity cam = entt::null;
        for (auto e : reg.view<ActiveCameraTag>()) {
            cam = e;
            break;
        }
        if (mouseCaptured && cam != entt::null && reg.valid(cam) && reg.all_of<TransformComponent>(cam) &&
            reg.all_of<CameraController>(cam)) {
            auto& tr = reg.get<TransformComponent>(cam);
            auto& ctrl = reg.get<CameraController>(cam);
            glm::vec3 front;
            front.x = cos(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch));
            front.y = sin(glm::radians(ctrl.pitch));
            front.z = sin(glm::radians(ctrl.yaw)) * cos(glm::radians(ctrl.pitch));
            front = glm::normalize(front);
            if ((*input)->isJustPressed((*keys)->primaryKey())) {
                auto hit = (*physics)->rayCast(tr.position + front * 0.5f, front, 50.0f);
                if (!hit.IsInvalid()) {
                    (*physics)->applyImpulse(hit, front * 10.0f + glm::vec3(0, 2, 0));
                    triggerShake(reg, 0.4f, 0.25f);
                }
            }
            if ((*input)->isJustPressed((*keys)->secondaryKey())) {
                auto hit = (*physics)->rayCast(tr.position + front * 0.5f, front, 50.0f);
                if (!hit.IsInvalid()) {
                    (*physics)->applyImpulse(hit, -front * 8.0f);
                    triggerShake(reg, 0.2f, 0.2f);
                }
            }
        }
    });
    schedule.addSystem(Stage::FixedUpdate, [](entt::registry& reg) -> void {
        auto* physics = reg.ctx().find<PhysicsWorld*>();
        if (!physics) return;
        (*physics)->update(1.0f/60.0f);
        for (auto& [e, bid] : gSynced) {
            if (!reg.valid(e)) continue;
            if (!(*physics)->isActive(bid)) continue;
            auto& tr = reg.get<TransformComponent>(e);
            tr.world = (*physics)->getBodyTransform(bid);
        }
    });
}
