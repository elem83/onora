#include "physics.h"

#include <cstdarg>
#include <cstdio>

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <print>

static auto joltTrace(const char* fmt, ...) -> void {  // NOLINT(cppcoreguidelines-pro-type-vararg)
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

static auto joltAssert(const char* expr, const char* msg, const char* file, uint32_t line) -> bool {
    std::println(stderr, "Jolt assert {}:{} {} {}", file, line, expr, msg ? msg : "");
    return true;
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
    m_system->SetGravity(JPH::Vec3(0, -9.81f, 0));
    m_inited = true;
    std::println("PhysicsWorld: init ok");
    return true;
}

auto PhysicsWorld::shutdown() -> void {
    if (!m_inited) {
        return;
    }
    clearBodies();
    m_system.reset();
    m_jobSystem.reset();
    m_tempAllocator.reset();
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    m_inited = false;
}

auto PhysicsWorld::update(float dt) -> void {
    if (!m_system) {
        return;
    }
    constexpr int COLLISION_STEPS = 1;
    m_system->Update(dt, COLLISION_STEPS, m_tempAllocator.get(), m_jobSystem.get());
}

auto PhysicsWorld::createBox(const glm::vec3& halfExtents, const glm::vec3& pos, const glm::quat& rot, bool isStatic,
                             float restitution, float friction) -> JPH::BodyID {
    JPH::BoxShapeSettings settings(JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z));
    auto res = settings.Create();
    auto* shape = res.Get().GetPtr();
    JPH::Quat jq(rot.x, rot.y, rot.z, rot.w);
    JPH::BodyCreationSettings bcs(shape, JPH::Vec3(pos.x, pos.y, pos.z), jq,
                                  isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
                                  isStatic ? Layers::NON_MOVING : Layers::MOVING);
    bcs.mRestitution = restitution;
    bcs.mFriction = friction;
    bcs.mAllowSleeping = false;
    bcs.mLinearDamping = 0.08f;
    bcs.mAngularDamping = 0.55f;
    bcs.mMotionQuality = JPH::EMotionQuality::LinearCast;
    auto& bi = m_system->GetBodyInterface();
    JPH::Body* body = bi.CreateBody(bcs);
    bi.AddBody(body->GetID(), isStatic ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    m_allBodies.push_back(body->GetID());
    return body->GetID();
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
    auto& bi = m_system->GetBodyInterface();
    bi.SetPositionAndRotationWhenChanged(id, JPH::Vec3(pos.x, pos.y, pos.z), JPH::Quat(rot.x, rot.y, rot.z, rot.w),
                                         JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(id, JPH::Vec3(0, 0, 0), JPH::Vec3(0, 0, 0));
}
auto PhysicsWorld::clearBodies() -> void {
    if (!m_inited || !m_system) {
        return;
    }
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

auto PhysicsWorld::createSphere(float radius, const glm::vec3& pos, bool kinematic) -> JPH::BodyID {
    JPH::SphereShapeSettings s(radius);
    auto res = s.Create();
    auto* shape = res.Get().GetPtr();
    JPH::BodyCreationSettings bcs(shape, JPH::Vec3(pos.x, pos.y, pos.z), JPH::Quat::sIdentity(),
                                  kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic, Layers::MOVING);
    bcs.mFriction = 0.5f;
    bcs.mRestitution = 0.3f;
    bcs.mAllowSleeping = false;
    if (kinematic) {
        bcs.mIsSensor = false;
    }
    auto& bi = m_system->GetBodyInterface();
    JPH::Body* body = bi.CreateBody(bcs);
    bi.AddBody(body->GetID(), JPH::EActivation::Activate);
    m_allBodies.push_back(body->GetID());
    return body->GetID();
}

auto PhysicsWorld::moveKinematic(JPH::BodyID id, const glm::vec3& pos, const glm::quat& rot, float dt) -> void {
    if (!m_system) {
        return;
    }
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

auto PhysicsWorld::rayCast(const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> JPH::BodyID {
    if (!m_system) {
        return JPH::BodyID();
    }
    JPH::RRayCast ray(JPH::Vec3(origin.x, origin.y, origin.z), JPH::Vec3(dir.x, dir.y, dir.z) * maxDist);
    JPH::RayCastResult hit;
    bool hadHit = m_system->GetNarrowPhaseQuery().CastRay(ray, hit);
    if (hadHit) {
        return hit.mBodyID;
    }
    return JPH::BodyID();
}
auto PhysicsWorld::setLinearVelocity(JPH::BodyID id, const glm::vec3& vel) -> void {
    if (!m_system) {
        return;
    }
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
