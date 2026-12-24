#include "runtime/physics.hpp"

#include "runtime/physics_bake.hpp"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <sstream>

#include <algorithm>
#include <mutex>
#include <print>
#include <thread>
#include <unordered_map>
#include <vector>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/AllowedDOFs.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/SoftBody/SoftBodySharedSettings.h>
#include <Jolt/RegisterTypes.h>

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

namespace onora {

namespace {

namespace layers {
constexpr JPH::ObjectLayer kNonMoving = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::ObjectLayer kNumLayers = 2;
}  // namespace layers

namespace broad_phase_layers {
constexpr JPH::BroadPhaseLayer kNonMoving(0);
constexpr JPH::BroadPhaseLayer kMoving(1);
constexpr JPH::uint kNumLayers = 2;
}  // namespace broad_phase_layers

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
   public:
    auto ShouldCollide(const JPH::ObjectLayer a, const JPH::ObjectLayer b) const -> bool override {
        if (a == layers::kNonMoving) {
            return b == layers::kMoving;
        }
        return true;
    }
};

class BroadPhaseLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
   public:
    BroadPhaseLayerInterfaceImpl() {
        objectToBroadPhase_[layers::kNonMoving] = broad_phase_layers::kNonMoving;
        objectToBroadPhase_[layers::kMoving] = broad_phase_layers::kMoving;
    }

    auto GetNumBroadPhaseLayers() const -> JPH::uint override {
        return broad_phase_layers::kNumLayers;
    }

    auto GetBroadPhaseLayer(const JPH::ObjectLayer layer) const -> JPH::BroadPhaseLayer override {
        return objectToBroadPhase_[layer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    auto GetBroadPhaseLayerName(const JPH::BroadPhaseLayer layer) const -> const char* override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(layer)) {
            case 0:
                return "NON_MOVING";
            case 1:
                return "MOVING";
            default:
                return "INVALID";
        }
    }
#endif

   private:
    JPH::BroadPhaseLayer objectToBroadPhase_[layers::kNumLayers];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
   public:
    auto ShouldCollide(const JPH::ObjectLayer a, const JPH::BroadPhaseLayer b) const -> bool override {
        if (a == layers::kNonMoving) {
            return b == broad_phase_layers::kMoving;
        }
        return true;
    }
};

class ContactListenerImpl final : public JPH::ContactListener {
   public:
    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& ioSettings) override {
        (void)ioSettings;
        const Entity e1{body1.GetUserData()};
        const Entity e2{body2.GetUserData()};
        if (e1.isNull() || e2.isNull()) {
            return;
        }

        const bool sensor1 = body1.IsSensor();
        const bool sensor2 = body2.IsSensor();
        const std::scoped_lock lock(mutex_);

        if (sensor1 || sensor2) {
            const uint64_t pairKey = makePairKey(body1.GetID(), body2.GetID());
            auto it = activeSensorPairs_.find(pairKey);
            if (it == activeSensorPairs_.end()) {
                activeSensorPairs_.emplace(pairKey, SensorPair{
                                                        .e1 = e1,
                                                        .e2 = e2,
                                                        .sensor1 = sensor1,
                                                        .sensor2 = sensor2,
                                                        .contactCount = 1,
                                                    });
                if (sensor1) {
                    triggerEvents_.push_back(TriggerEvent{.trigger = e1, .other = e2, .entered = true});
                }
                if (sensor2) {
                    triggerEvents_.push_back(TriggerEvent{.trigger = e2, .other = e1, .entered = true});
                }
            } else {
                ++it->second.contactCount;
            }
            return;
        }

        glm::vec3 point{0.0F};
        if (!manifold.mRelativeContactPointsOn1.empty()) {
            const JPH::RVec3 p = manifold.GetWorldSpaceContactPointOn1(0);
            point = {static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ())};
        }
        const glm::vec3 normal{manifold.mWorldSpaceNormal.GetX(), manifold.mWorldSpaceNormal.GetY(),
                               manifold.mWorldSpaceNormal.GetZ()};
        collisionEvents_.push_back(CollisionEvent{.a = e1, .b = e2, .point = point, .normal = normal});
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& subShapePair) override {
        const uint64_t pairKey = makePairKey(subShapePair.GetBody1ID(), subShapePair.GetBody2ID());
        const std::scoped_lock lock(mutex_);
        const auto it = activeSensorPairs_.find(pairKey);
        if (it == activeSensorPairs_.end()) {
            return;
        }
        if (it->second.contactCount > 1U) {
            --it->second.contactCount;
            return;
        }
        const SensorPair pair = it->second;
        activeSensorPairs_.erase(it);
        if (pair.sensor1) {
            triggerEvents_.push_back(TriggerEvent{.trigger = pair.e1, .other = pair.e2, .entered = false});
        }
        if (pair.sensor2) {
            triggerEvents_.push_back(TriggerEvent{.trigger = pair.e2, .other = pair.e1, .entered = false});
        }
    }

    auto drainTriggers() -> std::vector<TriggerEvent> {
        const std::scoped_lock lock(mutex_);
        std::vector<TriggerEvent> out = std::move(triggerEvents_);
        triggerEvents_.clear();
        return out;
    }

    auto drainCollisions() -> std::vector<CollisionEvent> {
        const std::scoped_lock lock(mutex_);
        std::vector<CollisionEvent> out = std::move(collisionEvents_);
        collisionEvents_.clear();
        return out;
    }

    void clearState() {
        const std::scoped_lock lock(mutex_);
        triggerEvents_.clear();
        collisionEvents_.clear();
        activeSensorPairs_.clear();
    }

   private:
    struct SensorPair {
        Entity e1;
        Entity e2;
        bool sensor1 = false;
        bool sensor2 = false;
        uint32_t contactCount = 1;
    };

    static auto makePairKey(JPH::BodyID a, JPH::BodyID b) -> uint64_t {
        const uint32_t ia = a.GetIndexAndSequenceNumber();
        const uint32_t ib = b.GetIndexAndSequenceNumber();
        const uint32_t lo = std::min(ia, ib);
        const uint32_t hi = std::max(ia, ib);
        return (static_cast<uint64_t>(hi) << 32U) | static_cast<uint64_t>(lo);
    }

    std::mutex mutex_;
    std::vector<TriggerEvent> triggerEvents_;
    std::vector<CollisionEvent> collisionEvents_;
    std::unordered_map<uint64_t, SensorPair> activeSensorPairs_;
};

auto loadBakedMeshShape(const std::string& assetPath) -> JPH::ShapeRefC {
    const std::filesystem::path path = bakedPhysicsPath(assetPath, "cache/physics");
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return nullptr;
    }
    char magic[4]{};
    in.read(magic, 4);
    if (!in || std::string_view{magic, 4} != "ONP1") {
        std::println(stderr, "physics: '{}' is not a baked physics shape, ignoring it", path.string());
        return nullptr;
    }
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    stream << in.rdbuf();
    JPH::StreamInWrapper streamIn(stream);
    const JPH::Shape::ShapeResult result = JPH::Shape::sRestoreFromBinaryState(streamIn);
    if (result.HasError()) {
        std::println(stderr, "physics: failed to restore baked shape '{}': {}", path.string(),
                     result.GetError().c_str());
        return nullptr;
    }
    return result.Get();
}

auto eulerDegToGlmQuat(const glm::vec3& deg) -> glm::quat {
    return glm::angleAxis(glm::radians(deg.y), glm::vec3{0.0F, 1.0F, 0.0F}) *
           glm::angleAxis(glm::radians(deg.x), glm::vec3{1.0F, 0.0F, 0.0F}) *
           glm::angleAxis(glm::radians(deg.z), glm::vec3{0.0F, 0.0F, 1.0F});
}

auto eulerDegToJphQuat(const glm::vec3& deg) -> JPH::Quat {
    const glm::quat q = eulerDegToGlmQuat(deg);
    return JPH::Quat(q.x, q.y, q.z, q.w);
}

auto jphQuatToGlm(const JPH::Quat& jq) -> glm::quat {
    return glm::quat{jq.GetW(), jq.GetX(), jq.GetY(), jq.GetZ()};
}

auto buildMeshShape(const std::string& name, const std::string& assetPath, const glm::vec3& scale,
                    const blutmond::Scene* scene) -> JPH::ShapeRefC {
    if (scene == nullptr || assetPath.empty()) {
        return nullptr;
    }
    const glm::vec3 bakedScaleCheck = glm::abs(scale - glm::vec3{1.0F});
    if (bakedScaleCheck.x < 1e-4F && bakedScaleCheck.y < 1e-4F && bakedScaleCheck.z < 1e-4F) {
        if (JPH::ShapeRefC baked = loadBakedMeshShape(assetPath); baked != nullptr) {
            std::println("physics: loaded baked mesh shape for '{}'", name);
            return baked;
        }
    }
    const CpuScene* cpu = nullptr;
    const auto& assets = scene->assets();
    for (uint32_t i = 0; i < assets.capacity(); ++i) {
        const auto* asset = assets.liveAt(i);
        if (asset != nullptr && asset->path == assetPath) {
            cpu = &asset->cpu;
            break;
        }
    }
    if (cpu == nullptr || cpu->meshGroups.empty()) {
        return nullptr;
    }

    JPH::TriangleList triangles;
    const glm::vec3 absScale = glm::abs(scale);
    for (const CpuEntity& ce : cpu->entities) {
        if (ce.meshGroupIndex >= cpu->meshGroups.size()) {
            continue;
        }
        const MeshInput& mesh = cpu->meshGroups[ce.meshGroupIndex].mesh;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            auto xform = [&](const uint32_t idx) -> JPH::Float3 {
                const glm::vec3 p = glm::vec3{ce.world * glm::vec4{mesh.positions[idx], 1.0F}} * absScale;
                return JPH::Float3(p.x, p.y, p.z);
            };
            triangles.push_back(
                JPH::Triangle(xform(mesh.indices[i]), xform(mesh.indices[i + 1]), xform(mesh.indices[i + 2])));
        }
    }
    if (triangles.empty()) {
        return nullptr;
    }
    if (triangles.size() > 200000) {
        std::println(stderr,
                     "physics: building unbaked mesh shape for '{}' ({} triangles); run scripts/bake_physics.sh to "
                     "prebake it",
                     name, triangles.size());
    }

    JPH::MeshShapeSettings settings(std::move(triangles));
    const JPH::ShapeSettings::ShapeResult res = settings.Create();
    if (res.HasError()) {
        std::println(stderr, "physics: MeshShape failed for '{}': {}", name, res.GetError().c_str());
        return nullptr;
    }
    return res.Get();
}

auto createEntityShape(const std::string& name, const TransformComponent& xform, const ColliderComponent& col,
                       const MeshComponent* mesh, const blutmond::Scene* scene) -> JPH::ShapeRefC {
    const glm::vec3 absScale = glm::max(glm::abs(xform.scale), glm::vec3{0.01F});
    JPH::ShapeRefC baseShape;

    switch (col.shape) {
        case ColliderShape::Sphere: {
            const float maxScale = std::max({absScale.x, absScale.y, absScale.z});
            const float radius = std::max(col.radius * maxScale, 0.05F);
            baseShape = new JPH::SphereShape(radius);
            break;
        }
        case ColliderShape::Capsule: {
            const float xzScale = std::max(absScale.x, absScale.z);
            const float radius = std::max(col.radius * xzScale, 0.05F);
            const float halfHeight = std::max(col.halfHeight * absScale.y, 0.05F);
            baseShape = new JPH::CapsuleShape(halfHeight, radius);
            break;
        }
        case ColliderShape::Cylinder: {
            const float xzScale = std::max(absScale.x, absScale.z);
            const float radius = std::max(col.radius * xzScale, 0.05F);
            const float halfHeight = std::max(col.halfHeight * absScale.y, 0.05F);
            baseShape = new JPH::CylinderShape(halfHeight, radius);
            break;
        }
        case ColliderShape::Mesh: {
            const std::string assetPath = mesh != nullptr ? mesh->asset : std::string{};
            baseShape = buildMeshShape(name, assetPath, xform.scale, scene);
            if (baseShape == nullptr) {
                const glm::vec3 halfExtents = glm::max(col.halfExtents * absScale, glm::vec3{0.05F});
                baseShape = new JPH::BoxShape(JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z));
            }
            break;
        }
        case ColliderShape::Box:
        default: {
            const glm::vec3 halfExtents = glm::max(col.halfExtents * absScale, glm::vec3{0.05F});
            baseShape = new JPH::BoxShape(JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z));
            break;
        }
    }

    const glm::vec3 offset = col.offset * absScale;
    if (glm::dot(offset, offset) > 1e-8F) {
        return new JPH::RotatedTranslatedShape(JPH::Vec3(offset.x, offset.y, offset.z), JPH::Quat::sIdentity(),
                                               baseShape);
    }
    return baseShape;
}

auto computeAllowedDofs(const RigidBodyComponent& rb) -> JPH::EAllowedDOFs {
    JPH::EAllowedDOFs dofs = JPH::EAllowedDOFs::All;
    if (rb.lockRotationX) {
        dofs = dofs & ~JPH::EAllowedDOFs::RotationX;
    }
    if (rb.lockRotationY) {
        dofs = dofs & ~JPH::EAllowedDOFs::RotationY;
    }
    if (rb.lockRotationZ) {
        dofs = dofs & ~JPH::EAllowedDOFs::RotationZ;
    }
    return dofs;
}

struct DynamicBodyState {
    Entity entity = Entity::null();
    JPH::BodyID bodyId;
    glm::vec3 prevPos{0.0F};
    glm::vec3 currPos{0.0F};
    glm::quat prevRot{1.0F, 0.0F, 0.0F, 0.0F};
    glm::quat currRot{1.0F, 0.0F, 0.0F, 0.0F};
    glm::vec3 scale{1.0F};
    bool dirty = false;
};

}  // namespace

struct PhysicsWorld::Impl {
    static constexpr uint32_t kMaxBodies = 8192;
    static constexpr uint32_t kMaxBodyPairs = 16384;
    static constexpr uint32_t kMaxContactConstraints = 8192;

    JPH::TempAllocatorImpl tempAllocator{32U * 1024U * 1024U};
    JPH::JobSystemThreadPool jobSystem{JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                       static_cast<int>(std::max(1U, std::thread::hardware_concurrency() - 1U))};
    BroadPhaseLayerInterfaceImpl broadPhaseInterface;
    ObjectVsBroadPhaseLayerFilterImpl objectVsBroadPhaseFilter;
    ObjectLayerPairFilterImpl objectLayerPairFilter;
    ContactListenerImpl contactListener;
    JPH::PhysicsSystem physicsSystem;
    SparseSet<JPH::BodyID> bodyPool;
    SparseSet<size_t> simBodyIndex;
    std::vector<DynamicBodyState> dynamicBodies;
    std::vector<Entity> movedScratch;

    Impl() {
        physicsSystem.Init(kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints, broadPhaseInterface,
                           objectVsBroadPhaseFilter, objectLayerPairFilter);
        physicsSystem.SetGravity(JPH::Vec3(0.0F, -9.81F, 0.0F));
        physicsSystem.SetContactListener(&contactListener);
    }

    void addEntityBody(const Entity entity, const World& world, const blutmond::Scene* scene) {
        const auto* xform = world.tryGet<TransformComponent>(entity);
        const auto* rb = world.tryGet<RigidBodyComponent>(entity);
        if (xform == nullptr || rb == nullptr || rb->motion == BodyMotion::None) {
            return;
        }
        const ColliderComponent defaultCol{};
        const ColliderComponent* col = world.tryGet<ColliderComponent>(entity);
        const ColliderComponent& activeCol = col != nullptr ? *col : defaultCol;
        const MeshComponent* mesh = world.tryGet<MeshComponent>(entity);
        const NameComponent* nameComp = world.tryGet<NameComponent>(entity);
        const std::string entName = nameComp != nullptr ? nameComp->name : std::string{"Entity"};

        const JPH::ShapeRefC shape = createEntityShape(entName, *xform, activeCol, mesh, scene);
        if (shape == nullptr) {
            return;
        }

        JPH::EMotionType jphMotion = JPH::EMotionType::Static;
        JPH::ObjectLayer layer = layers::kNonMoving;
        if (activeCol.shape != ColliderShape::Mesh) {
            if (rb->motion == BodyMotion::Dynamic) {
                jphMotion = JPH::EMotionType::Dynamic;
                layer = layers::kMoving;
            } else if (rb->motion == BodyMotion::Kinematic) {
                jphMotion = JPH::EMotionType::Kinematic;
                layer = layers::kMoving;
            }
        }

        const glm::quat initRot = eulerDegToGlmQuat(xform->rotationDeg);
        JPH::BodyCreationSettings settings(shape, JPH::RVec3(xform->position.x, xform->position.y, xform->position.z),
                                           JPH::Quat(initRot.x, initRot.y, initRot.z, initRot.w), jphMotion, layer);
        settings.mUserData = entity.raw;
        settings.mIsSensor = activeCol.isTrigger;
        settings.mRestitution = std::clamp(rb->restitution, 0.0F, 1.0F);
        settings.mFriction = std::max(rb->friction, 0.0F);
        settings.mAllowedDOFs = computeAllowedDofs(*rb);
        if (jphMotion == JPH::EMotionType::Dynamic) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = std::max(rb->mass, 0.01F);
        }

        JPH::BodyInterface& bi = physicsSystem.GetBodyInterface();
        const JPH::BodyID bodyId =
            bi.CreateAndAddBody(settings, jphMotion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate
                                                                                : JPH::EActivation::Activate);
        bodyPool.emplace(entity, bodyId);
        if (jphMotion == JPH::EMotionType::Dynamic || jphMotion == JPH::EMotionType::Kinematic) {
            simBodyIndex.emplace(entity, dynamicBodies.size());
            dynamicBodies.push_back(DynamicBodyState{
                .entity = entity,
                .bodyId = bodyId,
                .prevPos = xform->position,
                .currPos = xform->position,
                .prevRot = initRot,
                .currRot = initRot,
                .scale = xform->scale,
                .dirty = false,
            });
        }
    }
};

PhysicsWorld::PhysicsWorld() {
    ensureJoltInitialized();
    impl_ = std::make_unique<Impl>();
}

PhysicsWorld::~PhysicsWorld() {
    clear();
}

void PhysicsWorld::clear() {
    if (!impl_) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    for (const JPH::BodyID id : impl_->bodyPool.data()) {
        if (!id.IsInvalid()) {
            bi.RemoveBody(id);
            bi.DestroyBody(id);
        }
    }
    impl_->bodyPool.clear();
    impl_->simBodyIndex.clear();
    impl_->dynamicBodies.clear();
    impl_->movedScratch.clear();
    impl_->contactListener.clearState();
}

void PhysicsWorld::swap(PhysicsWorld& other) noexcept {
    impl_.swap(other.impl_);
}

void PhysicsWorld::rebuild(const World& world, const blutmond::Scene* scene) {
    clear();
    world.each<TransformComponent, RigidBodyComponent>(
        [&](const Entity entity, const TransformComponent& xform, const RigidBodyComponent& rb) {
            (void)xform;
            (void)rb;
            impl_->addEntityBody(entity, world, scene);
        });

    impl_->physicsSystem.OptimizeBroadPhase();
}

void PhysicsWorld::addBody(const Entity entity, const World& world, const blutmond::Scene* scene) {
    if (entity.isNull()) {
        return;
    }
    removeBody(entity);
    impl_->addEntityBody(entity, world, scene);
}

void PhysicsWorld::removeBody(const Entity entity) {
    if (!impl_ || entity.isNull()) {
        return;
    }
    if (const JPH::BodyID* id = impl_->bodyPool.tryGet(entity)) {
        if (!id->IsInvalid()) {
            JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
            bi.RemoveBody(*id);
            bi.DestroyBody(*id);
        }
        impl_->bodyPool.remove(entity);
    }
    if (const size_t* idxPtr = impl_->simBodyIndex.tryGet(entity)) {
        const size_t idx = *idxPtr;
        const size_t lastIdx = impl_->dynamicBodies.size() - 1U;
        if (idx != lastIdx) {
            const DynamicBodyState moved = impl_->dynamicBodies[lastIdx];
            impl_->dynamicBodies[idx] = moved;
            impl_->simBodyIndex.emplaceOrReplace(moved.entity, idx);
        }
        impl_->dynamicBodies.pop_back();
        impl_->simBodyIndex.remove(entity);
    }
}

void PhysicsWorld::stepFixed(const float fixedDt) {
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    for (DynamicBodyState& entry : impl_->dynamicBodies) {
        entry.prevPos = entry.currPos;
        entry.prevRot = entry.currRot;
    }

    impl_->physicsSystem.Update(fixedDt, 1, &impl_->tempAllocator, &impl_->jobSystem);

    for (DynamicBodyState& entry : impl_->dynamicBodies) {
        if (!bi.IsActive(entry.bodyId)) {
            entry.dirty = (entry.prevPos != entry.currPos) || (entry.prevRot != entry.currRot);
            continue;
        }
        const JPH::RVec3 pos = bi.GetPosition(entry.bodyId);
        const JPH::Quat rot = bi.GetRotation(entry.bodyId);
        entry.currPos = {static_cast<float>(pos.GetX()), static_cast<float>(pos.GetY()),
                         static_cast<float>(pos.GetZ())};
        entry.currRot = jphQuatToGlm(rot);
        entry.dirty = true;
    }
}

auto PhysicsWorld::syncInterpolated(const float alpha, World& world) -> const std::vector<Entity>& {
    impl_->movedScratch.clear();
    const float t = std::clamp(alpha, 0.0F, 1.0F);
    for (DynamicBodyState& entry : impl_->dynamicBodies) {
        if (!entry.dirty || !world.valid(entry.entity)) {
            continue;
        }
        auto* xf = world.tryGet<TransformComponent>(entry.entity);
        if (xf == nullptr) {
            continue;
        }
        const glm::vec3 pos = glm::mix(entry.prevPos, entry.currPos, t);
        const glm::quat rot = glm::slerp(entry.prevRot, entry.currRot, t);
        xf->position = pos;
        xf->rotationDeg = glm::degrees(glm::eulerAngles(rot));
        xf->worldMatrix =
            glm::translate(glm::mat4{1.0F}, pos) * glm::mat4_cast(rot) * glm::scale(glm::mat4{1.0F}, entry.scale);
        impl_->movedScratch.push_back(entry.entity);
    }
    return impl_->movedScratch;
}

void PhysicsWorld::addImpulse(const Entity entity, const glm::vec3& impulse) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.ActivateBody(*id);
    bi.AddImpulse(*id, JPH::Vec3(impulse.x, impulse.y, impulse.z));
}

void PhysicsWorld::addImpulseAtPosition(const Entity entity, const glm::vec3& impulse, const glm::vec3& worldPoint) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.ActivateBody(*id);
    bi.AddImpulse(*id, JPH::Vec3(impulse.x, impulse.y, impulse.z),
                  JPH::RVec3(worldPoint.x, worldPoint.y, worldPoint.z));
}

void PhysicsWorld::addForce(const Entity entity, const glm::vec3& force) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.ActivateBody(*id);
    bi.AddForce(*id, JPH::Vec3(force.x, force.y, force.z));
}

void PhysicsWorld::addTorque(const Entity entity, const glm::vec3& torque) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.ActivateBody(*id);
    bi.AddTorque(*id, JPH::Vec3(torque.x, torque.y, torque.z));
}

void PhysicsWorld::setLinearVelocity(const Entity entity, const glm::vec3& velocity) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.ActivateBody(*id);
    bi.SetLinearVelocity(*id, JPH::Vec3(velocity.x, velocity.y, velocity.z));
}

auto PhysicsWorld::getLinearVelocity(const Entity entity) const -> glm::vec3 {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return glm::vec3{0.0F};
    }
    const JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    const JPH::Vec3 v = bi.GetLinearVelocity(*id);
    return {v.GetX(), v.GetY(), v.GetZ()};
}

void PhysicsWorld::setAngularVelocity(const Entity entity, const glm::vec3& angularVelocity) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.ActivateBody(*id);
    bi.SetAngularVelocity(*id, JPH::Vec3(angularVelocity.x, angularVelocity.y, angularVelocity.z));
}

auto PhysicsWorld::getAngularVelocity(const Entity entity) const -> glm::vec3 {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return glm::vec3{0.0F};
    }
    const JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    const JPH::Vec3 v = bi.GetAngularVelocity(*id);
    return {v.GetX(), v.GetY(), v.GetZ()};
}

void PhysicsWorld::setGravityFactor(const Entity entity, const float factor) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.SetGravityFactor(*id, factor);
    bi.ActivateBody(*id);
}

void PhysicsWorld::setBodyActive(const Entity entity, const bool active) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    if (active) {
        bi.ActivateBody(*id);
    } else {
        bi.DeactivateBody(*id);
    }
}

void PhysicsWorld::setBodyPose(const Entity entity, const glm::vec3& position, const glm::vec3& rotationDeg) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid()) {
        return;
    }
    const glm::quat q = eulerDegToGlmQuat(rotationDeg);
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.SetPositionAndRotation(*id, JPH::RVec3(position.x, position.y, position.z), JPH::Quat(q.x, q.y, q.z, q.w),
                              JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(*id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    if (const size_t* idx = impl_->simBodyIndex.tryGet(entity)) {
        DynamicBodyState& st = impl_->dynamicBodies[*idx];
        st.prevPos = position;
        st.currPos = position;
        st.prevRot = q;
        st.currRot = q;
        st.dirty = true;
    }
}

void PhysicsWorld::moveKinematic(const Entity entity, const glm::vec3& position, const glm::vec3& rotationDeg,
                                 const float dt) {
    const JPH::BodyID* id = impl_->bodyPool.tryGet(entity);
    if (id == nullptr || id->IsInvalid() || dt <= 0.0F) {
        return;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    bi.MoveKinematic(*id, JPH::RVec3(position.x, position.y, position.z), eulerDegToJphQuat(rotationDeg), dt);
}

auto PhysicsWorld::raycast(const glm::vec3& origin, const glm::vec3& direction, const float maxDistance,
                           const Entity ignoreEntity) const -> RaycastHit {
    RaycastHit out;
    if (maxDistance <= 0.0F) {
        return out;
    }
    const float lenSq = glm::dot(direction, direction);
    if (lenSq <= 1e-8F) {
        return out;
    }
    const glm::vec3 dir = direction / std::sqrt(lenSq);
    const JPH::Vec3 jphDir(dir.x * maxDistance, dir.y * maxDistance, dir.z * maxDistance);
    const JPH::RRayCast ray(JPH::RVec3(origin.x, origin.y, origin.z), jphDir);

    JPH::RayCastResult result;
    const JPH::BroadPhaseLayerFilter bpFilter;
    const JPH::ObjectLayerFilter objFilter;

    JPH::BodyID ignoreId;
    if (!ignoreEntity.isNull()) {
        if (const JPH::BodyID* id = impl_->bodyPool.tryGet(ignoreEntity)) {
            ignoreId = *id;
        }
    }
    const JPH::IgnoreSingleBodyFilter bodyFilter(ignoreId);

    const bool hit = impl_->physicsSystem.GetNarrowPhaseQuery().CastRay(ray, result, bpFilter, objFilter, bodyFilter);
    if (!hit) {
        return out;
    }

    const JPH::BodyLockRead lock(impl_->physicsSystem.GetBodyLockInterface(), result.mBodyID);
    if (!lock.Succeeded()) {
        return out;
    }
    const JPH::Body& body = lock.GetBody();
    const JPH::RVec3 hitPos = ray.GetPointOnRay(result.mFraction);
    const JPH::Vec3 normal = body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, hitPos);

    out.hit = true;
    out.entity = Entity{body.GetUserData()};
    out.point = {static_cast<float>(hitPos.GetX()), static_cast<float>(hitPos.GetY()),
                 static_cast<float>(hitPos.GetZ())};
    out.normal = {normal.GetX(), normal.GetY(), normal.GetZ()};
    out.distance = result.mFraction * maxDistance;
    return out;
}

auto PhysicsWorld::sphereCast(const glm::vec3& origin, const float radius, const glm::vec3& direction,
                              const float maxDistance, const Entity ignoreEntity) const -> RaycastHit {
    RaycastHit out;
    if (maxDistance <= 0.0F || radius <= 0.0F) {
        return out;
    }
    const float lenSq = glm::dot(direction, direction);
    if (lenSq <= 1e-8F) {
        return out;
    }
    const glm::vec3 dir = direction / std::sqrt(lenSq);
    const JPH::SphereShape sphere(radius);
    const JPH::RShapeCast shapeCast(&sphere, JPH::Vec3::sReplicate(1.0F),
                                    JPH::RMat44::sTranslation(JPH::RVec3(origin.x, origin.y, origin.z)),
                                    JPH::Vec3(dir.x * maxDistance, dir.y * maxDistance, dir.z * maxDistance));

    JPH::ShapeCastSettings settings;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    const JPH::BroadPhaseLayerFilter bpFilter;
    const JPH::ObjectLayerFilter objFilter;

    JPH::BodyID ignoreId;
    if (!ignoreEntity.isNull()) {
        if (const JPH::BodyID* id = impl_->bodyPool.tryGet(ignoreEntity)) {
            ignoreId = *id;
        }
    }
    const JPH::IgnoreSingleBodyFilter bodyFilter(ignoreId);

    impl_->physicsSystem.GetNarrowPhaseQuery().CastShape(shapeCast, settings, JPH::RVec3::sZero(), collector, bpFilter,
                                                         objFilter, bodyFilter);
    if (!collector.HadHit()) {
        return out;
    }

    const JPH::ShapeCastResult& hit = collector.mHit;
    const JPH::BodyLockRead lock(impl_->physicsSystem.GetBodyLockInterface(), hit.mBodyID2);
    if (!lock.Succeeded()) {
        return out;
    }
    const JPH::Body& body = lock.GetBody();
    const JPH::Vec3 pen = hit.mPenetrationAxis;
    const float penLen = pen.Length();
    const JPH::Vec3 n = penLen > 1e-6F ? (-pen / penLen) : JPH::Vec3(-dir.x, -dir.y, -dir.z);

    out.hit = true;
    out.entity = Entity{body.GetUserData()};
    out.point = {hit.mContactPointOn2.GetX(), hit.mContactPointOn2.GetY(), hit.mContactPointOn2.GetZ()};
    out.normal = {n.GetX(), n.GetY(), n.GetZ()};
    out.distance = hit.mFraction * maxDistance;
    return out;
}

auto PhysicsWorld::overlapSphere(const glm::vec3& center, const float radius,
                                 const Entity ignoreEntity) const -> std::vector<Entity> {
    std::vector<Entity> entities;
    if (radius <= 0.0F) {
        return entities;
    }
    const JPH::SphereShape sphere(radius);
    const JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    const JPH::BroadPhaseLayerFilter bpFilter;
    const JPH::ObjectLayerFilter objFilter;

    JPH::BodyID ignoreId;
    if (!ignoreEntity.isNull()) {
        if (const JPH::BodyID* id = impl_->bodyPool.tryGet(ignoreEntity)) {
            ignoreId = *id;
        }
    }
    const JPH::IgnoreSingleBodyFilter bodyFilter(ignoreId);

    impl_->physicsSystem.GetNarrowPhaseQuery().CollideShape(
        &sphere, JPH::Vec3::sReplicate(1.0F), JPH::RMat44::sTranslation(JPH::RVec3(center.x, center.y, center.z)),
        settings, JPH::RVec3::sZero(), collector, bpFilter, objFilter, bodyFilter);

    for (const JPH::CollideShapeResult& hit : collector.mHits) {
        const JPH::BodyLockRead lock(impl_->physicsSystem.GetBodyLockInterface(), hit.mBodyID2);
        if (!lock.Succeeded()) {
            continue;
        }
        const Entity e{lock.GetBody().GetUserData()};
        if (e.isNull() || e == ignoreEntity) {
            continue;
        }
        if (std::find(entities.begin(), entities.end(), e) == entities.end()) {
            entities.push_back(e);
        }
    }
    return entities;
}

auto PhysicsWorld::drainTriggerEvents() -> std::vector<TriggerEvent> {
    return impl_->contactListener.drainTriggers();
}

auto PhysicsWorld::drainCollisionEvents() -> std::vector<CollisionEvent> {
    return impl_->contactListener.drainCollisions();
}

}  // namespace onora
