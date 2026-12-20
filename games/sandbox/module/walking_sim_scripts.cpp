#include "runtime/script.hpp"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace onora::gameplay {

namespace {

constexpr float kWalkSpeed = 1.55F;
constexpr float kSprintSpeed = 2.35F;
constexpr float kLookSensitivity = 0.16F;
constexpr float kEyeOffsetFromBody = 0.86F;
constexpr float kBaseFov = 64.0F;
constexpr float kGateOpenDistance = 4.4F;
constexpr float kGateOpenSpeed = 0.72F;
constexpr float kInfectionBuildBase = 0.006F;
constexpr float kInfectionBuildChamber = 0.2F;
constexpr float kInfectionBuildProximity = 0.08F;
constexpr float kInfectionDecay = 0.2F;
constexpr float kBaseHeartRate = 56.0F;
constexpr float kMaxHeartRate = 44.0F;
constexpr float kWarpRampStartZ = -16.4F;
constexpr float kWarpRampEndZ = -42.0F;
constexpr float kWarpFadeStartZ = -42.3F;
constexpr float kWarpTeleportZ = -44.4F;
const glm::vec3 kStartPosition{0.0F, 0.95F, 11.2F};

auto smoothstepRange(const float edge0, const float edge1, const float x) -> float {
    if (std::abs(edge1 - edge0) < 1e-6F) {
        return x >= edge1 ? 1.0F : 0.0F;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

class WalkingSimPlayerScript final : public Script {
   public:
    void onStart(ScriptContext& ctx) override {
        ctx.setCursorLocked(true);
        ctx.setInputContextEnabled("Gameplay", true);
        gate_ = ctx.findEntity("Dissolve Gate");
        relic_ = ctx.findEntity("Liquid Relic");
        holo_ = ctx.findEntity("Holo Scribe");
        core_ = ctx.findEntity("Parasite Relic");
        parasiteLight_ = ctx.findEntity("Parasite Light");
        warpDoor_ = ctx.findEntity("Warp Door");
        warpLight_ = ctx.findEntity("Warp Door Light");
        yawDeg_ = ctx.cameraYawDeg();
        pitchDeg_ = -2.0F;
        exposure_ = 0.0F;
        heartbeatPhase_ = 0.0F;
        bobPhase_ = 0.0F;
        gateProgress_ = 0.0F;
        walkedDistance_ = 0.0F;
        exploreTime_ = 0.0F;
        warp_ = 0.0F;
        applyAtmosphere(ctx, 0.0F);
        const glm::vec3 pos = ctx.position(ctx.self());
        ctx.setCameraPose(pos + glm::vec3{0.0F, kEyeOffsetFromBody, 0.0F}, yawDeg_, pitchDeg_);
    }

    void onUpdate(ScriptContext& ctx, const float dt) override {
        const auto& input = ctx.input();
        if (input.isActionPressed("ToggleCursor")) {
            ctx.setCursorLocked(!ctx.isCursorLocked());
        }
        if (input.isActionPressed("Pause")) {
            const bool enabled = input.isContextEnabled("Gameplay");
            ctx.setInputContextEnabled("Gameplay", !enabled);
            ctx.setCursorLocked(false);
        }
        if (!input.isContextEnabled("Gameplay")) {
            return;
        }
        updateAtmosphere(ctx, dt);
    }

    void onFixedUpdate(ScriptContext& ctx, const float fixedDt) override {
        if (!ctx.input().isContextEnabled("Gameplay")) {
            return;
        }
        const auto& input = ctx.input();
        const Entity self = ctx.self();
        const glm::vec3 pos = ctx.position(self);
        const RaycastHit ground = ctx.raycast(pos, glm::vec3{0.0F, -1.0F, 0.0F}, 0.95F, self);
        const float yawRad = glm::radians(yawDeg_);
        const glm::vec3 forward{std::cos(yawRad), 0.0F, std::sin(yawRad)};
        const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3{0.0F, 1.0F, 0.0F}));
        glm::vec3 wish = (forward * input.axis("MoveForward")) + (right * input.axis("MoveRight"));
        const float wishLenSq = glm::dot(wish, wish);
        if (wishLenSq > 1.0F) {
            wish /= std::sqrt(wishLenSq);
        }
        const float speed = input.isActionDown("Sprint") ? kSprintSpeed : kWalkSpeed;
        const glm::vec3 desired = wish * speed;
        glm::vec3 velocity = ctx.linearVelocity(self);
        const float blend = std::min(1.0F, (ground.hit ? 13.0F : 3.0F) * fixedDt);
        velocity.x = glm::mix(velocity.x, desired.x, blend);
        velocity.z = glm::mix(velocity.z, desired.z, blend);
        if (ground.hit && input.isActionPressed("Jump")) {
            velocity.y = 3.9F;
        }
        ctx.setLinearVelocity(self, velocity);
        const float horizontalSpeed = std::sqrt((velocity.x * velocity.x) + (velocity.z * velocity.z));
        walkedDistance_ += horizontalSpeed * fixedDt;
    }

    void onLateUpdate(ScriptContext& ctx, const float dt) override {
        if (!ctx.input().isContextEnabled("Gameplay")) {
            return;
        }
        const auto& input = ctx.input();
        if (ctx.isCursorLocked() || input.isActionDown("Look")) {
            const glm::vec2 delta = input.mouseDelta();
            yawDeg_ += delta.x * kLookSensitivity;
            pitchDeg_ = std::clamp(pitchDeg_ - (delta.y * kLookSensitivity), -74.0F, 66.0F);
        }
        const Entity self = ctx.self();
        const glm::vec3 pos = ctx.position(self);
        const glm::vec3 velocity = ctx.linearVelocity(self);
        const float horizontalSpeed = std::sqrt((velocity.x * velocity.x) + (velocity.z * velocity.z));
        const float bobStrength = smoothstepRange(0.15F, 1.5F, horizontalSpeed);
        bobPhase_ += dt * (4.6F + horizontalSpeed * 2.6F);
        const float bobY = std::sin(bobPhase_) * 0.022F * bobStrength;
        const float bobSide = std::cos(bobPhase_ * 0.5F) * 0.012F * bobStrength;
        const float yawRad = glm::radians(yawDeg_);
        const glm::vec3 right{std::cos(yawRad + 1.5707963F), 0.0F, std::sin(yawRad + 1.5707963F)};
        const glm::vec3 eye = pos + glm::vec3{0.0F, kEyeOffsetFromBody + bobY, 0.0F} + right * bobSide;
        ctx.setCameraPose(eye, yawDeg_, pitchDeg_);
        const float targetFov = kBaseFov + 2.6F * smoothstepRange(0.2F, 2.35F, horizontalSpeed);
        ctx.setCameraFovDeg(glm::mix(ctx.cameraFovDeg(), targetFov, 1.0F - std::exp(-5.0F * dt)));
    }

   private:
    void updateAtmosphere(ScriptContext& ctx, const float dt) {
        exploreTime_ += dt;
        const Entity self = ctx.self();
        glm::vec3 pos = ctx.position(self);
        bool teleported = false;
        if (pos.z <= kWarpTeleportZ) {
            ctx.teleportBody(self, kStartPosition, glm::vec3{0.0F});
            ctx.setLinearVelocity(self, glm::vec3{0.0F});
            pos = kStartPosition;
            yawDeg_ = -90.0F;
            pitchDeg_ = -2.0F;
            bobPhase_ = 0.0F;
            heartbeatPhase_ = 0.0F;
            exposure_ = 0.0F;
            teleported = true;
            ctx.setCameraPose(pos + glm::vec3{0.0F, kEyeOffsetFromBody, 0.0F}, yawDeg_, pitchDeg_);
        }
        warp_ = std::clamp((kWarpRampStartZ - pos.z) / (kWarpRampStartZ - kWarpRampEndZ), 0.0F, 1.0F);
        const float warpFadeRaw =
            std::clamp((kWarpFadeStartZ - pos.z) / (kWarpFadeStartZ - kWarpTeleportZ), 0.0F, 1.0F);
        warpBlur_ = smoothstepRange(0.0F, 0.65F, warpFadeRaw);
        warpFade_ = warpFadeRaw * warpFadeRaw;
        const glm::vec3 velocity = teleported ? glm::vec3{0.0F} : ctx.linearVelocity(self);
        const float horizontalSpeed = std::sqrt((velocity.x * velocity.x) + (velocity.z * velocity.z));
        glm::vec3 corePos{0.0F, 1.25F, -9.7F};
        if (ctx.isValid(core_)) {
            corePos = ctx.worldPosition(core_);
        }
        if (ctx.isValid(gate_)) {
            const glm::vec3 gatePos = ctx.worldPosition(gate_);
            const float distanceToGate = glm::distance(pos, gatePos);
            if (distanceToGate < kGateOpenDistance) {
                gateOpenRequested_ = true;
            }
            if (gateOpenRequested_) {
                gateProgress_ = std::min(1.0F, gateProgress_ + dt * kGateOpenSpeed);
                ctx.setEntityShaderParam(gate_, "dissolve_amount", gateProgress_);
                if (gateProgress_ > 0.995F) {
                    ctx.setVisible(gate_, false);
                }
            }
        }
        const float chamber = 1.0F - smoothstepRange(-7.2F, -4.2F, pos.z);
        const float coreDistance = glm::distance(pos, corePos);
        const float proximity = 1.0F - smoothstepRange(2.2F, 6.5F, coreDistance);
        const float buildRate = kInfectionBuildBase + (kInfectionBuildChamber * chamber) +
                                (kInfectionBuildProximity * proximity);
        if (chamber > 0.02F || coreDistance < 6.5F) {
            exposure_ = std::min(1.0F, exposure_ + (buildRate * dt));
        } else {
            exposure_ = std::max(0.0F, exposure_ - (kInfectionDecay * dt));
        }
        const float heartRate = kBaseHeartRate + (kMaxHeartRate * exposure_);
        heartbeatPhase_ += dt * (heartRate / 60.0F) * 6.2831853F;
        const float beatA = std::pow(0.5F + (0.5F * std::sin(heartbeatPhase_)), 6.0F);
        const float beatB = std::pow(0.5F + (0.5F * std::sin((heartbeatPhase_ * 2.0F) - 0.85F)), 8.0F);
        const float heartbeat = std::clamp((beatA * 0.7F) + (beatB * 0.45F), 0.0F, 1.0F) * exposure_;
        applyAtmosphere(ctx, dt, heartbeat, exposure_, horizontalSpeed);
    }

    void applyAtmosphere(ScriptContext& ctx, const float dt) {
        applyAtmosphere(ctx, dt, 0.0F, exposure_, 0.0F);
    }

    void applyAtmosphere(ScriptContext& ctx, const float dt, const float heartbeat, const float exposure,
                         const float horizontalSpeed) {
        (void)dt;
        (void)horizontalSpeed;
        const float inf = std::clamp(exposure, 0.0F, 1.0F);
        const float warp = std::clamp(warp_, 0.0F, 1.0F);
        const float warpAberration = 0.048F * warp;
        ctx.setPostParam("color_grade", "aberration",
                         0.0006F + (0.0032F * inf * inf) + (0.0005F * heartbeat) + warpAberration);
        ctx.setPostParam("color_grade", "contrast", 1.02F + (0.16F * inf));
        ctx.setPostParam("color_grade", "saturation", 1.03F - (0.14F * inf));
        ctx.setPostParam("color_grade", "bloom", 0.08F + (0.06F * inf));
        ctx.setPostParam("color_grade", "streak", 0.04F + (0.1F * inf));
        ctx.setPostParam("color_grade", "vignette", 0.25F + (0.12F * inf) + (0.46F * warp));
        ctx.setPostParam("infection", "infection", inf);
        ctx.setPostParam("infection", "pulse", heartbeat);
        ctx.setPostParam("infection", "vein_scale", 2.7F + (1.5F * inf));
        ctx.setPostParam("screen_fade", "blur", warpBlur_);
        ctx.setPostParam("screen_fade", "fade", warpFade_);
        if (ctx.isValid(core_)) {
            ctx.setEntityShaderParam(core_, "infection", inf);
            ctx.setEntityShaderParam(core_, "pulse", heartbeat);
        }
        if (ctx.isValid(relic_)) {
            const float relicDistance = glm::distance(ctx.position(ctx.self()), ctx.worldPosition(relic_));
            const float presence = 1.0F - smoothstepRange(1.4F, 4.8F, relicDistance);
            ctx.setEntityShaderParam(relic_, "emission_power", 0.45F + (0.22F * presence));
        }
        if (ctx.isValid(holo_)) {
            const float holoDistance = glm::distance(ctx.position(ctx.self()), ctx.worldPosition(holo_));
            const float presence = 1.0F - smoothstepRange(1.2F, 5.0F, holoDistance);
            ctx.setEntityShaderParam(holo_, "glitch_amount", 0.04F + (0.035F * presence));
            ctx.setEntityShaderParam(holo_, "emission_power", 0.78F + (0.22F * presence));
        }
        if (ctx.isValid(parasiteLight_)) {
            const glm::vec3 calm{0.75F, 0.28F, 0.42F};
            const glm::vec3 infected{1.0F, 0.08F, 0.16F};
            const glm::vec3 color = glm::mix(calm, infected, inf);
            const float intensity = 6.0F + (18.0F * inf) + (5.0F * heartbeat);
            ctx.setPointLight(parasiteLight_, color, intensity, 9.5F);
        }
        if (ctx.isValid(warpDoor_)) {
            ctx.setEntityShaderParam(warpDoor_, "strength", 0.9F + (0.6F * warp));
        }
        if (ctx.isValid(warpLight_)) {
            const glm::vec3 calm{0.86F, 0.9F, 1.0F};
            const glm::vec3 peak{1.0F, 1.0F, 1.0F};
            ctx.setPointLight(warpLight_, glm::mix(calm, peak, warp), 6.0F + (10.0F * warp), 11.0F);
        }
    }

    Entity gate_ = Entity::null();
    Entity relic_ = Entity::null();
    Entity holo_ = Entity::null();
    Entity core_ = Entity::null();
    Entity parasiteLight_ = Entity::null();
    Entity warpDoor_ = Entity::null();
    Entity warpLight_ = Entity::null();
    float yawDeg_ = -90.0F;
    float pitchDeg_ = -2.0F;
    float exposure_ = 0.0F;
    float heartbeatPhase_ = 0.0F;
    float bobPhase_ = 0.0F;
    float gateProgress_ = 0.0F;
    float walkedDistance_ = 0.0F;
    float exploreTime_ = 0.0F;
    float warp_ = 0.0F;
    float warpBlur_ = 0.0F;
    float warpFade_ = 0.0F;
    bool gateOpenRequested_ = false;
};

}  // namespace

void registerWalkingSimScripts(ScriptRegistry& registry) {
    registry.registerScript<WalkingSimPlayerScript>("WalkingSimPlayer");
}

void unregisterWalkingSimScripts(ScriptRegistry& registry) {
    registry.unregisterScript("WalkingSimPlayer");
}

}  // namespace onora::gameplay
