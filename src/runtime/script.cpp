#include "runtime/script.hpp"

#include "runtime/runtime.hpp"

#include <cmath>

#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>

namespace onora {

ScriptContext::ScriptContext(Runtime& runtime, World& world, CommandBuffer& commands, Input& input,
                             PhysicsWorld& physics, blutmond::Camera& camera, const Entity self)
    : runtime_(runtime),
      world_(world),
      commands_(commands),
      input_(input),
      physics_(physics),
      camera_(camera),
      self_(self) {}

auto ScriptContext::postShader(const std::string_view nameOrPath) -> blutmond::ShaderEffect* {
    return runtime_.postShaderEffect(nameOrPath);
}

auto ScriptContext::entityShader(const Entity e) -> blutmond::ShaderEffect* {
    return runtime_.entityShaderEffect(e);
}

auto ScriptContext::materialShader(const std::string_view materialName) -> blutmond::ShaderEffect* {
    return runtime_.materialShaderEffect(materialName);
}

auto ScriptContext::materialAsset(const std::string_view assetName) -> blutmond::ShaderEffect* {
    return runtime_.materialAsset(assetName);
}

auto ScriptContext::setPostParam(const std::string_view target, const std::string_view param, const float* values,
                                 const size_t count) -> bool {
    blutmond::ShaderEffect* effect = runtime_.postShaderEffect(target);
    return effect != nullptr && effect->setParam(param, values, count);
}

auto ScriptContext::setPostParam(const std::string_view target, const std::string_view param, const float value)
    -> bool {
    return setPostParam(target, param, &value, 1);
}

auto ScriptContext::setPostParam(const std::string_view target, const std::string_view param,
                                 const glm::vec2& value) -> bool {
    return setPostParam(target, param, &value.x, 2);
}

auto ScriptContext::setPostParam(const std::string_view target, const std::string_view param,
                                 const glm::vec3& value) -> bool {
    return setPostParam(target, param, &value.x, 3);
}

auto ScriptContext::setPostParam(const std::string_view target, const std::string_view param,
                                 const glm::vec4& value) -> bool {
    return setPostParam(target, param, &value.x, 4);
}

auto ScriptContext::setEntityShaderParam(const Entity e, const std::string_view param, const float* values,
                                         const size_t count) -> bool {
    blutmond::ShaderEffect* effect = runtime_.entityShaderEffect(e);
    return effect != nullptr && effect->setParam(param, values, count);
}

auto ScriptContext::setEntityShaderParam(const Entity e, const std::string_view param, const float value) -> bool {
    return setEntityShaderParam(e, param, &value, 1);
}

auto ScriptContext::setEntityShaderParam(const Entity e, const std::string_view param, const glm::vec2& value)
    -> bool {
    return setEntityShaderParam(e, param, &value.x, 2);
}

auto ScriptContext::setEntityShaderParam(const Entity e, const std::string_view param, const glm::vec3& value)
    -> bool {
    return setEntityShaderParam(e, param, &value.x, 3);
}

auto ScriptContext::setEntityShaderParam(const Entity e, const std::string_view param, const glm::vec4& value)
    -> bool {
    return setEntityShaderParam(e, param, &value.x, 4);
}

auto ScriptContext::setMaterialShaderParam(const std::string_view materialName, const std::string_view param,
                                           const float* values, const size_t count) -> bool {
    blutmond::ShaderEffect* effect = runtime_.materialShaderEffect(materialName);
    return effect != nullptr && effect->setParam(param, values, count);
}

auto ScriptContext::setMaterialShaderParam(const std::string_view materialName, const std::string_view param,
                                           const float value) -> bool {
    return setMaterialShaderParam(materialName, param, &value, 1);
}

auto ScriptContext::setMaterialShaderParam(const std::string_view materialName, const std::string_view param,
                                           const glm::vec3& value) -> bool {
    return setMaterialShaderParam(materialName, param, &value.x, 3);
}
auto ScriptContext::setMaterialAssetParam(const std::string_view assetName, const std::string_view param,
                                          const float* values, const size_t count) -> bool {
    bool any = false;
    for (blutmond::ShaderEffect* effect : runtime_.materialAssetEffects(assetName)) {
        if (effect != nullptr && effect->setParam(param, values, count)) {
            any = true;
        }
    }
    return any;
}

auto ScriptContext::setMaterialAssetParam(const std::string_view assetName, const std::string_view param,
                                          const float value) -> bool {
    return setMaterialAssetParam(assetName, param, &value, 1);
}

auto ScriptContext::setMaterialAssetParam(const std::string_view assetName, const std::string_view param,
                                          const glm::vec2& value) -> bool {
    return setMaterialAssetParam(assetName, param, &value.x, 2);
}

auto ScriptContext::setMaterialAssetParam(const std::string_view assetName, const std::string_view param,
                                          const glm::vec3& value) -> bool {
    return setMaterialAssetParam(assetName, param, &value.x, 3);
}

auto ScriptContext::setMaterialAssetParam(const std::string_view assetName, const std::string_view param,
                                          const glm::vec4& value) -> bool {
    return setMaterialAssetParam(assetName, param, &value.x, 4);
}

void ScriptContext::setCursorLocked(const bool locked) {
    input_.setCursorLocked(locked);
}

auto ScriptContext::isCursorLocked() const -> bool {
    return input_.isCursorLocked();
}

void ScriptContext::setInputContextEnabled(const std::string_view context, const bool enabled) {
    input_.setContextEnabled(context, enabled);
}

auto ScriptContext::isInputContextEnabled(const std::string_view context) const -> bool {
    return input_.isContextEnabled(context);
}

auto ScriptContext::isValid(const Entity e) const -> bool {
    return world_.valid(e);
}

auto ScriptContext::findEntity(const std::string_view name) const -> Entity {
    Entity found = Entity::null();
    world_.each<NameComponent>([&](const Entity e, const NameComponent& comp) {
        if (found.isNull() && comp.name == name) {
            found = e;
        }
    });
    return found;
}

auto ScriptContext::findEntities(const std::string_view name) const -> std::vector<Entity> {
    std::vector<Entity> out;
    world_.each<NameComponent>([&](const Entity e, const NameComponent& comp) {
        if (comp.name == name) {
            out.push_back(e);
        }
    });
    return out;
}

auto ScriptContext::entityName(const Entity e) const -> std::string_view {
    if (const auto* comp = world_.tryGet<NameComponent>(e)) {
        return comp->name;
    }
    return {};
}

auto ScriptContext::spawnEntity(const SceneEntity& desc) -> Entity {
    return runtime_.spawnEntity(desc);
}

void ScriptContext::destroyEntity(const Entity e) {
    runtime_.queueDestroyEntity(e);
}

auto ScriptContext::spawnPointLight(const SceneLight& desc) -> Entity {
    return runtime_.addPointLight(desc);
}

void ScriptContext::destroyPointLight(const Entity e) {
    runtime_.queueDestroyEntity(e);
}

void ScriptContext::setParent(const Entity child, const Entity parent) {
    runtime_.setParent(child, parent);
}

auto ScriptContext::parent(const Entity e) const -> Entity {
    if (const auto* hier = world_.tryGet<HierarchyComponent>(e)) {
        return hier->parent;
    }
    return Entity::null();
}

auto ScriptContext::children(const Entity e) const -> std::vector<Entity> {
    if (const auto* hier = world_.tryGet<HierarchyComponent>(e)) {
        return hier->children;
    }
    return {};
}

auto ScriptContext::position(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        return xf->position;
    }
    return glm::vec3{0.0F};
}

void ScriptContext::setPosition(const Entity e, const glm::vec3& pos) {
    if (auto* xf = world_.tryGet<TransformComponent>(e)) {
        xf->position = pos;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

auto ScriptContext::rotationDeg(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        return xf->rotationDeg;
    }
    return glm::vec3{0.0F};
}

void ScriptContext::setRotationDeg(const Entity e, const glm::vec3& rotDeg) {
    if (auto* xf = world_.tryGet<TransformComponent>(e)) {
        xf->rotationDeg = rotDeg;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

auto ScriptContext::scale(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        return xf->scale;
    }
    return glm::vec3{1.0F};
}

void ScriptContext::setScale(const Entity e, const glm::vec3& s) {
    if (auto* xf = world_.tryGet<TransformComponent>(e)) {
        xf->scale = s;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

auto ScriptContext::worldPosition(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        return glm::vec3(xf->worldMatrix[3]);
    }
    return glm::vec3{0.0F};
}

auto ScriptContext::worldForward(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        const glm::vec3 dir{xf->worldMatrix[2]};
        const float lenSq = glm::dot(dir, dir);
        if (lenSq > 1e-8F) {
            return dir / std::sqrt(lenSq);
        }
    }
    return glm::vec3{0.0F, 0.0F, 1.0F};
}

auto ScriptContext::worldRight(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        const glm::vec3 dir{xf->worldMatrix[0]};
        const float lenSq = glm::dot(dir, dir);
        if (lenSq > 1e-8F) {
            return dir / std::sqrt(lenSq);
        }
    }
    return glm::vec3{1.0F, 0.0F, 0.0F};
}

auto ScriptContext::worldUp(const Entity e) const -> glm::vec3 {
    if (const auto* xf = world_.tryGet<TransformComponent>(e)) {
        const glm::vec3 dir{xf->worldMatrix[1]};
        const float lenSq = glm::dot(dir, dir);
        if (lenSq > 1e-8F) {
            return dir / std::sqrt(lenSq);
        }
    }
    return glm::vec3{0.0F, 1.0F, 0.0F};
}

void ScriptContext::lookAt(const Entity e, const glm::vec3& targetWorld, const glm::vec3& up) {
    (void)up;
    const glm::vec3 pos = worldPosition(e);
    const glm::vec3 dir = targetWorld - pos;
    const float lenSq = glm::dot(dir, dir);
    if (lenSq <= 1e-8F) {
        return;
    }
    const glm::vec3 n = dir / std::sqrt(lenSq);
    const float yawDeg = glm::degrees(std::atan2(n.x, n.z));
    const float horiz = std::sqrt((n.x * n.x) + (n.z * n.z));
    const float pitchDeg = glm::degrees(-std::atan2(n.y, std::max(horiz, 1e-5F)));
    setRotationDeg(e, glm::vec3{pitchDeg, yawDeg, 0.0F});
}

void ScriptContext::setVisible(const Entity e, const bool visible) {
    if (auto* mc = world_.tryGet<MeshComponent>(e)) {
        mc->visible = visible;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::setCastShadows(const Entity e, const bool castShadows) {
    if (auto* mc = world_.tryGet<MeshComponent>(e)) {
        mc->castShadows = castShadows;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

namespace {

auto animationComponentFor(ScriptContext& ctx, const Entity e) -> AnimationComponent* {
    if (ctx.world().tryGet<MeshComponent>(e) == nullptr) {
        return nullptr;
    }
    if (auto* anim = ctx.world().tryGet<AnimationComponent>(e)) {
        return anim;
    }
    return &ctx.world().emplace<AnimationComponent>(e, AnimationComponent{});
}

auto firstInstanceHandle(const ScriptContext& ctx, const Entity e) -> blutmond::scene::InstanceHandle {
    const auto* mesh = ctx.world().tryGet<MeshComponent>(e);
    if (mesh == nullptr || mesh->instances.empty()) {
        return {};
    }
    return mesh->instances.front().handle;
}

auto blutmondAnimationState(const ScriptContext& ctx, const Entity e) -> std::optional<blutmond::InstanceAnimationState> {
    return ctx.runtime().scene().instanceAnimationState(firstInstanceHandle(ctx, e));
}

}  // namespace

void ScriptContext::playAnimation(const Entity e, const std::string_view clip, const AnimationMode mode,
                                  const float speed) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->clip = std::string{clip};
        anim->mode = mode;
        anim->speed = speed;
        anim->state = AnimationState::Playing;
        anim->seekTime = 0.0F;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::pauseAnimation(const Entity e) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->state = AnimationState::Paused;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::resumeAnimation(const Entity e) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->state = AnimationState::Playing;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::stopAnimation(const Entity e) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->state = AnimationState::Stopped;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::seekAnimation(const Entity e, const float seconds) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->seekTime = seconds;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::setAnimationSpeed(const Entity e, const float speed) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->speed = speed;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::setAnimationBlend(const Entity e, const std::string_view clip, const float weight) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->blendClip = std::string{clip};
        anim->blendWeight = weight;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

void ScriptContext::setAnimationRootMotion(const Entity e, const float factor) {
    if (auto* anim = animationComponentFor(*this, e)) {
        anim->rootMotion = factor;
        anim->dirty = true;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

auto ScriptContext::animationClipNames(const Entity e) const -> std::vector<std::string> {
    std::vector<std::string> names;
    const blutmond::scene::InstanceHandle handle = firstInstanceHandle(*this, e);
    const blutmond::Scene& scene = runtime_.scene();
    const uint32_t count = scene.instanceClipCount(handle);
    names.reserve(count);
    for (uint32_t clip = 0; clip < count; ++clip) {
        names.push_back(scene.instanceClipName(handle, clip));
    }
    return names;
}

auto ScriptContext::animationClip(const Entity e) const -> std::string {
    if (const auto state = blutmondAnimationState(*this, e); state.has_value() && state->hasClip) {
        return runtime_.scene().instanceClipName(firstInstanceHandle(*this, e), state->clip);
    }
    if (const auto* anim = world_.tryGet<AnimationComponent>(e)) {
        return anim->clip;
    }
    return {};
}

auto ScriptContext::animationTime(const Entity e) const -> float {
    const auto state = blutmondAnimationState(*this, e);
    return state.has_value() ? state->time : 0.0F;
}

auto ScriptContext::animationDuration(const Entity e) const -> float {
    const auto state = blutmondAnimationState(*this, e);
    return state.has_value() ? state->duration : 0.0F;
}

auto ScriptContext::animationNormalizedTime(const Entity e) const -> float {
    const auto state = blutmondAnimationState(*this, e);
    return state.has_value() ? state->normalizedTime : 0.0F;
}

auto ScriptContext::animationPlaying(const Entity e) const -> bool {
    const auto state = blutmondAnimationState(*this, e);
    return state.has_value() && state->playing;
}

auto ScriptContext::animationFinished(const Entity e) const -> bool {
    const auto state = blutmondAnimationState(*this, e);
    return state.has_value() && state->finished;
}

auto ScriptContext::animationRootMotionOffset(const Entity e) const -> glm::vec3 {
    return runtime_.scene().instanceRootMotionOffset(firstInstanceHandle(*this, e));
}

void ScriptContext::setPointLight(const Entity e, const glm::vec3& color, const float intensity, const float radius) {
    if (auto* lp = world_.tryGet<PointLightComponent>(e)) {
        lp->color = color;
        lp->intensity = intensity;
        lp->radius = radius;
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
}

auto ScriptContext::environment() const -> const SceneEnvironment& {
    return runtime_.environment();
}

void ScriptContext::setEnvironment(const SceneEnvironment& env) {
    runtime_.environment() = env;
    runtime_.syncEnvironment();
}

void ScriptContext::addImpulse(const Entity e, const glm::vec3& impulse) {
    physics_.addImpulse(e, impulse);
}

void ScriptContext::addImpulseAtPosition(const Entity e, const glm::vec3& impulse, const glm::vec3& worldPoint) {
    physics_.addImpulseAtPosition(e, impulse, worldPoint);
}

void ScriptContext::addForce(const Entity e, const glm::vec3& force) {
    physics_.addForce(e, force);
}

void ScriptContext::addTorque(const Entity e, const glm::vec3& torque) {
    physics_.addTorque(e, torque);
}

void ScriptContext::setLinearVelocity(const Entity e, const glm::vec3& velocity) {
    physics_.setLinearVelocity(e, velocity);
}

auto ScriptContext::linearVelocity(const Entity e) const -> glm::vec3 {
    return physics_.getLinearVelocity(e);
}

void ScriptContext::setAngularVelocity(const Entity e, const glm::vec3& angularVel) {
    physics_.setAngularVelocity(e, angularVel);
}

auto ScriptContext::angularVelocity(const Entity e) const -> glm::vec3 {
    return physics_.getAngularVelocity(e);
}

void ScriptContext::setGravityFactor(const Entity e, const float factor) {
    physics_.setGravityFactor(e, factor);
}

void ScriptContext::setBodyActive(const Entity e, const bool active) {
    physics_.setBodyActive(e, active);
}

void ScriptContext::teleportBody(const Entity e, const glm::vec3& pos, const glm::vec3& rotDeg) {
    if (auto* xf = world_.tryGet<TransformComponent>(e)) {
        xf->position = pos;
        xf->rotationDeg = rotDeg;
        xf->worldMatrix = xf->localMatrix();
        world_.emplaceOrReplace<DirtyTransformTag>(e);
    }
    physics_.setBodyPose(e, pos, rotDeg);
}

void ScriptContext::moveKinematic(const Entity e, const glm::vec3& pos, const glm::vec3& rotDeg, const float dt) {
    if (auto* xf = world_.tryGet<TransformComponent>(e)) {
        xf->position = pos;
        xf->rotationDeg = rotDeg;
    }
    physics_.moveKinematic(e, pos, rotDeg, dt);
}

auto ScriptContext::raycast(const glm::vec3& origin, const glm::vec3& direction, const float maxDistance,
                            const Entity ignore) const -> RaycastHit {
    return physics_.raycast(origin, direction, maxDistance, ignore);
}

auto ScriptContext::sphereCast(const glm::vec3& origin, const float radius, const glm::vec3& direction,
                               const float maxDistance, const Entity ignore) const -> RaycastHit {
    return physics_.sphereCast(origin, radius, direction, maxDistance, ignore);
}

auto ScriptContext::overlapSphere(const glm::vec3& center, const float radius,
                                  const Entity ignore) const -> std::vector<Entity> {
    return physics_.overlapSphere(center, radius, ignore);
}

auto ScriptContext::cameraPosition() const -> glm::vec3 {
    return camera_.position;
}

auto ScriptContext::cameraForward() const -> glm::vec3 {
    return camera_.forward();
}

auto ScriptContext::cameraRight() const -> glm::vec3 {
    return glm::normalize(glm::cross(camera_.forward(), glm::vec3{0.0F, 1.0F, 0.0F}));
}

auto ScriptContext::cameraYawDeg() const -> float {
    return glm::degrees(camera_.yaw);
}

auto ScriptContext::cameraPitchDeg() const -> float {
    return glm::degrees(camera_.pitch);
}

auto ScriptContext::cameraFovDeg() const -> float {
    return glm::degrees(camera_.fovY);
}

auto ScriptContext::activeCamera() const -> Entity {
    Entity found = Entity::null();
    world_.each<CameraComponent>([&](const Entity e, const CameraComponent& cam) {
        if (found.isNull() && cam.active) {
            found = e;
        }
    });
    return found;
}

void ScriptContext::setActiveCamera(const Entity cameraEntity) {
    runtime_.setActiveCamera(cameraEntity);
}

void ScriptContext::setCameraPose(const glm::vec3& pos, const float yawDeg, const float pitchDeg) {
    camera_.position = pos;
    camera_.yaw = glm::radians(yawDeg);
    camera_.pitch = glm::radians(pitchDeg);
    const Entity camEnt = activeCamera();
    if (!camEnt.isNull()) {
        if (auto* xf = world_.tryGet<TransformComponent>(camEnt)) {
            xf->position = pos;
            xf->rotationDeg = {pitchDeg, yawDeg, 0.0F};
        }
    }
}

void ScriptContext::setCameraFovDeg(const float fovDeg) {
    camera_.fovY = glm::radians(fovDeg);
    const Entity camEnt = activeCamera();
    if (!camEnt.isNull()) {
        if (auto* cam = world_.tryGet<CameraComponent>(camEnt)) {
            cam->fovDeg = fovDeg;
        }
    }
}

auto ScriptContext::viewportExtent() const -> glm::uvec2 {
    return runtime_.viewportExtent();
}

auto ScriptContext::aspectRatio() const -> float {
    const glm::uvec2 ext = viewportExtent();
    if (ext.y == 0U) {
        return 16.0F / 9.0F;
    }
    return static_cast<float>(ext.x) / static_cast<float>(ext.y);
}

auto ScriptContext::screenPointToRay(const glm::vec2& screenPx, glm::vec3& outOrigin,
                                     glm::vec3& outDir) const -> bool {
    return runtime_.screenPointToRay(screenPx, outOrigin, outDir);
}

auto ScriptContext::worldToScreen(const glm::vec3& worldPos, glm::vec2& outPx) const -> bool {
    return runtime_.worldToScreen(worldPos, outPx);
}

auto ScriptContext::elapsedTime() const -> float {
    return runtime_.elapsedTime();
}

auto ScriptContext::fixedDeltaTime() const -> float {
    return PhysicsWorld::kFixedStep;
}

auto ScriptContext::frameCount() const -> uint64_t {
    return runtime_.frameCount();
}

void ScriptContext::saveStateBytes(const std::string_view key, std::vector<uint8_t> data) {
    runtime_.savePersistentBytes(key, std::move(data));
}

auto ScriptContext::loadStateBytes(const std::string_view key) const -> const std::vector<uint8_t>* {
    return runtime_.loadPersistentBytes(key);
}

auto ScriptRegistry::global() -> ScriptRegistry& {
    static ScriptRegistry instance;
    return instance;
}

void ScriptRegistry::registerFactory(std::string name, Factory factory) {
    factories_[std::move(name)] = std::move(factory);
}

void ScriptRegistry::unregisterScript(const std::string_view name) {
    factories_.erase(std::string(name));
}

auto ScriptRegistry::create(const std::string_view name) const -> std::shared_ptr<Script> {
    const auto it = factories_.find(std::string(name));
    if (it == factories_.end()) {
        return nullptr;
    }
    return it->second();
}

auto ScriptRegistry::registeredNames() const -> std::vector<std::string> {
    std::vector<std::string> out;
    out.reserve(factories_.size());
    for (const auto& [name, factory] : factories_) {
        (void)factory;
        out.push_back(name);
    }
    std::ranges::sort(out);
    return out;
}

}  // namespace onora
