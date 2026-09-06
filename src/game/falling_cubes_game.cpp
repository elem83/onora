#include "game/falling_cubes_game.h"

#include "ecs/camera_system.h"
#include "input/keybinds.h"
#include "resources/primitive_mesh.h"

#include <random>

void FallingCubesGame::onInit(SceneManager& scene, Renderer& renderer, PhysicsWorld& physics, entt::entity camEntity) {
    (void)camEntity;
    spawnCubes(scene, renderer, physics, m_cubeCount);
    auto& reg = scene.getRegistry();
    auto view = reg.view<TransformComponent, RigidbodyComponent, PhysicsBodyComponent>();
    for (auto e : view) {
        auto& rb = view.get<RigidbodyComponent>(e);
        if (!rb.isStatic) {
            continue;
        }
        auto& pb = view.get<PhysicsBodyComponent>(e);
        if (pb.isValid) {
            continue;
        }
        auto& tr = view.get<TransformComponent>(e);
        auto bid = physics.createBox(rb.halfExtents, tr.position, tr.rotation, true, rb.restitution, rb.friction);
        pb.bodyId = bid.GetIndexAndSequenceNumber();
        pb.isValid = true;
    }
}

void FallingCubesGame::spawnCubes(SceneManager& scene, Renderer& renderer, PhysicsWorld& physics, uint32_t count) {
    auto& reg = scene.getRegistry();
    auto& buf = renderer.getBufferManager();
    auto& texMgr = renderer.getTextureManager();
    auto& matMgr = renderer.getMaterialManager();
    if (m_sharedMesh == UINT32_MAX) {
        VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
        constexpr uint32_t W = 512, H = 512;
        std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4);
        for (uint32_t y = 0; y < H; y++) {
            for (uint32_t x = 0; x < W; x++) {
                bool cx = ((x / 64) % 2) == 0, cy = ((y / 64) % 2) == 0;
                bool checker = cx ^ cy;
                uint8_t r = checker ? 235 : 30, g = checker ? 64 : 30, b = checker ? 52 : 30;
                if ((x % 64 == 0) || (y % 64 == 0)) {
                    r = g = b = 255;
                }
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
        m_sharedMat = matMgr.addMaterial(mat);
        auto [verts, idx] = buildCube(glm::vec3(0.5f));
        MeshData md;
        MeshPrimitive prim{};
        prim.vertexBuffer = buf.createVertexBuffer(verts);
        prim.indexBuffer = buf.createIndexBuffer(idx);
        prim.indexCount = static_cast<uint32_t>(idx.size());
        prim.materialIndex = m_sharedMat;
        prim.aabbMin = glm::vec3(-0.5f);
        prim.aabbMax = glm::vec3(0.5f);
        prim.hasBounds = true;
        md.primitives.push_back(prim);
        m_sharedMesh = scene.addMesh(std::move(md));
        renderer.endSingleTimeCommands(cmd);
        texMgr.freePendingStaging();
    }
    std::mt19937 rng{std::random_device{}() << 16 ^ std::random_device{}()};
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
        const auto& meshes = scene.getMeshes();
        const auto& prim = meshes[m_sharedMesh].primitives[0];
        MeshRendererComponent mrc;
        mrc.meshIndex = static_cast<int>(m_sharedMesh);
        mrc.materialIndex = prim.materialIndex;
        mrc.aabbMin = prim.aabbMin;
        mrc.aabbMax = prim.aabbMax;
        mrc.hasBounds = true;
        reg.emplace<MeshRendererComponent>(e, mrc);
        RigidbodyComponent rb;
        rb.shape = RigidbodyComponent::Shape::Box;
        rb.halfExtents = glm::vec3(0.5f);
        rb.isStatic = false;
        rb.restitution = 0.3f;
        rb.friction = 0.5f;
        reg.emplace<RigidbodyComponent>(e, rb);
        reg.emplace<PhysicsBodyComponent>(e);
    }
    scene.updateWorldTransforms();
    auto view = reg.view<TransformComponent, RigidbodyComponent, PhysicsBodyComponent>();
    for (auto e : view) {
        auto& rb = view.get<RigidbodyComponent>(e);
        if (rb.isStatic) {
            continue;
        }
        auto& pb = view.get<PhysicsBodyComponent>(e);
        if (pb.isValid) {
            continue;
        }
        auto& tr = view.get<TransformComponent>(e);
        auto bid = physics.createBox(rb.halfExtents, tr.position, tr.rotation, false, 0.3f, 0.5f);
        physics.addSynced(bid, &tr.world);
        pb.bodyId = bid.GetIndexAndSequenceNumber();
        pb.isValid = true;
    }
}

void FallingCubesGame::onUpdate(float dt, InputSystem& input, const KeybindManager& keys, SceneManager& scene,
                                PhysicsWorld& physics, entt::entity camEntity, bool mouseCaptured) {
    (void)dt;
    auto& reg = scene.getRegistry();
    if (input.isJustPressed(keys.resetKey())) {
        auto view = reg.view<TransformComponent, RigidbodyComponent>();
        for (auto e : view) {
            auto& rb = view.get<RigidbodyComponent>(e);
            if (rb.isStatic) {
                continue;
            }
            auto& tr = view.get<TransformComponent>(e);
            tr.position = glm::vec3(static_cast<float>(rand() % 100) / 100.0f * 2 - 1, 7.0f,
                                    static_cast<float>(rand() % 100) / 100.0f * 2 - 1);
        }
    }
    if (mouseCaptured && reg.valid(camEntity) && reg.all_of<TransformComponent>(camEntity) &&
        reg.all_of<CameraController>(camEntity)) {
        auto& tr = reg.get<TransformComponent>(camEntity);
        auto& ctrl = reg.get<CameraController>(camEntity);
        if (input.isJustPressed(keys.primaryKey())) {
            glm::vec3 dir = getCameraFront(ctrl);
            auto hit = physics.rayCast(tr.position + dir * 0.5f, dir, 50.0f);
            if (!hit.IsInvalid()) {
                physics.applyImpulse(hit, dir * 10.0f + glm::vec3(0, 2, 0));
                triggerShake(reg, 0.4f, 0.25f);
            }
        }
        if (input.isJustPressed(keys.secondaryKey())) {
            glm::vec3 dir = getCameraFront(ctrl);
            auto hit = physics.rayCast(tr.position + dir * 0.5f, dir, 50.0f);
            if (!hit.IsInvalid()) {
                physics.applyImpulse(hit, -dir * 8.0f);
                triggerShake(reg, 0.2f, 0.2f);
            }
        }
    }
}

void FallingCubesGame::registerSystems(Schedule& schedule) {
    (void)schedule;
}

void FallingCubesGame::triggerShake(entt::registry& reg, float intensity, float duration) {
    auto view = reg.view<TransformComponent, CameraController, ActiveCameraTag>();
    for (auto e : view) {
        if (reg.all_of<CameraShake>(e)) {
            reg.remove<CameraShake>(e);
        }
        reg.emplace<CameraShake>(
            e, CameraShake{.intensity = intensity, .duration = duration, .elapsed = 0.0f, .frequency = 25.0f});
    }
}
