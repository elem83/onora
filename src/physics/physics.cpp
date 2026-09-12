#include "physics.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <print>

static auto joltTrace(const char* fmt, ...) -> void {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}
static auto joltAssert(const char* expr, const char* msg, const char* file, uint32_t line) -> bool {
    std::println(stderr, "Jolt assert {}:{} {} {}", file, line, expr, msg ? msg : "");
    return true;
}
static auto physCheckWriter(const char* site, const glm::vec3& v) -> void {
    static bool enabled = [] {
        const char* e = std::getenv("ONORA_PHYS_NAN_CHECK");
        return e != nullptr && e[0] == '1';
    }();
    if (enabled && (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))) {
        std::println(stderr, "[phys-nan] writer={} vec=({},{},{})", site, v.x, v.y, v.z);
        std::abort();
    }
}
static auto physCheckWriter(const char* site, const glm::quat& q) -> void {
    static bool enabled = [] {
        const char* e = std::getenv("ONORA_PHYS_NAN_CHECK");
        return e != nullptr && e[0] == '1';
    }();
    if (enabled && (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z) || !std::isfinite(q.w))) {
        std::println(stderr, "[phys-nan] writer={} quat=({},{},{},{})", site, q.x, q.y, q.z, q.w);
        std::abort();
    }
}
PhysicsWorld::PhysicsWorld() = default;
PhysicsWorld::~PhysicsWorld() {
    shutdown();
}
auto PhysicsWorld::init() -> bool {
    if (m_inited) {
        return true;
    }
    if (JPH::Factory::sInstance) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
    JPH::RegisterDefaultAllocator();
    JPH::Trace = joltTrace;
    JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = joltAssert;)
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    m_tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(32 * 1024 * 1024);
    m_jobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                                             std::thread::hardware_concurrency() - 1);
    m_system = std::make_unique<JPH::PhysicsSystem>();
    m_system->Init(20000, 0, 65536, 20480, m_broadPhaseInterface, m_objectVsBroadPhaseFilter, m_objectLayerPairFilter);
    m_system->SetContactListener(&m_contactRecorder);
    m_system->SetGravity(JPH::Vec3(0, -9.81f, 0));
    m_inited = true;
    std::println("PhysicsWorld: init ok");
    return true;
}
auto PhysicsWorld::shutdown() -> void {
    if (!m_inited) {
        return;
    }
    clearConstraints();
    clearBodies();
    m_system.reset();
    m_jobSystem.reset();
    m_tempAllocator.reset();
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    m_inited = false;
}
auto ContactRecorder::record(RawContact::Kind kind, const JPH::Body& inBody1, const JPH::Body& inBody2,
                             const JPH::ContactManifold& inManifold) -> void {
    RawContact contact;
    contact.kind = kind;
    contact.bodyA = inBody1.GetID();
    contact.bodyB = inBody2.GetID();
    contact.sensor = inBody1.IsSensor() || inBody2.IsSensor();
    const auto& n = inManifold.mWorldSpaceNormal;
    contact.normal = glm::vec3(n.GetX(), n.GetY(), n.GetZ());
    if (!inManifold.mRelativeContactPointsOn1.empty()) {
        const auto p = inManifold.GetWorldSpaceContactPointOn2(0);
        contact.point =
            glm::vec3(static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ()));
    } else {
        const auto p = inBody1.GetPosition();
        contact.point =
            glm::vec3(static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ()));
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.push_back(contact);
}

void ContactRecorder::OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair) {
    RawContact contact;
    contact.kind = RawContact::Kind::Removed;
    contact.bodyA = inSubShapePair.GetBody1ID();
    contact.bodyB = inSubShapePair.GetBody2ID();
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.push_back(contact);
}

auto PhysicsWorld::setBodyEntity(JPH::BodyID id, entt::entity e) -> void {
    if (!m_system || id.IsInvalid()) {
        return;
    }
    m_system->GetBodyInterface().SetUserData(id, static_cast<uint64_t>(static_cast<uint32_t>(e)) + 1u);
}

auto PhysicsWorld::getBodyEntity(JPH::BodyID id) const -> entt::entity {
    if (!m_system || id.IsInvalid()) {
        return entt::null;
    }
    uint64_t userData = m_system->GetBodyInterface().GetUserData(id);
    if (userData == 0) {
        return entt::null;
    }
    return static_cast<entt::entity>(static_cast<uint32_t>(userData - 1u));
}

auto PhysicsWorld::update(float dt) -> void {
    if (!m_system) {
        return;
    }
    constexpr int COLLISION_STEPS = 1;
    m_system->Update(dt, COLLISION_STEPS, m_tempAllocator.get(), m_jobSystem.get());
}
auto PhysicsWorld::createBodyInternal(JPH::Shape* shape, const glm::vec3& pos, const glm::quat& rot,
                                      JPH::EMotionType motion, JPH::ObjectLayer layer, bool isSensor, float restitution,
                                      float friction, float mass, float linearDamping, float angularDamping,
                                      float gravityFactor, bool allowSleeping) -> JPH::BodyID {
    physCheckWriter("createBody-pos", pos);
    physCheckWriter("createBody-rot", rot);
    JPH::Quat jq(rot.x, rot.y, rot.z, rot.w);
    JPH::BodyCreationSettings bcs(shape, JPH::Vec3(pos.x, pos.y, pos.z), jq, motion, layer);
    bcs.mRestitution = restitution;
    bcs.mFriction = friction;
    bcs.mIsSensor = isSensor;
    bcs.mAllowSleeping = allowSleeping;
    bcs.mLinearDamping = linearDamping;
    bcs.mAngularDamping = angularDamping;
    bcs.mGravityFactor = gravityFactor;
    bcs.mMotionQuality = JPH::EMotionQuality::LinearCast;
    if (mass > 0.0f && motion == JPH::EMotionType::Dynamic) {
        bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = mass;
    }
    auto& bi = m_system->GetBodyInterface();
    JPH::Body* body = bi.CreateBody(bcs);
    bi.AddBody(body->GetID(),
               motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    m_allBodies.push_back(body->GetID());
    return body->GetID();
}
auto PhysicsWorld::createBox(const glm::vec3& halfExtents, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                             float restitution, float friction) -> JPH::BodyID {
    return createBoxEx(halfExtents, pos, rot, isStatic, false, 1.0f, restitution, friction, 0.08f, 0.55f, 1.0f, false);
}
auto PhysicsWorld::createBoxEx(const glm::vec3& halfExtents, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                               bool isSensor, float mass, float restitution, float friction, float linearDamping,
                               float angularDamping, float gravityFactor, bool allowSleeping) -> JPH::BodyID {
    JPH::BoxShapeSettings s(JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z));
    auto res = s.Create();
    auto* shape = res.Get().GetPtr();
    auto motion = isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic;
    auto layer = isStatic ? Layers::NON_MOVING : Layers::MOVING;
    return createBodyInternal(shape, pos, rot, motion, layer, isSensor, restitution, friction, mass, linearDamping,
                              angularDamping, gravityFactor, allowSleeping);
}
auto PhysicsWorld::createSphere(float radius, const glm::vec3& pos, bool kinematic) -> JPH::BodyID {
    return createSphereEx(radius, pos, glm::quat(1, 0, 0, 0), false, kinematic, false, 0.3f, 0.5f, 1.0f);
}
auto PhysicsWorld::createSphereEx(float radius, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                                  bool isKinematic, bool isSensor, float restitution, float friction,
                                  float gravityFactor) -> JPH::BodyID {
    JPH::SphereShapeSettings s(radius);
    auto res = s.Create();
    auto* shape = res.Get().GetPtr();
    JPH::EMotionType motion = JPH::EMotionType::Dynamic;
    if (isStatic) {
        motion = JPH::EMotionType::Static;
    } else if (isKinematic) {
        motion = JPH::EMotionType::Kinematic;
    }
    auto layer = (motion == JPH::EMotionType::Static) ? Layers::NON_MOVING : Layers::MOVING;
    return createBodyInternal(shape, pos, rot, motion, layer, isSensor, restitution, friction, 1.0f, 0.08f, 0.45f,
                              gravityFactor, false);
}
auto PhysicsWorld::createCapsule(float radius, float halfHeight, const glm::vec3& pos, const glm::quat& rot,
                                 bool isStatic, bool isSensor, float restitution, float friction) -> JPH::BodyID {
    JPH::CapsuleShapeSettings s(halfHeight, radius);
    auto res = s.Create();
    auto* shape = res.Get().GetPtr();
    auto motion = isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic;
    auto layer = isStatic ? Layers::NON_MOVING : Layers::MOVING;
    return createBodyInternal(shape, pos, rot, motion, layer, isSensor, restitution, friction, 1.0f, 0.08f, 0.45f, 1.0f,
                              false);
}
auto PhysicsWorld::createCylinder(float radius, float halfHeight, const glm::vec3& pos, const glm::quat& rot,
                                  bool isStatic, bool isSensor, float restitution, float friction) -> JPH::BodyID {
    JPH::CylinderShapeSettings s(halfHeight, radius);
    auto res = s.Create();
    auto* shape = res.Get().GetPtr();
    auto motion = isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic;
    auto layer = isStatic ? Layers::NON_MOVING : Layers::MOVING;
    return createBodyInternal(shape, pos, rot, motion, layer, isSensor, restitution, friction, 1.0f, 0.08f, 0.45f, 1.0f,
                              false);
}
auto PhysicsWorld::getBodyTransform(JPH::BodyID id) const -> glm::mat4 {
    auto& bi = m_system->GetBodyInterface();
    JPH::Vec3 p = bi.GetCenterOfMassPosition(id);
    JPH::Quat q = bi.GetRotation(id);
    glm::quat rot(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
    glm::mat4 m = glm::mat4_cast(rot);
    m[3] = glm::vec4(p.GetX(), p.GetY(), p.GetZ(), 1.0f);
    return m;
}
auto PhysicsWorld::isActive(JPH::BodyID id) const -> bool {
    if (!m_system) {
        return false;
    }
    return m_system->GetBodyInterface().IsActive(id);
}
auto PhysicsWorld::setBodyTransform(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot) -> void {
    if (!m_system) {
        return;
    }
    physCheckWriter("setBodyTransform-pos", pos);
    physCheckWriter("setBodyTransform-rot", rot);
    auto& bi = m_system->GetBodyInterface();
    bi.SetPositionAndRotationWhenChanged(id, JPH::Vec3(pos.x, pos.y, pos.z), JPH::Quat(rot.x, rot.y, rot.z, rot.w),
                                         JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(id, JPH::Vec3(0, 0, 0), JPH::Vec3(0, 0, 0));
}
auto PhysicsWorld::clearBodies() -> void {
    if (!m_inited || !m_system) {
        return;
    }
    m_contactRecorder.clearContacts();
    auto& bi = m_system->GetBodyInterface();
    for (auto id : m_allBodies) {
        if (id.IsInvalid()) {
            continue;
        }
        if (bi.IsAdded(id)) {
            bi.RemoveBody(id);
        }
        bi.DestroyBody(id);
    }
    m_allBodies.clear();
}
auto PhysicsWorld::moveKinematic(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot, float dt) -> void {
    if (!m_system) {
        return;
    }
    physCheckWriter("moveKinematic-pos", pos);
    physCheckWriter("moveKinematic-rot", rot);
    JPH::Quat jq(rot.x, rot.y, rot.z, rot.w);
    m_system->GetBodyInterface().MoveKinematic(id, JPH::Vec3(pos.x, pos.y, pos.z), jq,
                                               glm::clamp(dt, 1.0f / 240.0f, 1.0f / 30.0f));
}
auto PhysicsWorld::applyImpulse(JPH::BodyID id, const glm::vec3& impulse) -> void {
    if (!m_system) {
        return;
    }
    m_system->GetBodyInterface().AddImpulse(id, JPH::Vec3(impulse.x, impulse.y, impulse.z));
}
auto PhysicsWorld::addForce(JPH::BodyID id, const glm::vec3& force) -> void {
    if (!m_system) {
        return;
    }
    m_system->GetBodyInterface().AddForce(id, JPH::Vec3(force.x, force.y, force.z));
}
auto PhysicsWorld::addTorque(JPH::BodyID id, const glm::vec3& torque) -> void {
    if (!m_system) {
        return;
    }
    m_system->GetBodyInterface().AddTorque(id, JPH::Vec3(torque.x, torque.y, torque.z));
}
auto PhysicsWorld::rayCast(const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> JPH::BodyID {
    return rayCastDetailed(origin, dir, maxDist).body;
}
auto PhysicsWorld::rayCastDetailed(const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> RayHit {
    RayHit out{};
    if (!m_system) {
        return out;
    }
    JPH::RRayCast ray(JPH::Vec3(origin.x, origin.y, origin.z), JPH::Vec3(dir.x, dir.y, dir.z) * maxDist);
    JPH::RayCastResult hit;
    if (m_system->GetNarrowPhaseQuery().CastRay(ray, hit)) {
        out.hit = true;
        out.body = hit.mBodyID;
        out.fraction = hit.mFraction;
        JPH::Vec3 p = ray.GetPointOnRay(hit.mFraction);
        out.position = glm::vec3(p.GetX(), p.GetY(), p.GetZ());
        auto& bi = m_system->GetBodyInterface();
        JPH::BodyLockRead lock(m_system->GetBodyLockInterface(), hit.mBodyID);
        if (lock.Succeeded()) {
            JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, p);
            out.normal = glm::vec3(n.GetX(), n.GetY(), n.GetZ());
        }
    }
    return out;
}
auto PhysicsWorld::overlapSphere(const glm::vec3& pos, float radius) -> std::vector<JPH::BodyID> {
    std::vector<JPH::BodyID> out;
    if (!m_system) {
        return out;
    }
    float r2 = radius * radius;
    auto& bi = m_system->GetBodyInterface();
    for (auto id : m_allBodies) {
        if (id.IsInvalid() || !bi.IsAdded(id)) {
            continue;
        }
        JPH::Vec3 p = bi.GetCenterOfMassPosition(id);
        glm::vec3 gp(p.GetX(), p.GetY(), p.GetZ());
        glm::vec3 d = gp - pos;
        if (glm::dot(d, d) <= r2) {
            out.push_back(id);
        }
    }
    return out;
}
auto PhysicsWorld::setLinearVelocity(JPH::BodyID id, const glm::vec3& vel) -> void {
    if (!m_system) {
        return;
    }
    physCheckWriter("setLinearVelocity", vel);
    m_system->GetBodyInterface().SetLinearVelocity(id, JPH::Vec3(vel.x, vel.y, vel.z));
}
auto PhysicsWorld::getLinearVelocity(JPH::BodyID id) const -> glm::vec3 {
    if (!m_system) {
        return glm::vec3(0);
    }
    JPH::Vec3 v = m_system->GetBodyInterface().GetLinearVelocity(id);
    return glm::vec3(v.GetX(), v.GetY(), v.GetZ());
}
auto PhysicsWorld::getBodyPosition(JPH::BodyID id) const -> glm::vec3 {
    if (!m_system) {
        return glm::vec3(0);
    }
    JPH::Vec3 p = m_system->GetBodyInterface().GetCenterOfMassPosition(id);
    return glm::vec3(p.GetX(), p.GetY(), p.GetZ());
}
auto PhysicsWorld::getBodyRotation(JPH::BodyID id) const -> glm::quat {
    if (!m_system) {
        return glm::quat(1, 0, 0, 0);
    }
    JPH::Quat q = m_system->GetBodyInterface().GetRotation(id);
    return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
}
auto PhysicsWorld::setGravity(const glm::vec3& g) -> void {
    if (!m_system) {
        return;
    }
    m_system->SetGravity(JPH::Vec3(g.x, g.y, g.z));
}
auto PhysicsWorld::getGravity() const -> glm::vec3 {
    if (!m_system) {
        return glm::vec3(0, -9.81f, 0);
    }
    auto g = m_system->GetGravity();
    return glm::vec3(g.GetX(), g.GetY(), g.GetZ());
}
auto PhysicsWorld::setFriction(JPH::BodyID id, float friction) -> void {
    if (!m_system) {
        return;
    }
    JPH::BodyLockWrite lock(m_system->GetBodyLockInterface(), id);
    if (lock.Succeeded()) {
        lock.GetBody().SetFriction(friction);
    }
}
auto PhysicsWorld::setRestitution(JPH::BodyID id, float restitution) -> void {
    if (!m_system) {
        return;
    }
    JPH::BodyLockWrite lock(m_system->GetBodyLockInterface(), id);
    if (lock.Succeeded()) {
        lock.GetBody().SetRestitution(restitution);
    }
}
auto PhysicsWorld::setSensor(JPH::BodyID id, bool sensor) -> void {
    if (!m_system) {
        return;
    }
    JPH::BodyLockWrite lock(m_system->GetBodyLockInterface(), id);
    if (lock.Succeeded()) {
        lock.GetBody().SetIsSensor(sensor);
    }
}
auto PhysicsWorld::isSensor(JPH::BodyID id) const -> bool {
    if (!m_system) {
        return false;
    }
    JPH::BodyLockRead lock(m_system->GetBodyLockInterface(), id);
    if (lock.Succeeded()) {
        return lock.GetBody().IsSensor();
    }
    return false;
}
auto PhysicsWorld::setMass(JPH::BodyID id, float mass) -> void {
    if (!m_system) {
        return;
    }
    JPH::BodyLockWrite lock(m_system->GetBodyLockInterface(), id);
    if (lock.Succeeded()) {
        auto& body = lock.GetBody();
        if (body.GetMotionProperties() == nullptr) {
            return;
        }
        JPH::MassProperties mp = body.GetShape()->GetMassProperties();
        mp.ScaleToMass(mass);
        body.GetMotionProperties()->SetMassProperties(JPH::EAllowedDOFs::All, mp);
    }
}
auto PhysicsWorld::createFixedConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& posA, const glm::quat& rotA,
                                         const glm::vec3& posB, const glm::quat& rotB) -> ConstraintHandle {
    if (!m_system) {
        return {};
    }
    JPH::BodyLockWrite lockA(m_system->GetBodyLockInterface(), a);
    JPH::BodyLockWrite lockB(m_system->GetBodyLockInterface(), b);
    if (!lockA.Succeeded() || !lockB.Succeeded()) {
        return {};
    }
    JPH::FixedConstraintSettings s;
    s.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    s.mPoint1 = JPH::RVec3(posA.x, posA.y, posA.z);
    s.mPoint2 = JPH::RVec3(posB.x, posB.y, posB.z);
    (void)rotA;
    (void)rotB;
    auto* c = s.Create(lockA.GetBody(), lockB.GetBody());
    m_system->AddConstraint(c);
    uint32_t id = m_nextConstraintId++;
    m_constraints[id] = c;
    return {id};
}
auto PhysicsWorld::createPointConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& pointA, const glm::vec3& pointB)
    -> ConstraintHandle {
    if (!m_system) {
        return {};
    }
    JPH::BodyLockWrite lockA(m_system->GetBodyLockInterface(), a);
    JPH::BodyLockWrite lockB(m_system->GetBodyLockInterface(), b);
    if (!lockA.Succeeded() || !lockB.Succeeded()) {
        return {};
    }
    JPH::PointConstraintSettings s;
    s.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    s.mPoint1 = JPH::RVec3(pointA.x, pointA.y, pointA.z);
    s.mPoint2 = JPH::RVec3(pointB.x, pointB.y, pointB.z);
    auto* c = s.Create(lockA.GetBody(), lockB.GetBody());
    m_system->AddConstraint(c);
    uint32_t id = m_nextConstraintId++;
    m_constraints[id] = c;
    return {id};
}
auto PhysicsWorld::createHingeConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& pointA,
                                         const glm::vec3& hingeAxisA, const glm::vec3& pointB,
                                         const glm::vec3& hingeAxisB, float limitsMin, float limitsMax)
    -> ConstraintHandle {
    if (!m_system) {
        return {};
    }
    JPH::BodyLockWrite lockA(m_system->GetBodyLockInterface(), a);
    JPH::BodyLockWrite lockB(m_system->GetBodyLockInterface(), b);
    if (!lockA.Succeeded() || !lockB.Succeeded()) {
        return {};
    }
    JPH::HingeConstraintSettings s;
    s.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    s.mPoint1 = JPH::RVec3(pointA.x, pointA.y, pointA.z);
    s.mHingeAxis1 = JPH::Vec3(hingeAxisA.x, hingeAxisA.y, hingeAxisA.z);
    s.mPoint2 = JPH::RVec3(pointB.x, pointB.y, pointB.z);
    s.mHingeAxis2 = JPH::Vec3(hingeAxisB.x, hingeAxisB.y, hingeAxisB.z);
    s.mNormalAxis1 = JPH::Vec3(1, 0, 0);
    s.mNormalAxis2 = JPH::Vec3(1, 0, 0);
    if (limitsMin < limitsMax) {
        s.mLimitsMin = limitsMin;
        s.mLimitsMax = limitsMax;
    }
    auto* c = s.Create(lockA.GetBody(), lockB.GetBody());
    m_system->AddConstraint(c);
    uint32_t id = m_nextConstraintId++;
    m_constraints[id] = c;
    return {id};
}
auto PhysicsWorld::createDistanceConstraint(JPH::BodyID a, JPH::BodyID b, const glm::vec3& pointA,
                                            const glm::vec3& pointB, float minDist, float maxDist) -> ConstraintHandle {
    if (!m_system) {
        return {};
    }
    JPH::BodyLockWrite lockA(m_system->GetBodyLockInterface(), a);
    JPH::BodyLockWrite lockB(m_system->GetBodyLockInterface(), b);
    if (!lockA.Succeeded() || !lockB.Succeeded()) {
        return {};
    }
    JPH::DistanceConstraintSettings s;
    s.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    s.mPoint1 = JPH::RVec3(pointA.x, pointA.y, pointA.z);
    s.mPoint2 = JPH::RVec3(pointB.x, pointB.y, pointB.z);
    s.mMinDistance = minDist >= 0 ? minDist : -1.0f;
    s.mMaxDistance = maxDist >= 0 ? maxDist : -1.0f;
    auto* c = s.Create(lockA.GetBody(), lockB.GetBody());
    m_system->AddConstraint(c);
    uint32_t id = m_nextConstraintId++;
    m_constraints[id] = c;
    return {id};
}
auto PhysicsWorld::removeConstraint(ConstraintHandle h) -> void {
    if (!m_system || h.id == 0xFFFFFFFFu) {
        return;
    }
    auto it = m_constraints.find(h.id);
    if (it == m_constraints.end()) {
        return;
    }
    m_system->RemoveConstraint(it->second);
    m_constraints.erase(it);
}
auto PhysicsWorld::clearConstraints() -> void {
    if (!m_system) {
        return;
    }
    for (auto& [id, c] : m_constraints) {
        m_system->RemoveConstraint(c);
    }
    m_constraints.clear();
}
auto PhysicsWorld::debugCheckNaN(const char* stage) -> bool {
    static bool enabled = [] {
        const char* e = std::getenv("ONORA_PHYS_NAN_CHECK");
        return e != nullptr && e[0] == '1';
    }();
    if (!enabled || !m_system) {
        return true;
    }
    auto& bi = m_system->GetBodyInterface();
    for (auto id : m_allBodies) {
        if (id.IsInvalid() || !bi.IsAdded(id)) {
            continue;
        }
        JPH::Vec3 p = bi.GetCenterOfMassPosition(id);
        JPH::Vec3 v = bi.GetLinearVelocity(id);
        JPH::Quat q = bi.GetRotation(id);
        bool ok = std::isfinite(p.GetX()) && std::isfinite(p.GetY()) && std::isfinite(p.GetZ()) &&
                  std::isfinite(v.GetX()) && std::isfinite(v.GetY()) && std::isfinite(v.GetZ()) &&
                  std::isfinite(q.GetX()) && std::isfinite(q.GetY()) && std::isfinite(q.GetZ()) &&
                  std::isfinite(q.GetW());
        if (!ok) {
            std::println(
                stderr,
                "[phys-nan] stage={} body={} motion={} active={} pos=({},{},{}) vel=({},{},{}) quat=({},{},{},{})",
                stage, id.GetIndexAndSequenceNumber(), static_cast<int>(bi.GetMotionType(id)), bi.IsActive(id),
                p.GetX(), p.GetY(), p.GetZ(), v.GetX(), v.GetY(), v.GetZ(), q.GetX(), q.GetY(), q.GetZ(), q.GetW());
            return false;
        }
    }
    return true;
}
auto PhysicsWorld::removeBody(JPH::BodyID id) -> void {
    if (!m_system || id.IsInvalid()) {
        return;
    }
    auto& bi = m_system->GetBodyInterface();
    if (bi.IsAdded(id)) {
        bi.RemoveBody(id);
    }
    bi.DestroyBody(id);
    auto it = std::ranges::find(m_allBodies, id);
    if (it != m_allBodies.end()) {
        m_allBodies.erase(it);
    }
}
