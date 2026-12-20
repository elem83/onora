#pragma once

#include "runtime/components.hpp"
#include "runtime/ecs.hpp"
#include "runtime/input.hpp"
#include "runtime/physics.hpp"
#include "runtime/scene_file.hpp"

#include <blutmond.hpp>
#include <cstring>
#include <functional>
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace onora {

class Runtime;

struct DirtyTransformTag {};

class ScriptContext {
   public:
    ScriptContext(Runtime& runtime, World& world, CommandBuffer& commands, Input& input, PhysicsWorld& physics,
                  blutmond::Camera& camera, Entity self = Entity::null());

    [[nodiscard]] auto self() const -> Entity {
        return self_;
    }
    void setSelf(Entity e) {
        self_ = e;
    }

    [[nodiscard]] auto world() -> World& {
        return world_;
    }
    [[nodiscard]] auto world() const -> const World& {
        return world_;
    }
    [[nodiscard]] auto runtime() -> Runtime& {
        return runtime_;
    }
    [[nodiscard]] auto runtime() const -> const Runtime& {
        return runtime_;
    }
    [[nodiscard]] auto commands() -> CommandBuffer& {
        return commands_;
    }
    [[nodiscard]] auto input() const -> const Input& {
        return input_;
    }
    auto postShader(std::string_view nameOrPath) -> blutmond::ShaderEffect*;
    auto entityShader(Entity e) -> blutmond::ShaderEffect*;
    auto materialShader(std::string_view materialName) -> blutmond::ShaderEffect*;
    auto materialAsset(std::string_view assetName) -> blutmond::ShaderEffect*;
    auto setPostParam(std::string_view target, std::string_view param, const float* values, size_t count) -> bool;
    auto setPostParam(std::string_view target, std::string_view param, float value) -> bool;
    auto setPostParam(std::string_view target, std::string_view param, const glm::vec2& value) -> bool;
    auto setPostParam(std::string_view target, std::string_view param, const glm::vec3& value) -> bool;
    auto setPostParam(std::string_view target, std::string_view param, const glm::vec4& value) -> bool;
    auto setEntityShaderParam(Entity e, std::string_view param, const float* values, size_t count) -> bool;
    auto setEntityShaderParam(Entity e, std::string_view param, float value) -> bool;
    auto setEntityShaderParam(Entity e, std::string_view param, const glm::vec2& value) -> bool;
    auto setEntityShaderParam(Entity e, std::string_view param, const glm::vec3& value) -> bool;
    auto setEntityShaderParam(Entity e, std::string_view param, const glm::vec4& value) -> bool;
    auto setMaterialShaderParam(std::string_view materialName, std::string_view param, const float* values,
                                size_t count) -> bool;
    auto setMaterialShaderParam(std::string_view materialName, std::string_view param, float value) -> bool;
    auto setMaterialShaderParam(std::string_view materialName, std::string_view param, const glm::vec3& value)
        -> bool;
    auto setMaterialAssetParam(std::string_view assetName, std::string_view param, const float* values,
                               size_t count) -> bool;
    auto setMaterialAssetParam(std::string_view assetName, std::string_view param, float value) -> bool;
    auto setMaterialAssetParam(std::string_view assetName, std::string_view param, const glm::vec2& value) -> bool;
    auto setMaterialAssetParam(std::string_view assetName, std::string_view param, const glm::vec3& value) -> bool;
    auto setMaterialAssetParam(std::string_view assetName, std::string_view param, const glm::vec4& value) -> bool;
    void setCursorLocked(bool locked);
    [[nodiscard]] auto isCursorLocked() const -> bool;
    void setInputContextEnabled(std::string_view context, bool enabled);
    [[nodiscard]] auto isInputContextEnabled(std::string_view context) const -> bool;
    [[nodiscard]] auto physics() -> PhysicsWorld& {
        return physics_;
    }
    [[nodiscard]] auto physics() const -> const PhysicsWorld& {
        return physics_;
    }

    [[nodiscard]] auto isValid(Entity e) const -> bool;
    [[nodiscard]] auto findEntity(std::string_view name) const -> Entity;
    [[nodiscard]] auto findEntities(std::string_view name) const -> std::vector<Entity>;
    [[nodiscard]] auto entityName(Entity e) const -> std::string_view;

    auto spawnEntity(const SceneEntity& desc) -> Entity;
    void destroyEntity(Entity e);
    auto spawnPointLight(const SceneLight& desc) -> Entity;
    void destroyPointLight(Entity e);

    void setParent(Entity child, Entity parent);
    [[nodiscard]] auto parent(Entity e) const -> Entity;
    [[nodiscard]] auto children(Entity e) const -> std::vector<Entity>;

    [[nodiscard]] auto position(Entity e) const -> glm::vec3;
    void setPosition(Entity e, const glm::vec3& pos);
    [[nodiscard]] auto rotationDeg(Entity e) const -> glm::vec3;
    void setRotationDeg(Entity e, const glm::vec3& rotDeg);
    [[nodiscard]] auto scale(Entity e) const -> glm::vec3;
    void setScale(Entity e, const glm::vec3& s);
    [[nodiscard]] auto worldPosition(Entity e) const -> glm::vec3;
    [[nodiscard]] auto worldForward(Entity e) const -> glm::vec3;
    [[nodiscard]] auto worldRight(Entity e) const -> glm::vec3;
    [[nodiscard]] auto worldUp(Entity e) const -> glm::vec3;
    void lookAt(Entity e, const glm::vec3& targetWorld, const glm::vec3& up = glm::vec3{0.0F, 1.0F, 0.0F});

    void setVisible(Entity e, bool visible);
    void setCastShadows(Entity e, bool castShadows);
    void playAnimation(Entity e, std::string_view clip, AnimationMode mode = AnimationMode::Loop, float speed = 1.0F);
    void pauseAnimation(Entity e);
    void resumeAnimation(Entity e);
    void stopAnimation(Entity e);
    void seekAnimation(Entity e, float seconds);
    void setAnimationSpeed(Entity e, float speed);
    void setAnimationBlend(Entity e, std::string_view clip, float weight);
    void setAnimationRootMotion(Entity e, float factor);
    [[nodiscard]] auto animationClipNames(Entity e) const -> std::vector<std::string>;
    [[nodiscard]] auto animationClip(Entity e) const -> std::string;
    [[nodiscard]] auto animationTime(Entity e) const -> float;
    [[nodiscard]] auto animationDuration(Entity e) const -> float;
    [[nodiscard]] auto animationNormalizedTime(Entity e) const -> float;
    [[nodiscard]] auto animationPlaying(Entity e) const -> bool;
    [[nodiscard]] auto animationFinished(Entity e) const -> bool;
    [[nodiscard]] auto animationRootMotionOffset(Entity e) const -> glm::vec3;
    void setPointLight(Entity e, const glm::vec3& color, float intensity, float radius);
    [[nodiscard]] auto environment() const -> const SceneEnvironment&;
    void setEnvironment(const SceneEnvironment& env);

    void addImpulse(Entity e, const glm::vec3& impulse);
    void addImpulseAtPosition(Entity e, const glm::vec3& impulse, const glm::vec3& worldPoint);
    void addForce(Entity e, const glm::vec3& force);
    void addTorque(Entity e, const glm::vec3& torque);
    void setLinearVelocity(Entity e, const glm::vec3& velocity);
    [[nodiscard]] auto linearVelocity(Entity e) const -> glm::vec3;
    void setAngularVelocity(Entity e, const glm::vec3& angularVel);
    [[nodiscard]] auto angularVelocity(Entity e) const -> glm::vec3;
    void setGravityFactor(Entity e, float factor);
    void setBodyActive(Entity e, bool active);
    void teleportBody(Entity e, const glm::vec3& pos, const glm::vec3& rotDeg);
    void moveKinematic(Entity e, const glm::vec3& pos, const glm::vec3& rotDeg, float dt);
    [[nodiscard]] auto raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
                               Entity ignore = Entity::null()) const -> RaycastHit;
    [[nodiscard]] auto sphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance,
                                  Entity ignore = Entity::null()) const -> RaycastHit;
    [[nodiscard]] auto overlapSphere(const glm::vec3& center, float radius,
                                     Entity ignore = Entity::null()) const -> std::vector<Entity>;

    [[nodiscard]] auto cameraPosition() const -> glm::vec3;
    [[nodiscard]] auto cameraForward() const -> glm::vec3;
    [[nodiscard]] auto cameraRight() const -> glm::vec3;
    [[nodiscard]] auto cameraYawDeg() const -> float;
    [[nodiscard]] auto cameraPitchDeg() const -> float;
    [[nodiscard]] auto cameraFovDeg() const -> float;
    [[nodiscard]] auto activeCamera() const -> Entity;
    void setActiveCamera(Entity cameraEntity);
    void setCameraPose(const glm::vec3& pos, float yawDeg, float pitchDeg);
    void setCameraFovDeg(float fovDeg);
    [[nodiscard]] auto viewportExtent() const -> glm::uvec2;
    [[nodiscard]] auto aspectRatio() const -> float;
    [[nodiscard]] auto screenPointToRay(const glm::vec2& screenPx, glm::vec3& outOrigin,
                                          glm::vec3& outDir) const -> bool;
    [[nodiscard]] auto worldToScreen(const glm::vec3& worldPos, glm::vec2& outPx) const -> bool;

    [[nodiscard]] auto elapsedTime() const -> float;
    [[nodiscard]] auto fixedDeltaTime() const -> float;
    [[nodiscard]] auto frameCount() const -> uint64_t;

    void saveStateBytes(std::string_view key, std::vector<uint8_t> data);
    [[nodiscard]] auto loadStateBytes(std::string_view key) const -> const std::vector<uint8_t>*;

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    void saveState(const std::string_view key, const T& value) {
        std::vector<uint8_t> bytes(sizeof(T));
        std::memcpy(bytes.data(), &value, sizeof(T));
        saveStateBytes(key, std::move(bytes));
    }

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    [[nodiscard]] auto loadState(const std::string_view key, T& outValue) const -> bool {
        const std::vector<uint8_t>* bytes = loadStateBytes(key);
        if (bytes == nullptr || bytes->size() != sizeof(T)) {
            return false;
        }
        std::memcpy(&outValue, bytes->data(), sizeof(T));
        return true;
    }

   private:
    Runtime& runtime_;
    World& world_;
    CommandBuffer& commands_;
    Input& input_;
    PhysicsWorld& physics_;
    blutmond::Camera& camera_;
    Entity self_ = Entity::null();
};

class Script {
   public:
    Script() = default;
    virtual ~Script() = default;
    Script(const Script&) = delete;
    auto operator=(const Script&) -> Script& = delete;
    Script(Script&&) = delete;
    auto operator=(Script&&) -> Script& = delete;

    virtual void onStart(ScriptContext& ctx) {
        (void)ctx;
    }
    virtual void onUpdate(ScriptContext& ctx, float dt) {
        (void)ctx;
        (void)dt;
    }
    virtual void onLateUpdate(ScriptContext& ctx, float dt) {
        (void)ctx;
        (void)dt;
    }
    virtual void onFixedUpdate(ScriptContext& ctx, float fixedDt) {
        (void)ctx;
        (void)fixedDt;
    }
    virtual void onDestroy(ScriptContext& ctx) {
        (void)ctx;
    }
    virtual void onTriggerEnter(ScriptContext& ctx, Entity other) {
        (void)ctx;
        (void)other;
    }
    virtual void onTriggerExit(ScriptContext& ctx, Entity other) {
        (void)ctx;
        (void)other;
    }
    virtual void onCollisionEnter(ScriptContext& ctx, const CollisionEvent& event) {
        (void)ctx;
        (void)event;
    }
};

class ScriptRegistry {
   public:
    using Factory = std::function<std::shared_ptr<Script>()>;

    static auto global() -> ScriptRegistry&;

    void registerFactory(std::string name, Factory factory);
    void unregisterScript(std::string_view name);

    template <typename T>
    void registerScript(std::string name) {
        registerFactory(std::move(name), []() -> std::shared_ptr<Script> { return std::make_shared<T>(); });
    }

    [[nodiscard]] auto create(std::string_view name) const -> std::shared_ptr<Script>;
    [[nodiscard]] auto registeredNames() const -> std::vector<std::string>;

   private:
    std::unordered_map<std::string, Factory> factories_;
};

template <typename T>
class ScriptRegistrar {
   public:
    explicit ScriptRegistrar(std::string name) {
        ScriptRegistry::global().registerScript<T>(std::move(name));
    }
};

}  // namespace onora
