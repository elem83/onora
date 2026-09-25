#define GLM_ENABLE_EXPERIMENTAL
#include "scene_manager.h"

#include "core/engine_cfg.h"
#include "ecs/transform_system.h"
#include "physics/physics.h"
#include "resources/gltf_loader.h"
#include "resources/primitive_mesh.h"

#include <filesystem>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <print>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace {
auto toVec3(const std::array<float, 3>& a) -> glm::vec3 {
    return {a[0], a[1], a[2]};
}
auto toVec4(const std::array<float, 4>& a) -> glm::vec4 {
    return {a[0], a[1], a[2], a[3]};
}
auto toQuat(const std::array<float, 4>& a) -> glm::quat {
    return {a[3], a[0], a[1], a[2]};
}
auto fromVec3(glm::vec3 v) -> std::array<float, 3> {
    return {v.x, v.y, v.z};
}
auto fromQuatXyzw(glm::quat q) -> std::array<float, 4> {
    return {q.x, q.y, q.z, q.w};
}
auto rigidbodyShapeToString(RigidbodyComponent::Shape s) -> std::string {
    switch (s) {
        case RigidbodyComponent::Shape::SPHERE:
            return "sphere";
        case RigidbodyComponent::Shape::CAPSULE:
            return "capsule";
        case RigidbodyComponent::Shape::CYLINDER:
            return "cylinder";
        case RigidbodyComponent::Shape::BOX:
        default:
            return "box";
    }
}
auto jointTypeToString(PhysicsConstraintComponent::Type t) -> std::string {
    switch (t) {
        case PhysicsConstraintComponent::Type::POINT:
            return "point";
        case PhysicsConstraintComponent::Type::HINGE:
            return "hinge";
        case PhysicsConstraintComponent::Type::DISTANCE:
            return "distance";
        case PhysicsConstraintComponent::Type::SLIDER:
            return "slider";
        case PhysicsConstraintComponent::Type::CONE:
            return "cone";
        case PhysicsConstraintComponent::Type::FIXED:
        default:
            return "fixed";
    }
}
auto cameraModeToString(CameraController::Mode m) -> std::string {
    switch (m) {
        case CameraController::Mode::ORBIT:
            return "orbit";
        case CameraController::Mode::FIXED:
            return "fixed";
        case CameraController::Mode::FPS:
        default:
            return "fps";
    }
}
}  // namespace

SceneManager::SceneManager() {
    m_renderObjects.reserve(20000);
    m_meshes.reserve(32);
}
SceneManager::~SceneManager() {
    disableHotReload();
}

auto SceneManager::generateId() -> uint64_t {
    thread_local std::mt19937_64 rng{std::random_device{}()};
    for (int i = 0; i < 64; i++) {
        uint64_t id = rng();
        if (id == 0) {
            continue;
        }
        if (findById(id) == entt::null) {
            return id;
        }
    }
    uint64_t fallback = ++m_lastIssuedId;
    if (fallback == 0) {
        fallback = ++m_lastIssuedId;
    }
    return fallback;
}

auto SceneManager::findById(uint64_t id) const -> entt::entity {
    auto view = registry().view<IdComponent>();
    for (auto e : view) {
        if (view.get<IdComponent>(e).id == id) {
            return e;
        }
    }
    return entt::null;
}

auto SceneManager::findByName(const std::string& name) const -> entt::entity {
    auto view = registry().view<NameComponent>();
    for (auto e : view) {
        if (view.get<NameComponent>(e).name == name) {
            return e;
        }
    }
    return entt::null;
}

auto SceneManager::findByTag(const std::string& tag) const -> entt::entity {
    auto view = registry().view<TagComponent>();
    for (auto e : view) {
        if (view.get<TagComponent>(e).tag == tag) {
            return e;
        }
    }
    return entt::null;
}

auto SceneManager::findAllByTag(const std::string& tag) const -> std::vector<entt::entity> {
    std::vector<entt::entity> out;
    auto view = registry().view<TagComponent>();
    for (auto e : view) {
        if (view.get<TagComponent>(e).tag == tag) {
            out.push_back(e);
        }
    }
    return out;
}

auto SceneManager::getId(entt::entity e) const -> std::optional<uint64_t> {
    if (!registry().valid(e) || !registry().all_of<IdComponent>(e)) {
        return std::nullopt;
    }
    return registry().get<IdComponent>(e).id;
}

auto SceneManager::resolvePendingJoints() -> void {
    for (auto& pending : m_pendingJoints) {
        if (!registry().valid(pending.e) || !registry().all_of<PhysicsConstraintComponent>(pending.e)) {
            continue;
        }
        entt::entity target = entt::null;
        if (pending.id) {
            target = findById(*pending.id);
        }
        if (target == entt::null && pending.name) {
            target = findByName(*pending.name);
        }
        if (target != entt::null) {
            registry().get<PhysicsConstraintComponent>(pending.e).connected = target;
        } else if (pending.id || pending.name) {
            std::println(stderr, "SceneManager: joint target not found for entity, leaving unconnected");
        }
    }
    m_pendingJoints.clear();
}

auto SceneManager::destroyEntity(entt::entity e, PhysicsWorld* physics) -> void {
    if (!registry().valid(e)) {
        return;
    }
    if (physics == nullptr) {
        if (auto* pp = registry().ctx().find<PhysicsWorld*>(); pp != nullptr && *pp != nullptr) {
            physics = *pp;
        }
    }
    if (physics != nullptr) {
        if (registry().all_of<PhysicsBodyComponent>(e)) {
            auto& pb = registry().get<PhysicsBodyComponent>(e);
            if (pb.isValid) {
                physics->removeBody(JPH::BodyID(pb.bodyId));
                pb.isValid = false;
            }
        }
        if (registry().all_of<PhysicsConstraintHandle>(e)) {
            auto& handle = registry().get<PhysicsConstraintHandle>(e);
            if (handle.isValid) {
                physics->removeConstraint(ConstraintHandle{handle.id});
                handle.isValid = false;
            }
        }
        for (auto other : registry().view<PhysicsConstraintComponent, PhysicsConstraintHandle>()) {
            if (other == e) {
                continue;
            }
            auto& cc = registry().get<PhysicsConstraintComponent>(other);
            if (cc.connected == e) {
                auto& handle = registry().get<PhysicsConstraintHandle>(other);
                if (handle.isValid) {
                    physics->removeConstraint(ConstraintHandle{handle.id});
                    handle.isValid = false;
                }
                cc.connected = entt::null;
            }
        }
    }
    if (registry().all_of<TransformComponent>(e)) {
        auto parent = registry().get<TransformComponent>(e).parent;
        if (parent != entt::null && registry().valid(parent) && registry().all_of<HierarchyComponent>(parent)) {
            auto& siblings = registry().get<HierarchyComponent>(parent).children;
            std::erase(siblings, e);
        }
    }
    if (registry().all_of<HierarchyComponent>(e)) {
        for (auto child : registry().get<HierarchyComponent>(e).children) {
            if (!registry().valid(child)) {
                continue;
            }
            if (registry().all_of<TransformComponent>(child)) {
                registry().get<TransformComponent>(child).parent = entt::null;
            }
            if (registry().all_of<HierarchyComponent>(child)) {
                registry().get<HierarchyComponent>(child).parent = entt::null;
            }
        }
    }
    registry().destroy(e);
}

auto SceneManager::pruneDeadHierarchyLinks() -> void {
    for (auto e : registry().view<HierarchyComponent>()) {
        auto& children = registry().get<HierarchyComponent>(e).children;
        std::erase_if(children, [this](entt::entity c) { return !registry().valid(c); });
    }
}

auto SceneManager::invalidatePhysicsHandles() -> void {
    for (auto e : registry().view<PhysicsBodyComponent>()) {
        auto& pb = registry().get<PhysicsBodyComponent>(e);
        pb.isValid = false;
        pb.bodyId = 0xFFFFFFFFu;
    }
    for (auto e : registry().view<PhysicsConstraintHandle>()) {
        auto& handle = registry().get<PhysicsConstraintHandle>(e);
        handle.isValid = false;
        handle.id = 0xFFFFFFFFu;
    }
}

auto SceneManager::clear(BufferManager& bufferManager) -> void {
    PhysicsWorld* physics = nullptr;
    if (auto* pp = registry().ctx().find<PhysicsWorld*>(); pp != nullptr) {
        physics = *pp;
    }
    clear(physics, bufferManager, true);
}

auto SceneManager::clear(PhysicsWorld& physics, BufferManager& bufferManager) -> void {
    clear(&physics, bufferManager, true);
}

auto SceneManager::clear(PhysicsWorld* physics, BufferManager& bufferManager, bool preservePersistent) -> void {
    std::vector<entt::entity> owned;
    for (auto e : registry().view<SceneOwnedTag>()) {
        if (preservePersistent && registry().all_of<DontDestroyOnLoadTag>(e)) {
            continue;
        }
        owned.push_back(e);
    }
    for (auto e : owned) {
        destroyEntity(e, physics);
    }
    pruneDeadHierarchyLinks();
    for (auto& mesh : m_meshes) {
        std::unordered_set<VkBuffer> seenVB, seenIB;
        for (auto& prim : mesh.primitives) {
            if (prim.vertexBuffer.buffer && seenVB.insert(prim.vertexBuffer.buffer).second) {
                bufferManager.destroyBuffer(prim.vertexBuffer);
            }
            if (prim.indexBuffer.buffer && seenIB.insert(prim.indexBuffer.buffer).second) {
                bufferManager.destroyBuffer(prim.indexBuffer);
            }
        }
    }
    m_meshes.clear();
    m_meshOwners.clear();
    m_freeMeshes.clear();
    m_renderObjects.clear();
    m_pendingJoints.clear();
    if (preservePersistent) {
        for (auto e : registry().view<MeshRendererComponent>()) {
            auto& mrc = registry().get<MeshRendererComponent>(e);
            mrc.meshIndex = -1;
        }
        for (auto e : registry().view<DontDestroyOnLoadTag>()) {
            if (registry().all_of<BelongsToScene>(e)) {
                registry().get<BelongsToScene>(e).scene = INVALID_SCENE;
            }
        }
    }
    m_scenes.clear();
    m_activeScene = INVALID_SCENE;
    if (auto* active = registry().ctx().find<ActiveScene>(); active != nullptr) {
        active->handle = INVALID_SCENE;
    }
    m_loadedPath.clear();
    m_hasEnvironment = false;
}

auto SceneManager::clearAll(BufferManager& bufferManager) -> void {
    PhysicsWorld* physics = nullptr;
    if (auto* pp = registry().ctx().find<PhysicsWorld*>(); pp != nullptr) {
        physics = *pp;
    }
    clearAll(physics, bufferManager);
}

auto SceneManager::clearAll(PhysicsWorld* physics, BufferManager& bufferManager) -> void {
    if (physics != nullptr) {
        physics->clearConstraints();
        physics->clearBodies();
        invalidatePhysicsHandles();
    }
    for (auto& mesh : m_meshes) {
        std::unordered_set<VkBuffer> seenVB, seenIB;
        for (auto& prim : mesh.primitives) {
            if (prim.vertexBuffer.buffer && seenVB.insert(prim.vertexBuffer.buffer).second) {
                bufferManager.destroyBuffer(prim.vertexBuffer);
            }
            if (prim.indexBuffer.buffer && seenIB.insert(prim.indexBuffer.buffer).second) {
                bufferManager.destroyBuffer(prim.indexBuffer);
            }
        }
    }
    m_meshes.clear();
    m_meshOwners.clear();
    m_freeMeshes.clear();
    m_renderObjects.clear();
    m_pendingJoints.clear();
    registry().clear();
    m_scenes.clear();
    m_activeScene = INVALID_SCENE;
    m_loadedPath.clear();
    m_hasEnvironment = false;
}

auto SceneManager::destroy(BufferManager& bufferManager) -> void {
    disableHotReload();
    clearAll(bufferManager);
}

auto SceneManager::applyTransformDesc(entt::entity e, const TransformDesc& td) -> void {
    auto& tr = registry().get<TransformComponent>(e);
    if (td.matrix) {
        glm::mat4 m = glm::make_mat4(td.matrix->data());
        glm::vec3 skew;
        glm::vec4 persp;
        glm::vec3 t;
        glm::vec3 s;
        glm::quat q;
        glm::decompose(m, s, q, t, skew, persp);
        tr.position = t;
        tr.rotation = q;
        tr.scale = s;
        return;
    }
    if (td.position) {
        tr.position = toVec3(*td.position);
    }
    if (td.rotation) {
        tr.rotation = toQuat(*td.rotation);
    }
    if (td.scale) {
        tr.scale = toVec3(*td.scale);
    }
}

auto SceneManager::createPrimitiveMesh(const MeshDesc& md, BufferManager& bufferManager, MaterialManager& matManager,
                                       TextureManager& texManager, VkCommandBuffer cmd) -> int {
    std::string prim = md.primitive ? *md.primitive : "cube";
    glm::vec3 he{0.5f};
    if (md.halfExtents) {
        he = toVec3(*md.halfExtents);
    }
    glm::vec2 he2{he.x, he.z};
    if (md.halfExtents2) {
        he2 = {(*md.halfExtents2)[0], (*md.halfExtents2)[1]};
    }
    std::vector<Vertex> verts;
    std::vector<uint32_t> idx;
    if (prim == "plane") {
        auto [v, i] = buildPlane(he2);
        for (auto& vert : v) {
            auto uv = glm::unpackHalf2x16(static_cast<uint32_t>(vert.uvHalf[0]) |
                                          (static_cast<uint32_t>(vert.uvHalf[1]) << 16));
            uv *= glm::vec2(he2.x * 0.5f, he2.y * 0.5f);
            auto enc = Vertex::halfEncode(uv);
            vert.uvHalf[0] = enc[0];
            vert.uvHalf[1] = enc[1];
        }
        verts = std::move(v);
        idx = std::move(i);
    } else {
        auto [v, i] = buildCube(he);
        verts = std::move(v);
        idx = std::move(i);
    }
    uint32_t texIdx = UINT32_MAX;
    glm::vec4 albedo{1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    if (md.material) {
        if (md.material->albedoFactor) {
            albedo = toVec4(*md.material->albedoFactor);
        }
        if (md.material->metallic) {
            metallic = *md.material->metallic;
        }
        if (md.material->roughness) {
            roughness = *md.material->roughness;
        }
    }
    if (prim == "plane") {
        constexpr uint32_t W = 256, H = 256;
        std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4);
        for (uint32_t y = 0; y < H; y++) {
            for (uint32_t x = 0; x < W; x++) {
                bool checker = ((x / 32) % 2) ^ ((y / 32) % 2);
                uint8_t c = checker ? 180 : 90;
                size_t idx = static_cast<size_t>(y) * W * 4 + static_cast<size_t>(x) * 4;
                px[idx + 0] = c;
                px[idx + 1] = c;
                px[idx + 2] = c;
                px[idx + 3] = 255;
            }
        }
        texIdx = texManager.loadFromPixels(px.data(), W, H, 4, cmd, true);
    } else if (!md.material || !md.material->albedoTexture) {
        texIdx = UINT32_MAX;
    } else if (md.material->albedoTexture) {
        std::vector<uint8_t> px(static_cast<size_t>(4) * 4 * 4, 200);
        texIdx = texManager.loadFromPixels(px.data(), 2, 2, 4, cmd, true);
    }
    PbrMaterial mat{};
    mat.albedoTexture = texIdx;
    mat.albedoFactor = albedo;
    mat.metallicFactor = metallic;
    mat.roughnessFactor = roughness;
    if (md.material && md.material->alphaMode && *md.material->alphaMode == "blend") {
        mat.alphaMode = AlphaMode::BLEND;
    }
    if (md.material && md.material->alphaCutoff) {
        mat.alphaCutoff = *md.material->alphaCutoff;
    }
    uint32_t matIdx = matManager.addMaterial(mat);
    MeshData data;
    MeshPrimitive primData{};
    primData.vertexBuffer = bufferManager.createVertexBuffer(verts);
    primData.indexBuffer = bufferManager.createIndexBuffer(idx);
    primData.indexCount = static_cast<uint32_t>(idx.size());
    primData.materialIndex = matIdx;
    if (prim == "plane") {
        primData.aabbMin = {-he2.x, -0.01f, -he2.y};
        primData.aabbMax = {he2.x, 0.01f, he2.y};
    } else {
        primData.aabbMin = -he;
        primData.aabbMax = he;
    }
    primData.hasBounds = true;
    data.primitives.push_back(primData);
    int outIdx = static_cast<int>(allocMeshSlot());
    m_meshes[outIdx] = std::move(data);
    return outIdx;
}

auto SceneManager::allocMeshSlot() -> uint32_t {
    if (!m_freeMeshes.empty()) {
        uint32_t idx = m_freeMeshes.back();
        m_freeMeshes.pop_back();
        m_meshes[idx].primitives.clear();
        if (idx < m_meshOwners.size()) {
            m_meshOwners[idx] = INVALID_SCENE;
        }
        return idx;
    }
    uint32_t idx = static_cast<uint32_t>(m_meshes.size());
    m_meshes.emplace_back();
    m_meshOwners.push_back(INVALID_SCENE);
    return idx;
}

auto SceneManager::createEntityRecursive(const EntityDesc& desc, entt::entity parent, BufferManager& bufferManager,
                                         TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd,
                                         SceneHandle scene) -> entt::entity {
    entt::entity e = registry().create();
    registry().emplace<SceneOwnedTag>(e);
    registry().emplace<BelongsToScene>(e, scene);
    auto& tr = registry().emplace<TransformComponent>(e);
    tr.parent = parent;
    if (parent != entt::null) {
        if (!registry().all_of<HierarchyComponent>(parent)) {
            registry().emplace<HierarchyComponent>(parent);
        }
        registry().get<HierarchyComponent>(parent).children.push_back(e);
        registry().emplace<HierarchyComponent>(e);
        registry().get<HierarchyComponent>(e).parent = parent;
    } else {
        registry().emplace<HierarchyComponent>(e);
    }
    if (desc.id && *desc.id != 0 && findById(*desc.id) == entt::null) {
        registry().emplace<IdComponent>(e, *desc.id);
    } else {
        registry().emplace<IdComponent>(e, generateId());
    }
    if (desc.name) {
        registry().emplace<NameComponent>(e, *desc.name);
    } else {
        registry().emplace<NameComponent>(e, "entity");
    }
    if (desc.transform) {
        applyTransformDesc(e, *desc.transform);
    }
    if (desc.tag) {
        registry().emplace<TagComponent>(e, *desc.tag);
    }
    if (desc.light) {
        LightComponent lc;
        auto& ld = *desc.light;
        if (ld.type == "directional") {
            lc.type = LightComponent::Type::DIRECTIONAL;
        } else if (ld.type == "spot") {
            lc.type = LightComponent::Type::SPOT;
        } else {
            lc.type = LightComponent::Type::POINT;
        }
        if (ld.color) {
            lc.color = toVec3(*ld.color);
        }
        if (ld.intensity) {
            lc.intensity = *ld.intensity;
        }
        if (ld.direction) {
            lc.direction = toVec3(*ld.direction);
        }
        if (ld.range) {
            lc.range = *ld.range;
        }
        registry().emplace<LightComponent>(e, lc);
    }
    if (desc.camera) {
        CameraComponent cc;
        if (desc.camera->fov) {
            cc.fov = *desc.camera->fov;
        }
        if (desc.camera->nearPlane) {
            cc.nearPlane = *desc.camera->nearPlane;
        }
        if (desc.camera->farPlane) {
            cc.farPlane = *desc.camera->farPlane;
        }
        registry().emplace<CameraComponent>(e, cc);
        CameraController ctrl;
        if (desc.camera->yaw) {
            ctrl.yaw = *desc.camera->yaw;
        }
        if (desc.camera->pitch) {
            ctrl.pitch = *desc.camera->pitch;
        }
        if (desc.camera->speed) {
            ctrl.speed = *desc.camera->speed;
        }
        if (desc.camera->sensitivity) {
            ctrl.sensitivity = *desc.camera->sensitivity;
        }
        if (desc.camera->mode) {
            if (*desc.camera->mode == "orbit") {
                ctrl.mode = CameraController::Mode::ORBIT;
            } else if (*desc.camera->mode == "fixed" || *desc.camera->mode == "static") {
                ctrl.mode = CameraController::Mode::FIXED;
            } else {
                ctrl.mode = CameraController::Mode::FPS;
            }
        }
        registry().emplace<CameraController>(e, ctrl);
        bool makeActive = desc.camera->active.value_or(true);
        if (makeActive) {
            auto viewActive = registry().view<ActiveCameraTag>();
            std::vector<entt::entity> toRemove;
            for (auto en : viewActive) {
                toRemove.push_back(en);
            }
            for (auto en : toRemove) {
                registry().remove<ActiveCameraTag>(en);
            }
            registry().emplace<ActiveCameraTag>(e);
        }
        glm::vec3 euler{glm::radians(ctrl.pitch), glm::radians(ctrl.yaw), 0.0f};
        registry().get<TransformComponent>(e).rotation = glm::quat(euler);
    }
    if (desc.rigidbody) {
        RigidbodyComponent rb;
        auto& rd = *desc.rigidbody;
        if (rd.shape == "sphere") {
            rb.shape = RigidbodyComponent::Shape::SPHERE;
        } else if (rd.shape == "capsule") {
            rb.shape = RigidbodyComponent::Shape::CAPSULE;
        } else if (rd.shape == "cylinder") {
            rb.shape = RigidbodyComponent::Shape::CYLINDER;
        } else {
            rb.shape = RigidbodyComponent::Shape::BOX;
        }
        if (rd.halfExtents) {
            rb.halfExtents = toVec3(*rd.halfExtents);
        }
        if (rd.radius) {
            rb.radius = *rd.radius;
        }
        if (rd.height) {
            rb.height = *rd.height;
        }
        if (rd.isStatic) {
            rb.isStatic = *rd.isStatic;
        }
        if (rd.isKinematic) {
            rb.isKinematic = *rd.isKinematic;
        }
        if (rd.isSensor) {
            rb.isSensor = *rd.isSensor;
        }
        if (rd.restitution) {
            rb.restitution = *rd.restitution;
        }
        if (rd.friction) {
            rb.friction = *rd.friction;
        }
        if (rd.mass) {
            rb.mass = *rd.mass;
        }
        if (rd.linearDamping) {
            rb.linearDamping = *rd.linearDamping;
        }
        if (rd.angularDamping) {
            rb.angularDamping = *rd.angularDamping;
        }
        if (rd.gravityFactor) {
            rb.gravityFactor = *rd.gravityFactor;
        }
        if (rd.allowSleeping) {
            rb.allowSleeping = *rd.allowSleeping;
        }
        registry().emplace<RigidbodyComponent>(e, rb);
        registry().emplace<PhysicsBodyComponent>(e);
    }
    if (desc.joint) {
        PhysicsConstraintComponent cc;
        auto& jd = *desc.joint;
        if (jd.type == "point") {
            cc.type = PhysicsConstraintComponent::Type::POINT;
        } else if (jd.type == "hinge") {
            cc.type = PhysicsConstraintComponent::Type::HINGE;
        } else if (jd.type == "distance") {
            cc.type = PhysicsConstraintComponent::Type::DISTANCE;
        } else if (jd.type == "slider") {
            cc.type = PhysicsConstraintComponent::Type::SLIDER;
        } else if (jd.type == "cone") {
            cc.type = PhysicsConstraintComponent::Type::CONE;
        } else {
            cc.type = PhysicsConstraintComponent::Type::FIXED;
        }
        if (jd.point1) {
            cc.point1 = toVec3(*jd.point1);
        }
        if (jd.point2) {
            cc.point2 = toVec3(*jd.point2);
        }
        if (jd.axis1) {
            cc.axis1 = toVec3(*jd.axis1);
        }
        if (jd.axis2) {
            cc.axis2 = toVec3(*jd.axis2);
        }
        if (jd.limitsMin) {
            cc.limitsMin = *jd.limitsMin;
        }
        if (jd.limitsMax) {
            cc.limitsMax = *jd.limitsMax;
        }
        if (jd.distanceMin) {
            cc.distanceMin = *jd.distanceMin;
        }
        if (jd.distanceMax) {
            cc.distanceMax = *jd.distanceMax;
        }
        if (jd.enableLimits) {
            cc.enableLimits = *jd.enableLimits;
        }
        registry().emplace<PhysicsConstraintComponent>(e, cc);
        registry().emplace<PhysicsConstraintHandle>(e);
        m_pendingJoints.push_back(PendingJoint{.e = e, .id = jd.connectedId, .name = jd.connected});
    }
    if (desc.portal) {
        PortalComponent pc;
        pc.targetScene = desc.portal->targetScene;
        pc.targetSpawn = desc.portal->targetSpawn.value_or("");
        pc.makeActive = desc.portal->makeActive.value_or(true);
        pc.additive = desc.portal->additive.value_or(false);
        registry().emplace<PortalComponent>(e, pc);
    }
    if (desc.mesh) {
        int meshIdx = -1;
        if (desc.mesh->model) {
            auto gltf = GltfLoader::load(*desc.mesh->model, bufferManager, texManager, matManager, cmd);
            if (gltf) {
                registry().emplace<MeshModelRef>(e, *desc.mesh->model);
                std::vector<int> meshSlots;
                meshSlots.reserve(gltf->meshes.size());
                for (auto& md : gltf->meshes) {
                    uint32_t slot = allocMeshSlot();
                    m_meshes[slot] = std::move(md);
                    if (slot < m_meshOwners.size()) {
                        m_meshOwners[slot] = scene;
                    }
                    meshSlots.push_back(static_cast<int>(slot));
                }
                std::vector<entt::entity> gltfEntities;
                gltfEntities.assign(gltf->nodes.size(), entt::null);
                for (size_t i = 0; i < gltf->nodes.size(); i++) {
                    entt::entity ge = registry().create();
                    registry().emplace<SceneOwnedTag>(ge);
                    registry().emplace<BelongsToScene>(ge, scene);
                    registry().emplace<IdComponent>(ge, generateId());
                    auto& gtr = registry().emplace<TransformComponent>(ge);
                    glm::vec3 s;
                    glm::quat q;
                    glm::vec3 t;
                    glm::vec3 skew;
                    glm::vec4 persp;
                    glm::decompose(gltf->nodes[i].localTransform, s, q, t, skew, persp);
                    gtr.position = t;
                    gtr.rotation = q;
                    gtr.scale = s;
                    registry().emplace<NameComponent>(ge,
                                                      gltf->nodes[i].name.empty() ? "gltf_node" : gltf->nodes[i].name);
                    registry().emplace<HierarchyComponent>(ge);
                    gltfEntities[i] = ge;
                    if (gltf->nodes[i].meshIndex >= 0 &&
                        static_cast<size_t>(gltf->nodes[i].meshIndex) < meshSlots.size()) {
                        int actualMesh = meshSlots[static_cast<size_t>(gltf->nodes[i].meshIndex)];
                        const auto& md2 = m_meshes[actualMesh];
                        for (auto& prim : md2.primitives) {
                            MeshRendererComponent mrc;
                            mrc.meshIndex = actualMesh;
                            mrc.materialIndex = prim.materialIndex;
                            mrc.aabbMin = prim.aabbMin;
                            mrc.aabbMax = prim.aabbMax;
                            mrc.hasBounds = prim.hasBounds;
                            registry().emplace<MeshRendererComponent>(ge, mrc);
                            break;
                        }
                    }
                }
                for (size_t i = 0; i < gltf->nodes.size(); i++) {
                    for (auto childIdx : gltf->nodes[i].children) {
                        auto p = gltfEntities[i], c = gltfEntities[childIdx];
                        registry().get<TransformComponent>(c).parent = p;
                        registry().get<HierarchyComponent>(c).parent = p;
                        registry().get<HierarchyComponent>(p).children.push_back(c);
                    }
                }
                for (auto rootIdx : gltf->rootNodes) {
                    auto re = gltfEntities[rootIdx];
                    registry().get<TransformComponent>(re).parent = e;
                    registry().get<HierarchyComponent>(re).parent = e;
                    registry().get<HierarchyComponent>(e).children.push_back(re);
                }
                meshIdx = -2;
            }
        } else if (desc.mesh->primitive) {
            meshIdx = createPrimitiveMesh(*desc.mesh, bufferManager, matManager, texManager, cmd);
            if (meshIdx >= 0) {
                if (static_cast<size_t>(meshIdx) < m_meshOwners.size()) {
                    m_meshOwners[static_cast<size_t>(meshIdx)] = scene;
                }
                MeshPrimitiveRef ref;
                ref.primitive = *desc.mesh->primitive;
                if (desc.mesh->halfExtents) {
                    ref.halfExtents = toVec3(*desc.mesh->halfExtents);
                }
                if (desc.mesh->halfExtents2) {
                    ref.halfExtents2 = {(*desc.mesh->halfExtents2)[0], (*desc.mesh->halfExtents2)[1]};
                } else {
                    ref.halfExtents2 = {ref.halfExtents.x, ref.halfExtents.z};
                }
                registry().emplace<MeshPrimitiveRef>(e, ref);
            }
        }
        if (meshIdx >= 0) {
            const auto& md2 = m_meshes[meshIdx];
            MeshRendererComponent mrc;
            mrc.meshIndex = meshIdx;
            if (!md2.primitives.empty()) {
                mrc.materialIndex = md2.primitives[0].materialIndex;
                mrc.aabbMin = md2.primitives[0].aabbMin;
                mrc.aabbMax = md2.primitives[0].aabbMax;
                mrc.hasBounds = md2.primitives[0].hasBounds;
            }
            registry().emplace<MeshRendererComponent>(e, mrc);
        } else if (meshIdx == -1 && desc.mesh->primitive) {
            int idx2 = createPrimitiveMesh(*desc.mesh, bufferManager, matManager, texManager, cmd);
            if (idx2 >= 0 && static_cast<size_t>(idx2) < m_meshOwners.size()) {
                m_meshOwners[static_cast<size_t>(idx2)] = scene;
            }
            MeshPrimitiveRef ref;
            ref.primitive = *desc.mesh->primitive;
            if (desc.mesh->halfExtents) {
                ref.halfExtents = toVec3(*desc.mesh->halfExtents);
            }
            if (desc.mesh->halfExtents2) {
                ref.halfExtents2 = {(*desc.mesh->halfExtents2)[0], (*desc.mesh->halfExtents2)[1]};
            } else {
                ref.halfExtents2 = {ref.halfExtents.x, ref.halfExtents.z};
            }
            registry().emplace<MeshPrimitiveRef>(e, ref);
            const auto& md2 = m_meshes[idx2];
            MeshRendererComponent mrc;
            mrc.meshIndex = idx2;
            if (!md2.primitives.empty()) {
                mrc.materialIndex = md2.primitives[0].materialIndex;
                mrc.aabbMin = md2.primitives[0].aabbMin;
                mrc.aabbMax = md2.primitives[0].aabbMax;
                mrc.hasBounds = md2.primitives[0].hasBounds;
            }
            registry().emplace<MeshRendererComponent>(e, mrc);
        }
    }
    for (auto& child : desc.children) {
        createEntityRecursive(child, e, bufferManager, texManager, matManager, cmd, scene);
    }
    return e;
}

auto SceneManager::load(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                        MaterialManager& matManager, VkCommandBuffer cmd) -> bool {
    SceneFile file;
    std::string err;
    if (!loadSceneFile(path, file, err)) {
        std::println(stderr, "SceneManager: load failed {}: {}", path, err);
        return false;
    }
    return loadFromData(file, path, bufferManager, texManager, matManager, cmd);
}

auto SceneManager::loadFromData(const SceneFile& file, const std::string& path, BufferManager& bufferManager,
                                TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd) -> bool {
    return loadFromDataImpl(file, path, bufferManager, texManager, matManager, cmd, false, true, true) != INVALID_SCENE;
}

auto SceneManager::loadFromDataImpl(const SceneFile& file, const std::string& path, BufferManager& bufferManager,
                                    TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd,
                                    bool additive, bool makeActive, bool simulate) -> SceneHandle {
    if (!additive) {
        clear(bufferManager);
    }
    SceneHandle handle = m_nextHandle++;
    if (handle == INVALID_SCENE) {
        handle = m_nextHandle++;
    }
    for (auto& ent : file.entities) {
        createEntityRecursive(ent, entt::null, bufferManager, texManager, matManager, cmd, handle);
    }
    resolvePendingJoints();
    updateWorldTransforms();
    buildRenderObjects(&matManager);
    SceneInfo info;
    info.handle = handle;
    info.path = path;
    info.name = file.name.empty() ? std::filesystem::path(path).stem().string() : file.name;
    info.loaded = true;
    info.simulate = simulate;
    if (file.environment) {
        info.environment = *file.environment;
        info.hasEnvironment = true;
    }
    info.gravity = file.gravity;
    size_t owned = 0;
    for (auto owner : m_meshOwners) {
        if (owner == handle) {
            owned++;
        }
    }
    info.meshCount = owned;
    m_scenes.push_back(info);
    if (makeActive || m_activeScene == INVALID_SCENE) {
        setActiveScene(handle);
    }
    try {
        m_lastWriteTime = std::filesystem::last_write_time(path);
    } catch (...) {  // NOLINT(bugprone-empty-catch)
    }
    std::println("SceneManager: loaded {} as scene {} ({} entities, {} meshes)", path, handle,
                 registry().storage<entt::entity>().size(), m_meshes.size());
    return handle;
}

auto SceneManager::loadAdditive(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                                MaterialManager& matManager, VkCommandBuffer cmd, bool makeActive, bool simulate)
    -> SceneHandle {
    SceneFile file;
    std::string err;
    if (!loadSceneFile(path, file, err)) {
        std::println(stderr, "SceneManager: loadAdditive failed {}: {}", path, err);
        return INVALID_SCENE;
    }
    return loadFromDataImpl(file, path, bufferManager, texManager, matManager, cmd, true, makeActive, simulate);
}

auto SceneManager::unloadScene(SceneHandle handle, PhysicsWorld* physics, BufferManager& bufferManager) -> bool {
    auto it = std::ranges::find_if(m_scenes, [handle](const SceneInfo& s) { return s.handle == handle; });
    if (it == m_scenes.end()) {
        std::println(stderr, "SceneManager: unloadScene unknown handle {}", handle);
        return false;
    }
    std::vector<entt::entity> owned;
    for (auto e : registry().view<BelongsToScene>()) {
        if (registry().get<BelongsToScene>(e).scene != handle) {
            continue;
        }
        if (registry().all_of<DontDestroyOnLoadTag>(e)) {
            registry().get<BelongsToScene>(e).scene = INVALID_SCENE;
            continue;
        }
        owned.push_back(e);
    }
    for (auto e : owned) {
        destroyEntity(e, physics);
    }
    pruneDeadHierarchyLinks();
    std::vector<uint32_t> freed;
    for (uint32_t i = 0; i < static_cast<uint32_t>(m_meshOwners.size()); i++) {
        if (m_meshOwners[i] != handle) {
            continue;
        }
        bool referenced = false;
        for (auto e : registry().view<MeshRendererComponent>()) {
            if (registry().get<MeshRendererComponent>(e).meshIndex == static_cast<int>(i)) {
                referenced = true;
                break;
            }
        }
        if (referenced) {
            std::println("SceneManager: keeping mesh {} of unloaded scene {} (still referenced)", i, handle);
            m_meshOwners[i] = INVALID_SCENE;
            continue;
        }
        {
            std::unordered_set<VkBuffer> seenVB, seenIB;
            for (auto& prim : m_meshes[i].primitives) {
                if (prim.vertexBuffer.buffer && seenVB.insert(prim.vertexBuffer.buffer).second) {
                    bufferManager.destroyBuffer(prim.vertexBuffer);
                }
                if (prim.indexBuffer.buffer && seenIB.insert(prim.indexBuffer.buffer).second) {
                    bufferManager.destroyBuffer(prim.indexBuffer);
                }
            }
        }
        m_meshes[i].primitives.clear();
        m_meshOwners[i] = INVALID_SCENE;
        m_freeMeshes.push_back(i);
        freed.push_back(i);
    }
    if (!freed.empty()) {
        for (auto e : registry().view<MeshRendererComponent>()) {
            auto& mrc = registry().get<MeshRendererComponent>(e);
            if (std::ranges::find(freed, static_cast<uint32_t>(mrc.meshIndex)) != freed.end()) {
                mrc.meshIndex = -1;
            }
        }
    }
    m_scenes.erase(it);
    if (m_activeScene == handle) {
        m_activeScene = INVALID_SCENE;
        for (const auto& s : m_scenes) {
            if (s.loaded && (m_activeScene == INVALID_SCENE || s.handle < m_activeScene)) {
                m_activeScene = s.handle;
            }
        }
        if (m_activeScene != INVALID_SCENE) {
            setActiveScene(m_activeScene);
        } else {
            m_loadedPath.clear();
            m_hasEnvironment = false;
        }
    }
    updateWorldTransforms();
    std::println("SceneManager: unloaded scene {}", handle);
    return true;
}

auto SceneManager::applySceneEnvironment(const SceneInfo& info) -> void {
    if (info.hasEnvironment) {
        m_environment = info.environment;
        m_hasEnvironment = true;
    } else {
        m_hasEnvironment = false;
    }
    m_loadedPath = info.path;
    if (info.gravity) {
        if (auto* g = registry().ctx().find<glm::vec3>(); g != nullptr) {
            *g = toVec3(*info.gravity);
        }
    }
}

auto SceneManager::resolveSkyPath(const std::string& sky) const -> std::string {
    if (std::filesystem::exists(sky)) {
        return sky;
    }
    return (onora::EngineCfg::resourcesPath / sky).string();
}

auto SceneManager::setActiveScene(SceneHandle handle) -> std::optional<std::string> {
    const SceneInfo* info = getSceneInfo(handle);
    if (info == nullptr) {
        std::println(stderr, "SceneManager: setActiveScene unknown handle {}", handle);
        return std::nullopt;
    }
    m_activeScene = handle;
    applySceneEnvironment(*info);
    auto& ctx = registry().ctx();
    if (ctx.contains<ActiveScene>()) {
        ctx.get<ActiveScene>().handle = handle;
    } else {
        ctx.emplace<ActiveScene>(ActiveScene{handle});
    }
    if (info->hasEnvironment && info->environment.skyHdr) {
        return resolveSkyPath(*info->environment.skyHdr);
    }
    return std::nullopt;
}

auto SceneManager::activeScene() const -> SceneHandle {
    return m_activeScene;
}

auto SceneManager::sceneSimulates(SceneHandle handle) const -> bool {
    if (handle == INVALID_SCENE) {
        return true;
    }
    const SceneInfo* info = getSceneInfo(handle);
    return info == nullptr ? false : info->simulate;
}

auto SceneManager::setSceneSimulate(SceneHandle handle, bool simulate) -> void {
    for (auto& s : m_scenes) {
        if (s.handle == handle) {
            s.simulate = simulate;
            return;
        }
    }
}

auto SceneManager::sceneSimulatesEntity(entt::entity e) const -> bool {
    if (!registry().valid(e)) {
        return false;
    }
    if (registry().all_of<BelongsToScene>(e)) {
        return sceneSimulates(registry().get<BelongsToScene>(e).scene);
    }
    return true;
}

auto SceneManager::findSceneByPath(const std::string& path) const -> SceneHandle {
    for (const auto& s : m_scenes) {
        if (s.path == path || s.name == path) {
            return s.handle;
        }
    }
    return INVALID_SCENE;
}

auto SceneManager::getSceneInfo(SceneHandle handle) const -> const SceneInfo* {
    for (const auto& s : m_scenes) {
        if (s.handle == handle) {
            return &s;
        }
    }
    return nullptr;
}

auto SceneManager::loadedSceneCount() const -> size_t {
    return m_scenes.size();
}

auto SceneManager::requestSceneLoad(const std::string& path, bool additive, bool makeActive, bool simulate) -> void {
    auto& ctx = registry().ctx();
    if (!ctx.contains<SceneRequestQueue>()) {
        ctx.emplace<SceneRequestQueue>();
    }
    ctx.get<SceneRequestQueue>().pending.push_back(SceneLoadRequest{path, additive, makeActive, simulate});
}

auto SceneManager::loadAsync(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                             MaterialManager& matManager, VkCommandBuffer cmd) -> std::future<bool> {
    return std::async(std::launch::async, [this, path, &bufferManager, &texManager, &matManager, cmd]() -> bool {
        return load(path, bufferManager, texManager, matManager, cmd);
    });
}

auto SceneManager::switchScene(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                               MaterialManager& matManager, VkCommandBuffer cmd) -> bool {
    PhysicsWorld* physics = nullptr;
    if (auto* pp = registry().ctx().find<PhysicsWorld*>(); pp != nullptr) {
        physics = *pp;
    }
    if (physics != nullptr) {
        return switchScene(path, *physics, bufferManager, texManager, matManager, cmd);
    }
    clear(bufferManager);
    return load(path, bufferManager, texManager, matManager, cmd);
}

auto SceneManager::switchScene(const std::string& path, PhysicsWorld& physics, BufferManager& bufferManager,
                               TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd) -> bool {
    clear(&physics, bufferManager, true);
    SceneFile file;
    std::string err;
    if (!loadSceneFile(path, file, err)) {
        std::println(stderr, "SceneManager: switch failed {}: {}", path, err);
        return false;
    }
    return loadFromData(file, path, bufferManager, texManager, matManager, cmd);
}

auto SceneManager::serializeEntity(entt::entity e, const MaterialManager* matManager) const -> EntityDesc {
    EntityDesc out;
    if (registry().all_of<IdComponent>(e)) {
        out.id = registry().get<IdComponent>(e).id;
    }
    if (registry().all_of<NameComponent>(e)) {
        out.name = registry().get<NameComponent>(e).name;
    }
    if (registry().all_of<TransformComponent>(e)) {
        const auto& tr = registry().get<TransformComponent>(e);
        TransformDesc td;
        td.position = fromVec3(tr.position);
        td.rotation = fromQuatXyzw(tr.rotation);
        td.scale = fromVec3(tr.scale);
        out.transform = td;
    }
    if (registry().all_of<TagComponent>(e)) {
        out.tag = registry().get<TagComponent>(e).tag;
    }
    if (registry().all_of<LightComponent>(e)) {
        const auto& lc = registry().get<LightComponent>(e);
        LightDesc ld;
        switch (lc.type) {
            case LightComponent::Type::DIRECTIONAL:
                ld.type = "directional";
                break;
            case LightComponent::Type::SPOT:
                ld.type = "spot";
                break;
            case LightComponent::Type::POINT:
            default:
                ld.type = "point";
                break;
        }
        ld.color = fromVec3(lc.color);
        ld.intensity = lc.intensity;
        ld.direction = fromVec3(lc.direction);
        ld.range = lc.range;
        out.light = ld;
    }
    if (registry().all_of<CameraComponent>(e)) {
        const auto& cc = registry().get<CameraComponent>(e);
        CameraDesc cd;
        cd.fov = cc.fov;
        cd.nearPlane = cc.nearPlane;
        cd.farPlane = cc.farPlane;
        if (registry().all_of<CameraController>(e)) {
            const auto& ctrl = registry().get<CameraController>(e);
            cd.yaw = ctrl.yaw;
            cd.pitch = ctrl.pitch;
            cd.speed = ctrl.speed;
            cd.sensitivity = ctrl.sensitivity;
            cd.mode = cameraModeToString(ctrl.mode);
        }
        cd.active = registry().all_of<ActiveCameraTag>(e);
        out.camera = cd;
    }
    if (registry().all_of<PortalComponent>(e)) {
        const auto& pc = registry().get<PortalComponent>(e);
        PortalDesc pd;
        pd.targetScene = pc.targetScene;
        pd.targetSpawn = pc.targetSpawn;
        pd.makeActive = pc.makeActive;
        pd.additive = pc.additive;
        out.portal = pd;
    }
    if (registry().all_of<RigidbodyComponent>(e)) {
        const auto& rb = registry().get<RigidbodyComponent>(e);
        RigidbodyDesc rd;
        rd.shape = rigidbodyShapeToString(rb.shape);
        rd.halfExtents = fromVec3(rb.halfExtents);
        rd.radius = rb.radius;
        rd.height = rb.height;
        rd.isStatic = rb.isStatic;
        rd.isKinematic = rb.isKinematic;
        rd.isSensor = rb.isSensor;
        rd.restitution = rb.restitution;
        rd.friction = rb.friction;
        rd.mass = rb.mass;
        rd.linearDamping = rb.linearDamping;
        rd.angularDamping = rb.angularDamping;
        rd.gravityFactor = rb.gravityFactor;
        rd.allowSleeping = rb.allowSleeping;
        out.rigidbody = rd;
    }
    if (registry().all_of<PhysicsConstraintComponent>(e)) {
        const auto& cc = registry().get<PhysicsConstraintComponent>(e);
        JointDesc jd;
        jd.type = jointTypeToString(cc.type);
        if (cc.connected != entt::null && registry().valid(cc.connected) &&
            registry().all_of<IdComponent>(cc.connected)) {
            jd.connectedId = registry().get<IdComponent>(cc.connected).id;
        }
        if (cc.connected != entt::null && registry().valid(cc.connected) &&
            registry().all_of<NameComponent>(cc.connected)) {
            jd.connected = registry().get<NameComponent>(cc.connected).name;
        }
        jd.point1 = fromVec3(cc.point1);
        jd.point2 = fromVec3(cc.point2);
        jd.axis1 = fromVec3(cc.axis1);
        jd.axis2 = fromVec3(cc.axis2);
        jd.limitsMin = cc.limitsMin;
        jd.limitsMax = cc.limitsMax;
        jd.distanceMin = cc.distanceMin;
        jd.distanceMax = cc.distanceMax;
        jd.enableLimits = cc.enableLimits;
        out.joint = jd;
    }
    if (registry().all_of<MeshModelRef>(e)) {
        MeshDesc md;
        md.model = registry().get<MeshModelRef>(e).path;
        out.mesh = md;
    } else if (registry().all_of<MeshPrimitiveRef>(e)) {
        const auto& ref = registry().get<MeshPrimitiveRef>(e);
        MeshDesc md;
        md.primitive = ref.primitive;
        if (ref.primitive == "plane") {
            md.halfExtents2 = std::array<float, 2>{ref.halfExtents2.x, ref.halfExtents2.y};
        } else {
            md.halfExtents = fromVec3(ref.halfExtents);
        }
        if (registry().all_of<MeshRendererComponent>(e) && matManager != nullptr) {
            const auto& mrc = registry().get<MeshRendererComponent>(e);
            if (mrc.materialIndex < matManager->getMaterialCount()) {
                const auto& mat = matManager->getMaterial(mrc.materialIndex);
                MaterialDesc matDesc;
                matDesc.albedoFactor = std::array<float, 4>{mat.albedoFactor.x, mat.albedoFactor.y, mat.albedoFactor.z,
                                                            mat.albedoFactor.w};
                matDesc.metallic = mat.metallicFactor;
                matDesc.roughness = mat.roughnessFactor;
                matDesc.alphaCutoff = mat.alphaCutoff;
                if (mat.alphaMode == AlphaMode::BLEND) {
                    matDesc.alphaMode = "blend";
                }
                md.material = matDesc;
            }
        }
        out.mesh = md;
    }
    if (registry().all_of<HierarchyComponent>(e)) {
        for (auto child : registry().get<HierarchyComponent>(e).children) {
            if (!registry().valid(child)) {
                continue;
            }
            out.children.push_back(serializeEntity(child, matManager));
        }
    }
    return out;
}

auto SceneManager::serializeScene(SceneHandle handle, const MaterialManager* matManager) const -> SceneFile {
    SceneFile file;
    const SceneInfo* info = getSceneInfo(handle);
    if (info != nullptr) {
        file.name = info->name;
        if (info->hasEnvironment) {
            file.environment = info->environment;
        }
        file.gravity = info->gravity;
    } else {
        file.name = m_loadedPath.empty() ? "scene" : std::filesystem::path(m_loadedPath).stem().string();
        if (m_hasEnvironment) {
            file.environment = m_environment;
        }
        if (auto* g = registry().ctx().find<glm::vec3>(); g != nullptr) {
            file.gravity = std::array<float, 3>{(*g).x, (*g).y, (*g).z};
        }
    }
    auto belongsTo = [this](entt::entity e) -> SceneHandle {
        if (registry().all_of<BelongsToScene>(e)) {
            return registry().get<BelongsToScene>(e).scene;
        }
        return INVALID_SCENE;
    };
    auto view = registry().view<TransformComponent>();
    for (auto e : view) {
        if (belongsTo(e) != handle) {
            continue;
        }
        const auto& tr = view.get<TransformComponent>(e);
        if (tr.parent != entt::null && registry().valid(tr.parent)) {
            continue;
        }
        if (registry().all_of<MeshRendererComponent>(e) && !registry().all_of<MeshModelRef>(e) &&
            !registry().all_of<MeshPrimitiveRef>(e)) {
            continue;
        }
        file.entities.push_back(serializeEntity(e, matManager));
    }
    return file;
}

auto SceneManager::serializeAllScenes(const MaterialManager* matManager) const -> std::vector<SceneSnapshot> {
    std::vector<SceneSnapshot> out;
    for (const auto& s : m_scenes) {
        out.push_back(SceneSnapshot{s.path, serializeScene(s.handle, matManager), s.simulate});
    }
    SceneFile loose = serializeScene(INVALID_SCENE, matManager);
    if (!loose.entities.empty()) {
        out.push_back(SceneSnapshot{"", std::move(loose), true});
    }
    return out;
}

auto SceneManager::serialize(const MaterialManager* matManager) const -> SceneFile {
    SceneFile file;
    file.name = m_loadedPath.empty() ? "scene" : std::filesystem::path(m_loadedPath).stem().string();
    if (m_hasEnvironment) {
        file.environment = m_environment;
    }
    if (auto* g = registry().ctx().find<glm::vec3>(); g != nullptr) {
        file.gravity = std::array<float, 3>{(*g).x, (*g).y, (*g).z};
    }
    auto view = registry().view<TransformComponent>();
    for (auto e : view) {
        const auto& tr = view.get<TransformComponent>(e);
        if (tr.parent != entt::null && registry().valid(tr.parent)) {
            continue;
        }
        if (registry().all_of<MeshRendererComponent>(e) && !registry().all_of<MeshModelRef>(e) &&
            !registry().all_of<MeshPrimitiveRef>(e)) {
            continue;
        }
        file.entities.push_back(serializeEntity(e, matManager));
    }
    return file;
}

auto SceneManager::save(const std::string& path, const MaterialManager* matManager) const -> bool {
    SceneFile file = serialize(matManager);
    std::string err;
    if (!saveSceneFile(path, file, err)) {
        std::println(stderr, "SceneManager: save failed {}: {}", path, err);
        return false;
    }
    return true;
}

auto SceneManager::updateWorldTransforms() -> void {
    ::updateWorldTransforms(registry());
}

auto SceneManager::buildRenderObjects(const MaterialManager* matManager) -> const std::vector<RenderObject>& {
    m_renderObjects.clear();
    auto view = registry().view<TransformComponent, MeshRendererComponent>();
    for (auto e : view) {
        auto& tr = view.get<TransformComponent>(e);
        auto& mr = view.get<MeshRendererComponent>(e);
        if (mr.meshIndex < 0 || static_cast<size_t>(mr.meshIndex) >= m_meshes.size()) {
            continue;
        }
        const auto& meshData = m_meshes[mr.meshIndex];
        for (auto& prim : meshData.primitives) {
            RenderObject obj{};
            obj.mesh = const_cast<MeshPrimitive*>(&prim);
            obj.transform = tr.world;
            obj.material = prim.materialIndex;
            uint64_t isBlend = 0;
            if (matManager) {
                isBlend = (matManager->getAlphaMode(obj.material) == AlphaMode::BLEND) ? 1ULL : 0ULL;
            }
            auto matKey = static_cast<uint64_t>(obj.material & 0x7FFFFFFF);
            auto meshKey =
                static_cast<uint64_t>(reinterpret_cast<uintptr_t>(obj.mesh->vertexBuffer.buffer) & 0xFFFFFFFF);
            obj.sortKey = (isBlend << 63) | (matKey << 32) | meshKey;
            m_renderObjects.push_back(obj);
        }
    }
    return m_renderObjects;
}

auto SceneManager::enableHotReload(const std::string& path, const HotReloadContext& ctx) -> void {
    enableHotReload(path, ctx.bufferManager, ctx.texManager, ctx.matManager, ctx.device, ctx.queue, ctx.pool);
}
auto SceneManager::enableHotReload(const std::string& path, BufferManager* bufferManager, TextureManager* texManager,
                                   MaterialManager* matManager, VkDevice device, VkQueue queue, VkCommandPool pool)
    -> void {
    disableHotReload();
    m_hotReloadPath = path;
    m_hotReloadBufferManager = bufferManager;
    m_hotReloadTexManager = texManager;
    m_hotReloadMatManager = matManager;
    m_hotReloadDevice = device;
    m_hotReloadQueue = queue;
    m_hotReloadPool = pool;
    try {
        m_lastWriteTime = std::filesystem::last_write_time(path);
    } catch (...) {  // NOLINT(bugprone-empty-catch)
    }
    m_hotReloadEnabled = true;
    m_hotReloadThread = std::thread([this]() -> void {
        while (m_hotReloadEnabled) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            try {
                auto t = std::filesystem::last_write_time(m_hotReloadPath);
                if (t != m_lastWriteTime) {
                    m_lastWriteTime = t;
                    m_hotReloadDirty = true;
                }
            } catch (...) {  // NOLINT(bugprone-empty-catch)
            }
        }
    });
}

auto SceneManager::disableHotReload() -> void {
    m_hotReloadEnabled = false;
    if (m_hotReloadThread.joinable()) {
        m_hotReloadThread.join();
    }
}

auto SceneManager::pollHotReload() -> void {
    (void)consumeHotReload();
}

auto SceneManager::consumeHotReload() -> bool {
    if (!m_hotReloadDirty) {
        return false;
    }
    m_hotReloadDirty = false;
    return true;
}

auto SceneManager::instantiatePrefab(const std::string& glbPath, const glm::mat4& transform,
                                     BufferManager& bufferManager, TextureManager& texManager,
                                     MaterialManager& matManager, VkCommandBuffer cmd) -> std::vector<entt::entity> {
    auto gltf = GltfLoader::load(glbPath, bufferManager, texManager, matManager, cmd);
    if (!gltf) {
        return {};
    }
    std::vector<int> meshSlots;
    meshSlots.reserve(gltf->meshes.size());
    for (auto& md : gltf->meshes) {
        uint32_t slot = allocMeshSlot();
        m_meshes[slot] = std::move(md);
        if (slot < m_meshOwners.size()) {
            m_meshOwners[slot] = m_activeScene;
        }
        meshSlots.push_back(static_cast<int>(slot));
    }
    std::vector<entt::entity> entities;
    entities.assign(gltf->nodes.size(), entt::null);
    for (size_t i = 0; i < gltf->nodes.size(); i++) {
        entt::entity e = registry().create();
        registry().emplace<SceneOwnedTag>(e);
        registry().emplace<BelongsToScene>(e, m_activeScene);
        registry().emplace<IdComponent>(e, generateId());
        auto& tr = registry().emplace<TransformComponent>(e);
        glm::vec3 s;
        glm::quat q;
        glm::vec3 t;
        glm::vec3 skew;
        glm::vec4 persp;
        glm::decompose(gltf->nodes[i].localTransform, s, q, t, skew, persp);
        tr.position = t;
        tr.rotation = q;
        tr.scale = s;
        registry().emplace<NameComponent>(e, gltf->nodes[i].name.empty() ? "prefab_node" : gltf->nodes[i].name);
        registry().emplace<HierarchyComponent>(e);
        if (gltf->nodes[i].meshIndex >= 0 && static_cast<size_t>(gltf->nodes[i].meshIndex) < meshSlots.size()) {
            int actualMesh = meshSlots[static_cast<size_t>(gltf->nodes[i].meshIndex)];
            const auto& md2 = m_meshes[actualMesh];
            for (auto& prim : md2.primitives) {
                MeshRendererComponent mrc;
                mrc.meshIndex = actualMesh;
                mrc.materialIndex = prim.materialIndex;
                mrc.aabbMin = prim.aabbMin;
                mrc.aabbMax = prim.aabbMax;
                mrc.hasBounds = prim.hasBounds;
                registry().emplace<MeshRendererComponent>(e, mrc);
                break;
            }
        }
        entities[i] = e;
    }
    for (size_t i = 0; i < gltf->nodes.size(); i++) {
        for (auto childIdx : gltf->nodes[i].children) {
            auto p = entities[i], c = entities[childIdx];
            registry().get<TransformComponent>(c).parent = p;
            registry().get<HierarchyComponent>(c).parent = p;
            registry().get<HierarchyComponent>(p).children.push_back(c);
        }
    }
    std::vector<entt::entity> roots;
    for (auto rootIdx : gltf->rootNodes) {
        auto re = entities[rootIdx];
        auto& tr = registry().get<TransformComponent>(re);
        glm::vec3 s;
        glm::quat q;
        glm::vec3 t;
        glm::vec3 skew;
        glm::vec4 persp;
        glm::decompose(transform, s, q, t, skew, persp);
        tr.position += t;
        roots.push_back(re);
    }
    if (!roots.empty()) {
        registry().emplace_or_replace<MeshModelRef>(roots[0], glbPath);
    }
    updateWorldTransforms();
    return roots;
}

auto SceneManager::instantiateScene(const std::string& scenePath, BufferManager& bufferManager,
                                    TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd)
    -> entt::entity {
    SceneFile file;
    std::string err;
    if (!loadSceneFile(scenePath, file, err)) {
        std::println(stderr, "SceneManager: instantiate failed {}: {}", scenePath, err);
        return entt::null;
    }
    std::unordered_map<uint64_t, uint64_t> remap;
    std::function<void(EntityDesc&)> freshIds = [&](EntityDesc& d) -> void {
        uint64_t fresh = generateId();
        if (d.id) {
            remap[*d.id] = fresh;
        }
        d.id = fresh;
        for (auto& c : d.children) {
            freshIds(c);
        }
    };
    for (auto& ent : file.entities) {
        freshIds(ent);
    }
    std::function<void(EntityDesc&)> remapJoints = [&](EntityDesc& d) -> void {
        if (d.joint && d.joint->connectedId) {
            auto it = remap.find(*d.joint->connectedId);
            if (it != remap.end()) {
                d.joint->connectedId = it->second;
            } else {
                d.joint->connectedId.reset();
            }
        }
        for (auto& c : d.children) {
            remapJoints(c);
        }
    };
    for (auto& ent : file.entities) {
        remapJoints(ent);
    }
    SceneHandle handle = m_nextHandle++;
    if (handle == INVALID_SCENE) {
        handle = m_nextHandle++;
    }
    SceneInfo info;
    info.handle = handle;
    info.path = scenePath;
    info.name = file.name.empty() ? std::filesystem::path(scenePath).stem().string() : file.name;
    info.loaded = true;
    info.simulate = true;
    if (file.environment) {
        info.environment = *file.environment;
        info.hasEnvironment = true;
    }
    info.gravity = file.gravity;
    entt::entity first = entt::null;
    for (auto& ent : file.entities) {
        entt::entity e = createEntityRecursive(ent, entt::null, bufferManager, texManager, matManager, cmd, handle);
        if (first == entt::null) {
            first = e;
        }
    }
    size_t owned = 0;
    for (auto owner : m_meshOwners) {
        if (owner == handle) {
            owned++;
        }
    }
    info.meshCount = owned;
    m_scenes.push_back(info);
    resolvePendingJoints();
    updateWorldTransforms();
    return first;
}

auto SceneManager::addMesh(MeshData&& mesh) -> uint32_t {
    uint32_t idx = allocMeshSlot();
    m_meshes[idx] = std::move(mesh);
    return idx;
}
