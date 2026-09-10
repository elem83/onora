#define GLM_ENABLE_EXPERIMENTAL
#include "scene_manager.h"

#include "ecs/transform_system.h"
#include "resources/gltf_loader.h"
#include "resources/primitive_mesh.h"

#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <print>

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
}  // namespace

SceneManager::SceneManager() {
    m_renderObjects.reserve(20000);
    m_meshes.reserve(32);
}
SceneManager::~SceneManager() {
    disableHotReload();
}

auto SceneManager::clear(BufferManager& bufferManager) -> void {
    for (auto& mesh : m_meshes) {
        for (auto& prim : mesh.primitives) {
            bufferManager.destroyBuffer(prim.vertexBuffer);
            bufferManager.destroyBuffer(prim.indexBuffer);
        }
    }
    m_meshes.clear();
    m_renderObjects.clear();
    registry().clear();
    m_loadedPath.clear();
    m_hasEnvironment = false;
}

auto SceneManager::destroy(BufferManager& bufferManager) -> void {
    disableHotReload();
    clear(bufferManager);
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
    int outIdx = static_cast<int>(m_meshes.size());
    m_meshes.push_back(std::move(data));
    return outIdx;
}

auto SceneManager::createEntityRecursive(const EntityDesc& desc, entt::entity parent, BufferManager& bufferManager,
                                         TextureManager& texManager, MaterialManager& matManager, VkCommandBuffer cmd)
    -> entt::entity {
    entt::entity e = registry().create();
    registry().emplace<SceneOwnedTag>(e);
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
        if (jd.connected) {
            for (auto en : registry().view<NameComponent>()) {
                if (registry().get<NameComponent>(en).name == *jd.connected) {
                    cc.connected = en;
                    break;
                }
            }
        }
        registry().emplace<PhysicsConstraintComponent>(e, cc);
        registry().emplace<PhysicsConstraintHandle>(e);
    }
    if (desc.mesh) {
        int meshIdx = -1;
        if (desc.mesh->model) {
            auto gltf = GltfLoader::load(*desc.mesh->model, bufferManager, texManager, matManager, cmd);
            if (gltf) {
                auto baseMesh = static_cast<uint32_t>(m_meshes.size());
                for (auto& md : gltf->meshes) {
                    m_meshes.push_back(std::move(md));
                }
                std::vector<entt::entity> gltfEntities;
                gltfEntities.assign(gltf->nodes.size(), entt::null);
                for (size_t i = 0; i < gltf->nodes.size(); i++) {
                    entt::entity ge = registry().create();
                    registry().emplace<SceneOwnedTag>(ge);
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
                    if (gltf->nodes[i].meshIndex >= 0) {
                        int actualMesh = static_cast<int>(baseMesh + gltf->nodes[i].meshIndex);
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
        createEntityRecursive(child, e, bufferManager, texManager, matManager, cmd);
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
    clear(bufferManager);
    m_loadedPath = path;
    if (file.environment) {
        m_environment = *file.environment;
        m_hasEnvironment = true;
    }
    (void)file.gravity;
    for (auto& ent : file.entities) {
        createEntityRecursive(ent, entt::null, bufferManager, texManager, matManager, cmd);
    }
    updateWorldTransforms();
    buildRenderObjects(&matManager);
    try {
        m_lastWriteTime = std::filesystem::last_write_time(path);
    } catch (...) {  // NOLINT(bugprone-empty-catch)
    }
    std::println("SceneManager: loaded {} ({} entities, {} meshes)", path, registry().storage<entt::entity>().size(),
                 m_meshes.size());
    return true;
}

auto SceneManager::loadAsync(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                             MaterialManager& matManager, VkCommandBuffer cmd) -> std::future<bool> {
    return std::async(std::launch::async, [this, path, &bufferManager, &texManager, &matManager, cmd]() -> bool {
        return load(path, bufferManager, texManager, matManager, cmd);
    });
}

auto SceneManager::switchScene(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                               MaterialManager& matManager, VkCommandBuffer cmd) -> bool {
    clear(bufferManager);
    return load(path, bufferManager, texManager, matManager, cmd);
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
    auto baseMesh = static_cast<uint32_t>(m_meshes.size());
    for (auto& md : gltf->meshes) {
        m_meshes.push_back(std::move(md));
    }
    std::vector<entt::entity> entities;
    entities.assign(gltf->nodes.size(), entt::null);
    for (size_t i = 0; i < gltf->nodes.size(); i++) {
        entt::entity e = registry().create();
        registry().emplace<SceneOwnedTag>(e);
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
        registry().emplace<NameComponent>(e, gltf->nodes[i].name);
        registry().emplace<HierarchyComponent>(e);
        if (gltf->nodes[i].meshIndex >= 0) {
            int actualMesh = static_cast<int>(baseMesh + gltf->nodes[i].meshIndex);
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
    updateWorldTransforms();
    return roots;
}

auto SceneManager::addMesh(MeshData&& mesh) -> uint32_t {
    auto idx = static_cast<uint32_t>(m_meshes.size());
    m_meshes.push_back(std::move(mesh));
    return idx;
}
