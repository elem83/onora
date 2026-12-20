#include "module/sandbox_scripts.hpp"

#include <cmath>
#include <cstdint>

#include "runtime/script.hpp"

#include <algorithm>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <print>
#include <string>
#include <vector>

namespace onora::gameplay {

namespace {

struct CourseState {
    glm::vec3 spawnPos{0.0F, 1.2F, 5.5F};
    glm::vec3 checkpointPos{0.0F, 1.2F, 5.5F};
    float elapsedSec = 0.0F;
    bool goalReached = false;
    uint32_t shotsFired = 0;
    uint32_t targetsHit = 0;
    uint32_t generation = 1;
};

auto gCourse() -> CourseState& {
    static CourseState state;
    return state;
}

auto vecToEulerDeg(const glm::vec3& dir) -> glm::vec3 {
    const float yaw = std::atan2(dir.x, dir.z);
    const float horiz = std::sqrt((dir.x * dir.x) + (dir.z * dir.z));
    const float pitch = -std::atan2(dir.y, std::max(horiz, 1e-5F));
    return glm::degrees(glm::vec3{pitch, yaw, 0.0F});
}

class FollowCameraScript final : public Script {
   public:
    struct SavedCamState {
        float yawDeg = -90.0F;
        float pitchDeg = -16.0F;
        float targetDistance = 6.0F;
        float currentDistance = 6.0F;
        float currentFovDeg = 60.0F;
    };

    void onStart(ScriptContext& ctx) override {
        target_ = ctx.findEntity("Player");
        SavedCamState saved{};
        if (ctx.loadState("sandbox.follow_cam", saved)) {
            yawDeg_ = saved.yawDeg;
            pitchDeg_ = saved.pitchDeg;
            targetDistance_ = saved.targetDistance;
            currentDistance_ = saved.currentDistance;
            currentFovDeg_ = saved.currentFovDeg;
        } else {
            const glm::vec3 rot = ctx.rotationDeg(ctx.self());
            pitchDeg_ = rot.x;
            yawDeg_ = rot.y;
            currentDistance_ = targetDistance_;
            currentFovDeg_ = ctx.cameraFovDeg();
        }
    }

    void onDestroy(ScriptContext& ctx) override {
        ctx.saveState("sandbox.follow_cam", SavedCamState{
                                                 .yawDeg = yawDeg_,
                                                 .pitchDeg = pitchDeg_,
                                                 .targetDistance = targetDistance_,
                                                 .currentDistance = currentDistance_,
                                                 .currentFovDeg = currentFovDeg_,
                                             });
    }

    void onLateUpdate(ScriptContext& ctx, const float dt) override {
        const auto& input = ctx.input();

        if (input.isActionPressed("ToggleCursor")) {
            ctx.setCursorLocked(!ctx.isCursorLocked());
        }

        const bool looking = ctx.isCursorLocked() || input.isActionDown("Look");
        const bool aiming = ctx.isCursorLocked() && input.isMouseDown(1);
        const float lookSensitivity = aiming ? 0.12F : 0.20F;
        if (looking) {
            const glm::vec2 delta = input.mouseDelta();
            yawDeg_ += delta.x * lookSensitivity;
            pitchDeg_ = std::clamp(pitchDeg_ - (delta.y * lookSensitivity), -70.0F, 40.0F);
        }

        const float scroll = input.scrollDelta().y;
        if (scroll != 0.0F) {
            targetDistance_ = std::clamp(targetDistance_ - (scroll * 0.6F), 2.5F, 14.0F);
        }

        if (!ctx.isValid(target_)) {
            target_ = ctx.findEntity("Player");
        }
        if (!ctx.isValid(target_)) {
            return;
        }

        const float yawRad = glm::radians(yawDeg_);
        const float pitchRad = glm::radians(pitchDeg_);
        const glm::vec3 forward{
            std::cos(pitchRad) * std::cos(yawRad),
            std::sin(pitchRad),
            std::cos(pitchRad) * std::sin(yawRad),
        };
        const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3{0.0F, 1.0F, 0.0F}));
        const float shoulderRight = aiming ? 0.65F : 0.50F;
        const float shoulderUp = aiming ? 0.96F : 0.90F;
        const glm::vec3 pivot = ctx.position(target_) + glm::vec3{0.0F, shoulderUp, 0.0F} + (right * shoulderRight);

        const float goalDistance = aiming ? std::min(targetDistance_, 2.3F) : targetDistance_;
        const RaycastHit camClip = ctx.sphereCast(pivot, 0.22F, -forward, goalDistance, target_);
        float desiredDist = goalDistance;
        if (camClip.hit) {
            desiredDist = std::max(camClip.distance - 0.05F, 0.65F);
        }

        const float distAlpha = desiredDist < currentDistance_ ? 1.0F : (1.0F - std::exp(-10.0F * dt));
        currentDistance_ = glm::mix(currentDistance_, desiredDist, distAlpha);

        const float goalFov = aiming ? 45.0F : 60.0F;
        currentFovDeg_ = glm::mix(currentFovDeg_, goalFov, 1.0F - std::exp(-14.0F * dt));
        ctx.setCameraFovDeg(currentFovDeg_);

        const glm::vec3 desiredPos = pivot - (forward * currentDistance_);
        const glm::vec3 currentPos = ctx.position(ctx.self());
        const float posAlpha = 1.0F - std::exp(-24.0F * dt);
        const glm::vec3 smoothedPos = glm::mix(currentPos, desiredPos, posAlpha);

        ctx.setPosition(ctx.self(), smoothedPos);
        ctx.setRotationDeg(ctx.self(), {pitchDeg_, yawDeg_, 0.0F});
    }

   private:
    Entity target_ = Entity::null();
    float yawDeg_ = -90.0F;
    float pitchDeg_ = -16.0F;
    float targetDistance_ = 6.0F;
    float currentDistance_ = 6.0F;
    float currentFovDeg_ = 60.0F;
};

struct SavedPropPose {
    Entity entity = Entity::null();
    glm::vec3 pos{0.0F};
    glm::vec3 rotDeg{0.0F};
};

class PlayerControllerScript final : public Script {
   public:
    void onStart(ScriptContext& ctx) override {
        if (!ctx.loadState("sandbox.course_state", gCourse())) {
            gCourse() = CourseState{};
            gCourse().spawnPos = ctx.position(ctx.self());
            gCourse().checkpointPos = gCourse().spawnPos;
        }

        beamEntity_ = ctx.findEntity("Shot Beam");
        flashLightEntity_ = ctx.findEntity("Impact Light");
        if (ctx.isValid(beamEntity_)) {
            ctx.setVisible(beamEntity_, false);
        }
        if (ctx.isValid(flashLightEntity_)) {
            ctx.setPointLight(flashLightEntity_, glm::vec3{1.0F, 0.65F, 0.25F}, 0.0F, 8.0F);
        }

        savedProps_.clear();
        ctx.world().each<NameComponent, TransformComponent, RigidBodyComponent>(
            [&](const Entity e, const NameComponent& nc, const TransformComponent& xf, const RigidBodyComponent& rb) {
                if (rb.motion == BodyMotion::Dynamic && nc.name != "Player") {
                    savedProps_.push_back(SavedPropPose{.entity = e, .pos = xf.position, .rotDeg = xf.rotationDeg});
                }
            });
    }

    void onDestroy(ScriptContext& ctx) override {
        ctx.saveState("sandbox.course_state", gCourse());
    }

    void onUpdate(ScriptContext& ctx, const float dt) override {
        const auto& input = ctx.input();

        if (input.isActionPressed("Pause")) {
            const bool nowPaused = input.isContextEnabled("Gameplay");
            ctx.setInputContextEnabled("Gameplay", !nowPaused);
            ctx.setCursorLocked(false);
            std::println("sandbox_game: {}", nowPaused ? "PAUSED" : "RESUMED");
        }

        if (!input.isContextEnabled("Gameplay")) {
            return;
        }

        if (!gCourse().goalReached) {
            gCourse().elapsedSec += dt;
        }

        if (fxTimer_ > 0.0F) {
            fxTimer_ = std::max(0.0F, fxTimer_ - dt);
            const float t = fxTimer_ / kFxDuration;
            if (ctx.isValid(flashLightEntity_)) {
                ctx.setPointLight(flashLightEntity_, glm::vec3{1.0F, 0.72F, 0.30F}, 95.0F * t * t, 9.0F);
            }
            if (fxTimer_ <= 0.0F && ctx.isValid(beamEntity_)) {
                ctx.setVisible(beamEntity_, false);
            }
        }

        if (input.isActionPressed("Jump")) {
            jumpBuffer_ = 0.14F;
        } else {
            jumpBuffer_ = std::max(0.0F, jumpBuffer_ - dt);
        }

        if (input.isActionPressed("Reset")) {
            resetCourse(ctx, true);
        }

        if (input.isActionPressed("Fire")) {
            fireRaycastShot(ctx);
        }

        if (ctx.position(ctx.self()).y < -6.0F) {
            ctx.teleportBody(ctx.self(), gCourse().checkpointPos, glm::vec3{0.0F});
            std::println("sandbox_game: fell out of bounds -> respawned at checkpoint");
        }
    }

    void onFixedUpdate(ScriptContext& ctx, const float fixedDt) override {
        if (!ctx.input().isContextEnabled("Gameplay")) {
            return;
        }

        const auto& input = ctx.input();
        const Entity self = ctx.self();
        const glm::vec3 pos = ctx.position(self);

        const RaycastHit groundHit = ctx.raycast(pos, glm::vec3{0.0F, -1.0F, 0.0F}, 0.85F, self);
        const bool grounded = groundHit.hit;
        if (grounded) {
            coyoteTimer_ = 0.12F;
        } else {
            coyoteTimer_ = std::max(0.0F, coyoteTimer_ - fixedDt);
        }

        glm::vec3 platformVel{0.0F};
        if (grounded && !groundHit.entity.isNull()) {
            platformVel = ctx.linearVelocity(groundHit.entity);
        }

        glm::vec3 camFwd = ctx.cameraForward();
        camFwd.y = 0.0F;
        if (glm::dot(camFwd, camFwd) > 1e-6F) {
            camFwd = glm::normalize(camFwd);
        } else {
            camFwd = glm::vec3{0.0F, 0.0F, -1.0F};
        }
        const glm::vec3 camRight = glm::normalize(glm::cross(camFwd, glm::vec3{0.0F, 1.0F, 0.0F}));

        glm::vec3 moveDir = (camFwd * input.axis("MoveForward")) + (camRight * input.axis("MoveRight"));
        const float moveLenSq = glm::dot(moveDir, moveDir);
        if (moveLenSq > 1.0F) {
            moveDir /= std::sqrt(moveLenSq);
        }

        const float maxSpeed = input.isActionDown("Sprint") ? 9.5F : 5.8F;
        const glm::vec3 desiredHoriz = moveDir * maxSpeed + glm::vec3{platformVel.x, 0.0F, platformVel.z};

        glm::vec3 vel = ctx.linearVelocity(self);
        const float accel = grounded ? 16.0F : 6.0F;
        const float blend = std::min(1.0F, accel * fixedDt);
        vel.x = glm::mix(vel.x, desiredHoriz.x, blend);
        vel.z = glm::mix(vel.z, desiredHoriz.z, blend);

        if (jumpBuffer_ > 0.0F && coyoteTimer_ > 0.0F) {
            jumpBuffer_ = 0.0F;
            coyoteTimer_ = 0.0F;
            vel.y = 7.4F;
        }

        const bool hasInput = moveLenSq > 1e-4F;
        const bool hasMotion = ((vel.x * vel.x) + (vel.y * vel.y) + (vel.z * vel.z)) > 1e-4F;
        if (hasInput || hasMotion) {
            ctx.setLinearVelocity(self, vel);
        }
    }

   private:
    static constexpr float kFxDuration = 0.14F;

    void fireRaycastShot(ScriptContext& ctx) {
        const Entity self = ctx.self();
        const glm::vec3 camOrigin = ctx.cameraPosition();
        const glm::vec3 camDir = ctx.cameraForward();
        const glm::vec3 muzzlePos = ctx.position(self) + glm::vec3{0.0F, 0.45F, 0.0F} + (ctx.cameraRight() * 0.45F);

        const RaycastHit hit = ctx.raycast(camOrigin, camDir, 60.0F, self);
        const glm::vec3 endPoint = hit.hit ? hit.point : (camOrigin + camDir * 45.0F);
        ++gCourse().shotsFired;

        if (hit.hit) {
            const glm::vec3 dirFromMuzzle = glm::normalize(endPoint - muzzlePos);
            const glm::vec3 impulse = (dirFromMuzzle * 14.0F) + glm::vec3{0.0F, 3.2F, 0.0F};
            ctx.addImpulseAtPosition(hit.entity, impulse, hit.point);
            ++gCourse().targetsHit;
            std::println("sandbox_game: shot #{} hit '{}' at {:.2f}m", gCourse().shotsFired, ctx.entityName(hit.entity),
                         hit.distance);
        }

        if (ctx.isValid(beamEntity_)) {
            const glm::vec3 delta = endPoint - muzzlePos;
            const float len = glm::length(delta);
            if (len > 0.05F) {
                const glm::vec3 dir = delta / len;
                ctx.setPosition(beamEntity_, muzzlePos + (dir * (len * 0.5F)));
                ctx.setRotationDeg(beamEntity_, vecToEulerDeg(dir));
                ctx.setScale(beamEntity_, glm::vec3{0.045F, 0.045F, len});
                ctx.setVisible(beamEntity_, true);
            }
        }
        if (ctx.isValid(flashLightEntity_)) {
            const glm::vec3 lightPos = hit.hit ? (hit.point + (hit.normal * 0.25F)) : (muzzlePos + (camDir * 0.5F));
            ctx.setPosition(flashLightEntity_, lightPos);
            ctx.setPointLight(flashLightEntity_, glm::vec3{1.0F, 0.72F, 0.30F}, 95.0F, 9.0F);
        }
        fxTimer_ = kFxDuration;
    }

    void resetCourse(ScriptContext& ctx, const bool fullReset) {
        if (fullReset) {
            gCourse().checkpointPos = gCourse().spawnPos;
            gCourse().elapsedSec = 0.0F;
            gCourse().goalReached = false;
            gCourse().shotsFired = 0;
            gCourse().targetsHit = 0;
            ++gCourse().generation;
            for (const SavedPropPose& p : savedProps_) {
                if (ctx.isValid(p.entity)) {
                    ctx.teleportBody(p.entity, p.pos, p.rotDeg);
                }
            }
        }
        ctx.teleportBody(ctx.self(), gCourse().checkpointPos, glm::vec3{0.0F});
        std::println("sandbox_game: course reset");
    }

    Entity beamEntity_ = Entity::null();
    Entity flashLightEntity_ = Entity::null();
    std::vector<SavedPropPose> savedProps_;
    float jumpBuffer_ = 0.0F;
    float coyoteTimer_ = 0.0F;
    float fxTimer_ = 0.0F;
};

class KinematicPlatformScript final : public Script {
   public:
    void onStart(ScriptContext& ctx) override {
        origin_ = ctx.position(ctx.self());
        rotDeg_ = ctx.rotationDeg(ctx.self());
    }

    void onFixedUpdate(ScriptContext& ctx, const float fixedDt) override {
        time_ += fixedDt;
        const float offsetX = std::sin(time_ * 1.35F) * 2.4F;
        const glm::vec3 nextPos{origin_.x + offsetX, origin_.y, origin_.z};
        ctx.moveKinematic(ctx.self(), nextPos, rotDeg_, fixedDt);
    }

   private:
    glm::vec3 origin_{0.0F};
    glm::vec3 rotDeg_{0.0F};
    float time_ = 0.0F;
};

class CheckpointTriggerScript final : public Script {
   public:
    void onStart(ScriptContext& ctx) override {
        beaconLight_ = ctx.findEntity("Checkpoint Light");
        activatedGen_ = 0;
        if (ctx.isValid(beaconLight_)) {
            ctx.setPointLight(beaconLight_, glm::vec3{0.25F, 0.55F, 1.0F}, 22.0F, 6.0F);
        }
    }

    void onUpdate(ScriptContext& ctx, const float dt) override {
        (void)dt;
        if (lastGen_ != gCourse().generation) {
            lastGen_ = gCourse().generation;
            activatedGen_ = 0;
            if (ctx.isValid(beaconLight_)) {
                ctx.setPointLight(beaconLight_, glm::vec3{0.25F, 0.55F, 1.0F}, 22.0F, 6.0F);
            }
        }
    }

    void onTriggerEnter(ScriptContext& ctx, const Entity other) override {
        if (activatedGen_ == gCourse().generation || ctx.entityName(other) != "Player") {
            return;
        }
        activatedGen_ = gCourse().generation;
        gCourse().checkpointPos = ctx.position(ctx.self()) + glm::vec3{0.0F, 0.65F, 0.0F};
        if (ctx.isValid(beaconLight_)) {
            ctx.setPointLight(beaconLight_, glm::vec3{0.20F, 1.0F, 0.90F}, 58.0F, 8.0F);
        }
        std::println("sandbox_game: CHECKPOINT REACHED ({:.2f}s)", gCourse().elapsedSec);
    }

   private:
    Entity beaconLight_ = Entity::null();
    uint32_t activatedGen_ = 0;
    uint32_t lastGen_ = 0;
};

class GoalTriggerScript final : public Script {
   public:
    void onUpdate(ScriptContext& ctx, const float dt) override {
        (void)ctx;
        if (cooldown_ > 0.0F) {
            cooldown_ = std::max(0.0F, cooldown_ - dt);
        }
    }

    void onTriggerEnter(ScriptContext& ctx, const Entity other) override {
        if (ctx.entityName(other) != "Player") {
            return;
        }
        const bool wasInside = inside_;
        inside_ = true;
        if (wasInside || cooldown_ > 0.0F) {
            return;
        }
        cooldown_ = 2.5F;
        gCourse().goalReached = true;
        ++goalCount_;
        std::println("sandbox_game: COURSE COMPLETE #{} in {:.2f}s! (shots: {}, hits: {}) [Press R to reset]",
                     goalCount_, gCourse().elapsedSec, gCourse().shotsFired, gCourse().targetsHit);
        ctx.addImpulse(other, glm::vec3{0.0F, 3.8F, 0.0F});
    }

    void onTriggerExit(ScriptContext& ctx, const Entity other) override {
        if (ctx.entityName(other) == "Player") {
            inside_ = false;
        }
    }

   private:
    bool inside_ = false;
    float cooldown_ = 0.0F;
    uint32_t goalCount_ = 0;
};

}  // namespace

void registerSandboxScripts(ScriptRegistry& registry) {
    registry.registerScript<FollowCameraScript>("FollowCamera");
    registry.registerScript<PlayerControllerScript>("PlayerController");
    registry.registerScript<KinematicPlatformScript>("KinematicPlatform");
    registry.registerScript<CheckpointTriggerScript>("CheckpointTrigger");
    registry.registerScript<GoalTriggerScript>("GoalTrigger");
    registerWalkingSimScripts(registry);
}

void unregisterSandboxScripts(ScriptRegistry& registry) {
    registry.unregisterScript("FollowCamera");
    registry.unregisterScript("PlayerController");
    registry.unregisterScript("KinematicPlatform");
    registry.unregisterScript("CheckpointTrigger");
    registry.unregisterScript("GoalTrigger");
    unregisterWalkingSimScripts(registry);
}

#if defined(ONORA_STATIC_GAME_MODULE)
void registerSandboxScripts() {
    registerSandboxScripts(ScriptRegistry::global());
}
#endif

}  // namespace onora::gameplay

extern "C" void onoraRegisterModule(onora::ScriptRegistry* registry) {
    if (registry != nullptr) {
        onora::gameplay::registerSandboxScripts(*registry);
    }
}

extern "C" void onoraUnregisterModule(onora::ScriptRegistry* registry) {
    if (registry != nullptr) {
        onora::gameplay::unregisterSandboxScripts(*registry);
    }
}
