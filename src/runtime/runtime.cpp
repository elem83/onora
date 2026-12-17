#include "runtime/runtime.hpp"

#include <cmath>
#include <cstdlib>

#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <glm/glm.hpp>
#include <memory>
#include <print>
#include <unordered_map>
#include <vector>

namespace onora {

namespace {

[[noreturn]] void panic(const std::string_view msg) {
    std::println(stderr, "onora panic: {}", msg);
    std::abort();
}

auto isJsonScenePath(const std::filesystem::path& path) -> bool {
    return path.extension() == ".json";
}

auto spawnFromSubScene(blutmond::Scene& scene, const InstanceSource& colSource, const Runtime::SubSceneNodeRange range,
                       const glm::mat4& worldMat, const bool visible, const bool castShadows)
    -> std::vector<SpawnedInstance> {
    std::vector<SpawnedInstance> instances;
    instances.reserve(range.entityCount);
    for (uint32_t k = 0; k < range.entityCount; ++k) {
        const size_t idx = range.entityOffset + k;
        const uint32_t group = colSource.entityGroups[idx];
        const glm::mat4 localWorld = colSource.entityWorld[idx];
        const auto handle = scene.spawn(scene.meshHandle(group), std::nullopt, worldMat * localWorld, true);
        scene.setVisible(handle, visible);
        scene.setCastShadows(handle, castShadows);
        instances.push_back({.handle = handle, .localWorld = localWorld});
    }
    return instances;
}

void applyAnimation(blutmond::Scene& scene, AnimationComponent& comp, const MeshComponent& mesh) {
    if (!comp.dirty && comp.seekTime < 0.0F) {
        return;
    }
    for (const SpawnedInstance& inst : mesh.instances) {
        const blutmond::scene::InstanceHandle handle = inst.handle;
        if (comp.state == AnimationState::Stopped) {
            scene.stopAnimation(handle);
            continue;
        }
        const int32_t clipIndex = scene.instanceClipIndex(handle, comp.clip);
        if (clipIndex < 0) {
            continue;
        }
        const auto state = scene.instanceAnimationState(handle);
        const bool needsPlay =
            !state.has_value() || !state->hasClip || state->clip != static_cast<uint32_t>(clipIndex);
        if (needsPlay) {
            scene.playAnimation(handle, comp.clip, toBlutmondMode(comp.mode), comp.speed);
            if (comp.state == AnimationState::Paused) {
                scene.pauseAnimation(handle);
            }
        } else {
            scene.setAnimationSpeed(handle, comp.speed);
            if (comp.state == AnimationState::Playing && !state->playing) {
                scene.resumeAnimation(handle);
            } else if (comp.state == AnimationState::Paused && state->playing) {
                scene.pauseAnimation(handle);
            }
        }
        if (!comp.blendClip.empty()) {
            scene.setAnimationBlend(handle, comp.blendClip, comp.blendWeight);
        }
        scene.setAnimationRootMotion(handle, comp.rootMotion);
        if (comp.seekTime >= 0.0F) {
            scene.seekAnimation(handle, comp.seekTime);
        }
    }
    comp.seekTime = -1.0F;
    comp.dirty = false;
}

}  // namespace

Runtime::AdoptedState::AdoptedState(const blutmond::ContextConfig& cfg)
    : ctx(blutmond::createContext(cfg, nullptr)), upload(ctx), bindless(ctx, upload) {}

Runtime::Runtime(const RuntimeConfig& config) : textures_(config.textures) {
    settings_ = std::make_unique<blutmond::Settings>(blutmond::defaultSettings());
    settings_->maxTextureSize = config.textures.maxSize;
    settings_->taa = config.taa;

    if (config.adoptedContext.has_value()) {
        adopted_ = std::make_unique<AdoptedState>(*config.adoptedContext);
        ctx_ = &adopted_->ctx;
        upload_ = &adopted_->upload;
        bindless_ = &adopted_->bindless;

        settings_->headless = true;
        settings_->size = std::array<uint32_t, 2>{config.extent.width, config.extent.height};
        extent_ = config.extent;

        scene_ = std::make_unique<blutmond::Scene>(*ctx_, *bindless_, *upload_);
        view_ = std::make_unique<blutmond::View>(*ctx_, *bindless_, *upload_, *settings_, config.extent);
        viewResources_ = std::make_unique<blutmond::ViewResources>(*view_);

        const blutmond::RendererEnv env{
            .context = ctx_,
            .bindless = bindless_,
            .upload = upload_,
            .window = nullptr,
            .swapchainImages = 2,
            .registerScreen = &blutmond::ViewResources::addScreen,
            .user = viewResources_.get(),
        };
        renderer_ = std::make_unique<blutmond::Renderer>(env, *view_, *settings_);
        renderer_->registerScreenResources(*view_);
    } else {
        settings_->headless = config.headless;
        settings_->validationStrict = config.validationLayers;
        settings_->size = std::array<uint32_t, 2>{config.extent.width, config.extent.height};

        device_ = std::make_unique<blutmond::Device>(*settings_);
        if (device_->window() != nullptr) {
            glfwSetWindowTitle(device_->window(), config.title.c_str());
            glfwSetInputMode(device_->window(), GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        }

        ctx_ = &device_->context();
        upload_ = &device_->upload();
        bindless_ = &device_->bindless();

        const gfx::Extent2D initialExtent = device_->hasSwapchain() ? device_->swapchain().extent() : device_->extent();
        extent_ = initialExtent;
        scene_ = std::make_unique<blutmond::Scene>(*ctx_, *bindless_, *upload_);
        view_ = std::make_unique<blutmond::View>(*ctx_, *bindless_, *upload_, *settings_, initialExtent);
        renderer_ = std::make_unique<blutmond::Renderer>(blutmond::envFor(*device_), *view_, *settings_);
        renderer_->setOverlayVisible(false);
        blutmond::registerView(*device_, *renderer_, *view_);
    }

    if (!config.initialScene.empty()) {
        if (!loadScene(config.initialScene)) {
            panic("failed to load initial scene");
        }
    }
}

Runtime::~Runtime() {
    stopScripts();
    unloadGameModule();
    physics_.clear();
    world_.clear();
    if (ctx_ != nullptr && *ctx_) {
        gfx::waitIdle(*ctx_);
    }
    if (bindless_ != nullptr) {
        for (const blutmond::LoadedTexture2D& texture : shaderTextures_) {
            bindless_->remove(texture.slot);
        }
    }
    shaderTextures_.clear();
    renderer_.reset();
    viewResources_.reset();
    view_.reset();
    scene_.reset();
    settings_.reset();
    adopted_.reset();
    device_.reset();
}

auto Runtime::textureLoadSettings() const -> blutmond::SceneLoadSettings {
    blutmond::SceneLoadSettings load;
    load.maxTextureSize = textures_.maxSize;
    load.compressTextures = textures_.compressed;
    load.textureCacheDir = textures_.cacheDir;
    load.allowTextureEncode = textures_.allowRuntimeEncode;
    return load;
}

void Runtime::applyTextureConfig(const TextureConfig& config) {
    textures_ = config;
}

auto Runtime::taaEnabled() const -> bool {
    return settings_ != nullptr && settings_->taa;
}

void Runtime::setTaaEnabled(const bool enabled) {
    if (settings_ == nullptr || settings_->taa == enabled) {
        return;
    }
    settings_->taa = enabled;
    if (view_) {
        view_->resetHistory();
    }
    if (renderer_) {
        renderer_->configureScene(*scene_, *settings_, view_->extent());
        view_->shaders().setCsmShadow(scene_->csm());
    }
}

void Runtime::applyShaders() {
    if (!view_) {
        return;
    }
    const auto recordMtimes = [&]() {
        auto record = [&](const std::string& path) {
            if (path.empty()) {
                return;
            }
            std::error_code ec;
            const auto time = std::filesystem::last_write_time(path, ec);
            if (!ec) {
                shaderMtimes_[path] = time;
            }
        };
        record(shaderConfig_.vertex);
        record(shaderConfig_.material);
        for (const SceneShaderPost& post : shaderConfig_.posts) {
            record(post.path);
        }
    };
    recordMtimes();
    auto validate = [&](const std::string& path) -> bool {
        if (path.empty()) {
            return true;
        }
        auto result = blutmond::ShaderSystem::validateFile(path);
        if (!result) {
            std::println(stderr, "onora shader: {}: {}", path, result.error());
            return false;
        }
        return true;
    };
    if (!validate(shaderConfig_.vertex) || !validate(shaderConfig_.material)) {
        return;
    }
    for (const SceneShaderPost& post : shaderConfig_.posts) {
        if (!validate(post.path)) {
            return;
        }
    }
    if (!shaderTextures_.empty()) {
        gfx::waitIdle(*ctx_);
        for (const blutmond::LoadedTexture2D& texture : shaderTextures_) {
            bindless_->remove(texture.slot);
        }
        shaderTextures_.clear();
    }
    blutmond::ShaderSystem& shaders = view_->shaders();
    auto bindTextures = [&](blutmond::ShaderEffect* effect, const std::vector<SceneShaderTexture>& textures) {
        if (effect == nullptr) {
            return;
        }
        for (const SceneShaderTexture& binding : textures) {
            auto loaded = blutmond::loadTexture2D(*ctx_, *bindless_, *upload_, binding.path);
            if (!loaded) {
                std::println(stderr, "onora shader texture: {}: {}", binding.path, loaded.error());
                continue;
            }
            if (!effect->setTexture(binding.uniform, loaded->slot)) {
                std::println(stderr, "onora shader texture: no sampler uniform '{}'", binding.uniform);
            }
            shaderTextures_.push_back(std::move(*loaded));
        }
    };
    if (shaderConfig_.vertex.empty()) {
        if (shaders.vertexEffect() != nullptr) {
            shaders.clearVertexShader();
        }
    } else if (auto r = shaders.setVertexShader(shaderConfig_.vertex); !r) {
        std::println(stderr, "onora shader: {}: {}", shaderConfig_.vertex, r.error());
    } else {
        for (const SceneShaderParam& param : shaderConfig_.vertexParams) {
            if (!(*r)->setParam(param.name, param.values.data(), param.values.size())) {
                std::println(stderr, "onora shader: '{}' has no parameter '{}'", shaderConfig_.vertex, param.name);
            }
        }
        bindTextures(*r, shaderConfig_.vertexTextures);
    }
    if (shaderConfig_.material.empty()) {
        if (shaders.materialEffect() != nullptr) {
            shaders.clearMaterialShader();
        }
    } else if (auto r = shaders.setMaterialShader(shaderConfig_.material); !r) {
        std::println(stderr, "onora shader: {}: {}", shaderConfig_.material, r.error());
    } else {
        for (const SceneShaderParam& param : shaderConfig_.materialParams) {
            if (!(*r)->setParam(param.name, param.values.data(), param.values.size())) {
                std::println(stderr, "onora shader: '{}' has no parameter '{}'", shaderConfig_.material, param.name);
            }
        }
        bindTextures(*r, shaderConfig_.materialTextures);
    }
    shaders.clearPostShaders();
    for (const SceneShaderPost& post : shaderConfig_.posts) {
        auto r = shaders.addPostShader(post.path, post.name);
        if (!r) {
            std::println(stderr, "onora shader: {}: {}", post.path, r.error());
            continue;
        }
        for (const SceneShaderParam& param : post.params) {
            if (!(*r)->setParam(param.name, param.values.data(), param.values.size())) {
                std::println(stderr, "onora shader: '{}' has no parameter '{}'", post.path, param.name);
            }
        }
        bindTextures(*r, post.textures);
    }
    view_->resetHistory();
}

void Runtime::pollShaders() {
    if (!view_) {
        return;
    }
    bool changed = false;
    auto check = [&](const std::string& path) {
        if (path.empty()) {
            return;
        }
        std::error_code ec;
        const auto time = std::filesystem::last_write_time(path, ec);
        if (ec) {
            return;
        }
        const auto it = shaderMtimes_.find(path);
        if (it == shaderMtimes_.end() || it->second != time) {
            changed = true;
        }
    };
    check(shaderConfig_.vertex);
    check(shaderConfig_.material);
    for (const SceneShaderPost& post : shaderConfig_.posts) {
        check(post.path);
    }
    if (changed) {
        applyShaders();
    }
}

auto Runtime::createEntityFromDesc(const SceneEntity& desc, std::vector<SpawnedInstance> instances) -> Entity {
    const Entity e = world_.create();
    world_.emplace<NameComponent>(e, NameComponent{.name = desc.name});
    auto& xf = world_.emplace<TransformComponent>(e, TransformComponent{
                                                         .position = desc.position,
                                                         .rotationDeg = desc.rotationDeg,
                                                         .scale = desc.scale,
                                                     });
    xf.worldMatrix = xf.localMatrix();

    if (!desc.asset.empty() || !instances.empty()) {
        world_.emplace<MeshComponent>(e, MeshComponent{
                                             .asset = desc.asset,
                                             .visible = desc.visible,
                                             .castShadows = desc.castShadows,
                                             .instances = std::move(instances),
                                         });
    }

    if (desc.hasBakedMesh) {
        world_.emplace<BakedMeshComponent>(e, BakedMeshComponent{
                                                  .asset = desc.bakedAsset,
                                                  .visible = desc.bakedVisible,
                                                  .sourceTriangles = desc.bakedSourceTriangles,
                                                  .bakedTriangles = desc.bakedTriangles,
                                              });
    }

    if (desc.hasAnimation) {
        world_.emplaceOrReplace<DirtyTransformTag>(e);
        world_.emplace<AnimationComponent>(e, AnimationComponent{
                                                  .clip = desc.animClip,
                                                  .mode = desc.animMode,
                                                  .speed = desc.animSpeed,
                                                  .blendClip = desc.animBlendClip,
                                                  .blendWeight = desc.animBlendWeight,
                                                  .rootMotion = desc.animRootMotion,
                                                  .state = desc.animState,
                                              });
    }

    if (desc.motion != BodyMotion::None) {
        world_.emplace<RigidBodyComponent>(e, RigidBodyComponent{
                                                  .motion = desc.motion,
                                                  .mass = desc.mass,
                                                  .restitution = desc.restitution,
                                                  .friction = desc.friction,
                                                  .lockRotationX = desc.lockRotationX,
                                                  .lockRotationY = desc.lockRotationY,
                                                  .lockRotationZ = desc.lockRotationZ,
                                              });
        world_.emplace<ColliderComponent>(e, ColliderComponent{
                                                 .shape = desc.colliderShape,
                                                 .halfExtents = desc.colliderHalfExtents,
                                                 .radius = desc.colliderRadius,
                                                 .halfHeight = desc.colliderHalfHeight,
                                                 .offset = desc.colliderOffset,
                                                 .isTrigger = desc.isTrigger,
                                             });
    }

    if (!desc.scripts.empty()) {
        ScriptComponent sc;
        sc.slots.reserve(desc.scripts.size());
        for (const std::string& typeName : desc.scripts) {
            sc.slots.push_back(
                ScriptSlot{.typeName = typeName, .enabled = true, .started = false, .instance = nullptr});
        }
        world_.emplace<ScriptComponent>(e, std::move(sc));
    }

    return e;
}

auto Runtime::loadGameModule(const std::filesystem::path& path) -> bool {
    if (path.empty()) {
        return false;
    }
    if (gameModule_.isLoaded() && gameModule_.path() == path) {
        return true;
    }
    stopScripts();
    if (gameModule_.load(path, ScriptRegistry::global())) {
        gameModulePath_ = path.string();
        return true;
    }
    return false;
}

auto Runtime::reloadGameModule() -> bool {
    if (!gameModule_.isLoaded()) {
        if (!gameModulePath_.empty()) {
            return loadGameModule(gameModulePath_);
        }
        return false;
    }
    stopScripts();
    return gameModule_.reload(ScriptRegistry::global());
}

void Runtime::unloadGameModule() {
    stopScripts();
    gameModule_.unload(ScriptRegistry::global());
}

auto Runtime::loadScene(const std::filesystem::path& path) -> bool {
    if (!std::filesystem::exists(path)) {
        std::println(stderr, "onora: scene file not found: {}", path.string());
        return false;
    }
    stopScripts();
    physics_.clear();
    physicsActive_ = false;
    pendingDestroyEntities_.clear();
    commands_.clear();
    world_.clear();
    loadedSubScenes_.clear();
    elapsedTime_ = 0.0F;
    frameCount_ = 0;
    persistentState_.clear();
    return isJsonScenePath(path) ? loadStructuredScene(path) : loadRawGltfScene(path);
}

auto Runtime::applySceneData(const SceneData& data, const bool forceReloadGpu) -> bool {
    stopScripts();
    stopPhysics();
    pendingDestroyEntities_.clear();
    commands_.clear();

    bool needsGpuReload = forceReloadGpu;
    if (!needsGpuReload) {
        for (const SceneEntity& ent : data.entities) {
            if (!ent.asset.empty() && !loadedSubScenes_.contains(ent.asset)) {
                needsGpuReload = true;
                break;
            }
        }
    }

    if (needsGpuReload) {
        std::vector<std::string> uniqueAssets;
        std::unordered_map<std::string, size_t> assetToSubscene;
        for (const SceneEntity& ent : data.entities) {
            if (ent.asset.empty()) {
                continue;
            }
            if (!std::filesystem::exists(ent.asset)) {
                std::println(stderr, "onora: entity '{}' asset not found: {}", ent.name, ent.asset);
                return false;
            }
            if (!assetToSubscene.contains(ent.asset)) {
                assetToSubscene[ent.asset] = uniqueAssets.size();
                uniqueAssets.push_back(ent.asset);
            }
        }

        if (uniqueAssets.empty()) {
            std::println(stderr, "onora: scene '{}' has no mesh entities", data.name);
            return false;
        }

        world_.clear();
        loadedSubScenes_.clear();
        gfx::waitIdle(*ctx_);

        blutmond::SceneLoadSettings load = textureLoadSettings();
        load.scene = uniqueAssets[0];
        load.noRt = !data.shaders.vertex.empty();
        load.spawnLoadedInstances = false;
        for (size_t i = 1; i < uniqueAssets.size(); ++i) {
            load.sceneAdds.push_back(uniqueAssets[i]);
        }
        if (scene_->load(load) == blutmond::LoadResult::Failed) {
            std::println(stderr, "onora: failed to load scene assets for '{}'", data.name);
            return false;
        }

        if (const SceneCollection* col = scene_->collection(); col != nullptr) {
            std::vector<SubSceneNodeRange> ranges;
            uint32_t entityCursor = 0;
            for (size_t i = 0; i < col->sceneCount(); ++i) {
                const uint32_t count = col->getScene(i).scene->counts().entities;
                ranges.push_back({.entityOffset = entityCursor, .entityCount = count});
                entityCursor += count;
            }
            for (const auto& [assetPath, subIdx] : assetToSubscene) {
                if (subIdx < ranges.size()) {
                    loadedSubScenes_.emplace(assetPath, ranges[subIdx]);
                }
            }
        }

        blutmond::applySceneSettings(*settings_, *scene_);
        renderer_->configureScene(*scene_, *settings_, view_->extent());
        view_->shaders().setCsmShadow(scene_->csm());
        view_->resetHistory();
    } else {
        if (const auto* meshPool = world_.tryPool<MeshComponent>()) {
            for (const MeshComponent& mesh : meshPool->data()) {
                for (const SpawnedInstance& inst : mesh.instances) {
                    scene_->despawn(inst.handle);
                }
            }
        }
        if (const auto* lightPool = world_.tryPool<PointLightComponent>()) {
            for (const PointLightComponent& lp : lightPool->data()) {
                scene_->removeLight(lp.handle);
            }
        }
        world_.clear();
    }

    if (const SceneCollection* col = scene_->collection(); col != nullptr) {
        const InstanceSource colSource = col->instanceSource();
        for (const SceneEntity& ent : data.entities) {
            std::vector<SpawnedInstance> spawned;
            if (!ent.asset.empty()) {
                const auto it = loadedSubScenes_.find(ent.asset);
                if (it != loadedSubScenes_.end() && it->second.entityCount > 0) {
                    spawned = spawnFromSubScene(*scene_, colSource, it->second, ent.worldMatrix(), ent.visible,
                                                ent.castShadows);
                }
            }
            (void)createEntityFromDesc(ent, std::move(spawned));
        }
    } else {
        for (const SceneEntity& ent : data.entities) {
            (void)createEntityFromDesc(ent, {});
        }
    }

    for (const SceneLight& light : data.lights) {
        (void)addPointLight(light);
    }

    sceneName_ = data.name;
    gameModulePath_ = data.gameModule;
    environment_ = data.environment;
    shaderConfig_ = data.shaders;

    if (!gameModulePath_.empty()) {
        (void)loadGameModule(gameModulePath_);
    }

    view_->camera().setPose({
        .position = data.camera.position,
        .yaw = glm::radians(data.camera.yawDeg),
        .pitch = glm::radians(data.camera.pitchDeg),
    });
    view_->camera().fovY = glm::radians(data.camera.fovDeg);

    const Entity camEnt = world_.create();
    world_.emplace<NameComponent>(camEnt, NameComponent{.name = "Main Camera"});
    auto& camXf =
        world_.emplace<TransformComponent>(camEnt, TransformComponent{
                                                       .position = data.camera.position,
                                                       .rotationDeg = {data.camera.pitchDeg, data.camera.yawDeg, 0.0F},
                                                   });
    camXf.worldMatrix = camXf.localMatrix();
    world_.emplace<CameraComponent>(camEnt, CameraComponent{.fovDeg = data.camera.fovDeg, .active = true});
    if (!data.camera.scripts.empty()) {
        ScriptComponent sc;
        for (const std::string& typeName : data.camera.scripts) {
            sc.slots.push_back(
                ScriptSlot{.typeName = typeName, .enabled = true, .started = false, .instance = nullptr});
        }
        world_.emplace<ScriptComponent>(camEnt, std::move(sc));
    }

    syncEnvironment();
    applyShaders();
    return true;
}

auto Runtime::loadStructuredScene(const std::filesystem::path& path) -> bool {
    auto parsed = loadSceneFile(path);
    if (!parsed) {
        std::println(stderr, "onora: {}", parsed.error());
        return false;
    }
    if (!applySceneData(*parsed, true)) {
        return false;
    }
    activeScenePath_ = path;
    return true;
}

auto Runtime::loadRawGltfScene(const std::filesystem::path& path) -> bool {
    gfx::waitIdle(*ctx_);
    blutmond::SceneLoadSettings load = textureLoadSettings();
    load.scene = path.string();
    if (scene_->load(load) == blutmond::LoadResult::Failed) {
        std::println(stderr, "onora: failed to load scene: {}", path.string());
        return false;
    }

    loadedSubScenes_.clear();
    sceneName_ = path.stem().string();
    gameModulePath_.clear();
    environment_ = SceneEnvironment{};
    shaderConfig_ = SceneShaders{};
    SceneEntity ent;
    ent.name = path.stem().string();
    ent.asset = path.string();
    std::vector<SpawnedInstance> instances;
    if (const SceneCollection* col = scene_->collection(); col != nullptr) {
        const InstanceSource colSource = col->instanceSource();
        const uint32_t total = static_cast<uint32_t>(colSource.entityWorld.size());
        if (total > 0) {
            loadedSubScenes_.emplace(ent.asset, SubSceneNodeRange{.entityOffset = 0, .entityCount = total});
        }
        for (uint32_t i = 0; i < total; ++i) {
            instances.push_back({
                .handle = blutmond::scene::InstanceHandle{.index = i, .generation = 1},
                .localWorld = colSource.entityWorld[i],
            });
        }
    }
    (void)createEntityFromDesc(ent, std::move(instances));
    activeScenePath_ = path;

    blutmond::applySceneSettings(*settings_, *scene_);
    renderer_->configureScene(*scene_, *settings_, view_->extent());
    view_->shaders().setCsmShadow(scene_->csm());
    view_->resetHistory();
    focusCameraOnScene();
    const auto camPose = view_->camera().pose();
    const Entity camEnt = world_.create();
    world_.emplace<NameComponent>(camEnt, NameComponent{.name = "Main Camera"});
    auto& camXf = world_.emplace<TransformComponent>(
        camEnt, TransformComponent{
                    .position = camPose.position,
                    .rotationDeg = {glm::degrees(camPose.pitch), glm::degrees(camPose.yaw), 0.0F},
                });
    camXf.worldMatrix = camXf.localMatrix();
    world_.emplace<CameraComponent>(camEnt,
                                    CameraComponent{.fovDeg = glm::degrees(view_->camera().fovY), .active = true});
    applyShaders();
    return true;
}

auto Runtime::exportSceneData() const -> SceneData {
    SceneData out;
    out.name = sceneName_;
    out.gameModule = gameModulePath_;
    out.environment = environment_;
    out.shaders = shaderConfig_;
    out.entities.reserve(world_.aliveCount());

    const auto pose = view_->camera().pose();
    out.camera.position = pose.position;
    out.camera.yawDeg = glm::degrees(pose.yaw);
    out.camera.pitchDeg = glm::degrees(pose.pitch);
    out.camera.fovDeg = glm::degrees(view_->camera().fovY);

    if (const auto* xformPool = world_.tryPool<TransformComponent>()) {
        for (const Entity e : xformPool->entities()) {
            const auto* camComp = world_.tryGet<CameraComponent>(e);
            const auto& xf = world_.get<TransformComponent>(e);
            if (camComp != nullptr && !world_.has<MeshComponent>(e)) {
                if (camComp->active) {
                    out.camera.position = xf.position;
                    out.camera.yawDeg = xf.rotationDeg.y;
                    out.camera.pitchDeg = xf.rotationDeg.x;
                    out.camera.fovDeg = camComp->fovDeg;
                    out.camera.scripts.clear();
                    if (const auto* sc = world_.tryGet<ScriptComponent>(e)) {
                        for (const ScriptSlot& slot : sc->slots) {
                            out.camera.scripts.push_back(slot.typeName);
                        }
                    }
                }
                continue;
            }
            const auto* lightComp = world_.tryGet<PointLightComponent>(e);
            const auto* nameComp = world_.tryGet<NameComponent>(e);
            if (lightComp != nullptr && !world_.has<MeshComponent>(e)) {
                SceneLight l;
                l.name = nameComp != nullptr ? nameComp->name : std::string{"Point Light"};
                l.position = xf.position;
                l.color = lightComp->color;
                l.intensity = lightComp->intensity;
                l.radius = lightComp->radius;
                out.lights.push_back(std::move(l));
                continue;
            }

            SceneEntity se;
            se.name = nameComp != nullptr ? nameComp->name : std::string{"Entity"};
            se.position = xf.position;
            se.rotationDeg = xf.rotationDeg;
            se.scale = xf.scale;

            if (const auto* meshComp = world_.tryGet<MeshComponent>(e)) {
                se.asset = meshComp->asset;
                se.visible = meshComp->visible;
                se.castShadows = meshComp->castShadows;
            }
            if (const auto* bakedComp = world_.tryGet<BakedMeshComponent>(e)) {
                se.hasBakedMesh = true;
                se.bakedAsset = bakedComp->asset;
                se.bakedVisible = bakedComp->visible;
                se.bakedSourceTriangles = bakedComp->sourceTriangles;
                se.bakedTriangles = bakedComp->bakedTriangles;
            }
            if (const auto* animComp = world_.tryGet<AnimationComponent>(e)) {
                se.hasAnimation = true;
                se.animClip = animComp->clip;
                se.animMode = animComp->mode;
                se.animSpeed = animComp->speed;
                se.animBlendClip = animComp->blendClip;
                se.animBlendWeight = animComp->blendWeight;
                se.animRootMotion = animComp->rootMotion;
                se.animState = animComp->state;
            }
            if (const auto* rb = world_.tryGet<RigidBodyComponent>(e)) {
                se.motion = rb->motion;
                se.mass = rb->mass;
                se.restitution = rb->restitution;
                se.friction = rb->friction;
                se.lockRotationX = rb->lockRotationX;
                se.lockRotationY = rb->lockRotationY;
                se.lockRotationZ = rb->lockRotationZ;
            }
            if (const auto* col = world_.tryGet<ColliderComponent>(e)) {
                se.colliderShape = col->shape;
                se.colliderHalfExtents = col->halfExtents;
                se.colliderRadius = col->radius;
                se.colliderHalfHeight = col->halfHeight;
                se.colliderOffset = col->offset;
                se.isTrigger = col->isTrigger;
            }
            if (const auto* sc = world_.tryGet<ScriptComponent>(e)) {
                for (const ScriptSlot& slot : sc->slots) {
                    se.scripts.push_back(slot.typeName);
                }
            }
            out.entities.push_back(std::move(se));
        }
    }
    return out;
}

void Runtime::restoreSceneData(const SceneData& data) {
    (void)applySceneData(data, false);
}

auto Runtime::saveScene() -> bool {
    if (activeScenePath_.empty()) {
        return false;
    }
    return saveScene(activeScenePath_);
}

auto Runtime::saveScene(const std::filesystem::path& path) -> bool {
    const SceneData data = exportSceneData();
    if (saveSceneFile(path, data)) {
        activeScenePath_ = path;
        return true;
    }
    return false;
}

void Runtime::syncEntityTransform(const Entity entity) {
    if (!world_.valid(entity)) {
        return;
    }
    auto* xf = world_.tryGet<TransformComponent>(entity);
    if (xf == nullptr) {
        return;
    }
    if (const auto* hier = world_.tryGet<HierarchyComponent>(entity)) {
        if (!hier->parent.isNull() && world_.valid(hier->parent)) {
            if (const auto* parentXf = world_.tryGet<TransformComponent>(hier->parent)) {
                xf->worldMatrix = parentXf->worldMatrix * xf->worldMatrix;
            }
        }
    }
    if (const auto* mesh = world_.tryGet<MeshComponent>(entity)) {
        for (const SpawnedInstance& inst : mesh->instances) {
            scene_->setTransform(inst.handle, xf->worldMatrix * inst.localWorld, false);
        }
    }
    if (world_.has<PointLightComponent>(entity)) {
        syncLight(entity);
    }
    if (const auto* hier = world_.tryGet<HierarchyComponent>(entity)) {
        for (const Entity child : hier->children) {
            syncEntityRecursive(child, xf->worldMatrix, 1U);
        }
    }
}

void Runtime::syncEntityRecursive(const Entity entity, const glm::mat4& parentWorld, const uint32_t depth) {
    if (!world_.valid(entity) || depth >= 32U) {
        return;
    }
    auto* xf = world_.tryGet<TransformComponent>(entity);
    if (xf == nullptr) {
        return;
    }
    xf->worldMatrix = parentWorld * xf->localMatrix();
    if (const auto* mesh = world_.tryGet<MeshComponent>(entity)) {
        for (const SpawnedInstance& inst : mesh->instances) {
            scene_->setTransform(inst.handle, xf->worldMatrix * inst.localWorld, false);
            scene_->setVisible(inst.handle, mesh->visible);
            scene_->setCastShadows(inst.handle, mesh->castShadows);
        }
        if (auto* anim = world_.tryGet<AnimationComponent>(entity)) {
            applyAnimation(*scene_, *anim, *mesh);
        }
    }
    if (world_.has<PointLightComponent>(entity)) {
        syncLight(entity);
    }
    if (const auto* hier = world_.tryGet<HierarchyComponent>(entity)) {
        for (const Entity child : hier->children) {
            syncEntityRecursive(child, xf->worldMatrix, depth + 1U);
        }
    }
}

void Runtime::syncEntity(const Entity entity) {
    if (!world_.valid(entity)) {
        return;
    }
    glm::mat4 parentWorld{1.0F};
    if (const auto* hier = world_.tryGet<HierarchyComponent>(entity)) {
        if (!hier->parent.isNull() && world_.valid(hier->parent)) {
            if (const auto* parentXf = world_.tryGet<TransformComponent>(hier->parent)) {
                parentWorld = parentXf->worldMatrix;
            }
        }
    }
    syncEntityRecursive(entity, parentWorld, 0U);
}

void Runtime::syncLight(const Entity entity) {
    if (!world_.valid(entity)) {
        return;
    }
    const auto* xf = world_.tryGet<TransformComponent>(entity);
    const auto* light = world_.tryGet<PointLightComponent>(entity);
    if (xf == nullptr || light == nullptr) {
        return;
    }
    GpuLight gpu{};
    gpu.position = glm::vec3(xf->worldMatrix[3]);
    gpu.color = light->color;
    gpu.intensity = light->intensity;
    gpu.radius = light->radius;
    gpu.flags = LIGHT_FLAG_WINDOWED;
    scene_->updateLight(light->handle, gpu);
}

void Runtime::syncEnvironment() {
    auto& sun = view_->sun();
    sun.elevation = glm::radians(environment_.sunElevationDeg);
    sun.azimuth = glm::radians(environment_.sunAzimuthDeg);
    sun.color = blutmond::sunColorForElevation(sun.elevation);
    settings_->exposureCompEv = environment_.exposureEv;
    sun.exposure = std::exp2(environment_.exposureEv);
    settings_->bloomStrength = environment_.bloomStrength;
}

void Runtime::syncDirtyTransforms() {
    std::vector<Entity> dirty;
    if (const auto* dirtyPool = world_.tryPool<DirtyTransformTag>()) {
        dirty = dirtyPool->entities();
    }
    for (const Entity e : dirty) {
        syncEntity(e);
        if (world_.has<PointLightComponent>(e)) {
            syncLight(e);
        }
        world_.remove<DirtyTransformTag>(e);
    }
}

void Runtime::syncActiveCamera() {
    bool synced = false;
    world_.each<TransformComponent, CameraComponent>(
        [&](const Entity e, const TransformComponent& xf, const CameraComponent& cam) {
            (void)e;
            if (synced || !cam.active) {
                return;
            }
            synced = true;
            view_->camera().setPose({
                .position = xf.position,
                .yaw = glm::radians(xf.rotationDeg.y),
                .pitch = glm::radians(xf.rotationDeg.x),
            });
            view_->camera().fovY = glm::radians(cam.fovDeg);
        });
}

auto Runtime::spawnEntity(const SceneEntity& entity) -> Entity {
    if (entity.asset.empty()) {
        const Entity created = createEntityFromDesc(entity, {});
        syncEntity(created);
        if (physicsActive_) {
            physics_.addBody(created, world_, scene_.get());
        }
        return created;
    }
    if (!std::filesystem::exists(entity.asset)) {
        return Entity::null();
    }

    const auto it = loadedSubScenes_.find(entity.asset);
    if (it != loadedSubScenes_.end() && it->second.entityCount > 0) {
        if (const SceneCollection* col = scene_->collection(); col != nullptr) {
            const InstanceSource colSource = col->instanceSource();
            std::vector<SpawnedInstance> spawned = spawnFromSubScene(
                *scene_, colSource, it->second, entity.worldMatrix(), entity.visible, entity.castShadows);
            const Entity created = createEntityFromDesc(entity, std::move(spawned));
            syncEntity(created);
            if (physicsActive_) {
                physics_.addBody(created, world_, scene_.get());
            }
            return created;
        }
    }

    const bool wasPhysicsActive = physicsActive_;
    SceneData expanded = exportSceneData();
    expanded.entities.push_back(entity);
    if (!applySceneData(expanded, true)) {
        return Entity::null();
    }
    if (wasPhysicsActive) {
        rebuildPhysics();
    }
    Entity created = Entity::null();
    if (const auto* xfPool = world_.tryPool<TransformComponent>()) {
        const auto& ents = xfPool->entities();
        for (size_t i = ents.size(); i > 0; --i) {
            const Entity candidate = ents[i - 1];
            if (!world_.has<CameraComponent>(candidate) && !world_.has<PointLightComponent>(candidate)) {
                created = candidate;
                break;
            }
        }
    }
    return created;
}

void Runtime::queueDestroyEntity(const Entity entity) {
    if (!world_.valid(entity)) {
        return;
    }
    if (std::find(pendingDestroyEntities_.begin(), pendingDestroyEntities_.end(), entity) ==
        pendingDestroyEntities_.end()) {
        pendingDestroyEntities_.push_back(entity);
    }
}

void Runtime::flushPendingDestroys() {
    if (pendingDestroyEntities_.empty()) {
        return;
    }
    std::vector<Entity> toDestroy = std::move(pendingDestroyEntities_);
    pendingDestroyEntities_.clear();
    for (const Entity e : toDestroy) {
        removeEntity(e);
    }
}

void Runtime::removeEntity(const Entity entity) {
    if (!world_.valid(entity)) {
        return;
    }
    if (auto* sc = world_.tryGet<ScriptComponent>(entity)) {
        ScriptContext ctx(*this, world_, commands_, input_, physics_, view_->camera(), entity);
        for (ScriptSlot& slot : sc->slots) {
            if (slot.instance != nullptr && slot.started) {
                slot.instance->onDestroy(ctx);
            }
        }
    }
    if (auto* hier = world_.tryGet<HierarchyComponent>(entity)) {
        if (!hier->parent.isNull() && world_.valid(hier->parent)) {
            if (auto* parentHier = world_.tryGet<HierarchyComponent>(hier->parent)) {
                auto& ch = parentHier->children;
                ch.erase(std::remove(ch.begin(), ch.end(), entity), ch.end());
            }
        }
        const std::vector<Entity> childrenCopy = hier->children;
        for (const Entity child : childrenCopy) {
            if (auto* childHier = world_.tryGet<HierarchyComponent>(child)) {
                childHier->parent = Entity::null();
            }
        }
    }
    if (physicsActive_) {
        physics_.removeBody(entity);
    }
    if (const auto* mesh = world_.tryGet<MeshComponent>(entity)) {
        for (const SpawnedInstance& inst : mesh->instances) {
            scene_->despawn(inst.handle);
        }
    }
    if (const auto* light = world_.tryGet<PointLightComponent>(entity)) {
        scene_->removeLight(light->handle);
    }
    world_.destroy(entity);
}

auto Runtime::addPointLight(const SceneLight& light) -> Entity {
    GpuLight gpu{};
    gpu.position = light.position;
    gpu.color = light.color;
    gpu.intensity = light.intensity;
    gpu.radius = light.radius;
    gpu.flags = LIGHT_FLAG_WINDOWED;
    const auto handle = scene_->addLight(gpu);

    const Entity e = world_.create();
    world_.emplace<NameComponent>(e, NameComponent{.name = light.name});
    auto& xf = world_.emplace<TransformComponent>(e, TransformComponent{.position = light.position});
    xf.worldMatrix = xf.localMatrix();
    world_.emplace<PointLightComponent>(e, PointLightComponent{
                                               .color = light.color,
                                               .intensity = light.intensity,
                                               .radius = light.radius,
                                               .handle = handle,
                                           });
    return e;
}

void Runtime::removePointLight(const Entity entity) {
    removeEntity(entity);
}

void Runtime::setParent(const Entity child, const Entity parent) {
    if (!world_.valid(child) || child == parent) {
        return;
    }
    if (!parent.isNull()) {
        if (!world_.valid(parent)) {
            return;
        }
        Entity cursor = parent;
        uint32_t guard = 0;
        while (!cursor.isNull() && world_.valid(cursor) && guard++ < 64U) {
            if (cursor == child) {
                return;
            }
            const auto* h = world_.tryGet<HierarchyComponent>(cursor);
            cursor = h != nullptr ? h->parent : Entity::null();
        }
    }

    auto& childHier = world_.emplaceOrReplace<HierarchyComponent>(child, [&] {
        if (const auto* existing = world_.tryGet<HierarchyComponent>(child)) {
            return *existing;
        }
        return HierarchyComponent{};
    }());
    if (!childHier.parent.isNull() && world_.valid(childHier.parent)) {
        if (auto* oldParentHier = world_.tryGet<HierarchyComponent>(childHier.parent)) {
            auto& ch = oldParentHier->children;
            ch.erase(std::remove(ch.begin(), ch.end(), child), ch.end());
        }
    }
    childHier.parent = parent;
    if (!parent.isNull()) {
        auto& parentHier = world_.emplaceOrReplace<HierarchyComponent>(parent, [&] {
            if (const auto* existing = world_.tryGet<HierarchyComponent>(parent)) {
                return *existing;
            }
            return HierarchyComponent{};
        }());
        if (std::find(parentHier.children.begin(), parentHier.children.end(), child) == parentHier.children.end()) {
            parentHier.children.push_back(child);
        }
    }
    syncEntity(child);
}

void Runtime::setActiveCamera(const Entity cameraEntity) {
    if (!world_.valid(cameraEntity) || !world_.has<CameraComponent>(cameraEntity)) {
        return;
    }
    world_.each<CameraComponent>([&](const Entity e, CameraComponent& cam) {
        cam.active = (e == cameraEntity);
    });
    syncActiveCamera();
}

auto Runtime::viewportExtent() const -> glm::uvec2 {
    return {extent_.width, extent_.height};
}

auto Runtime::screenPointToRay(const glm::vec2& screenPx, glm::vec3& outOrigin, glm::vec3& outDir) const -> bool {
    if (extent_.width == 0 || extent_.height == 0 || !view_) {
        return false;
    }
    const float w = static_cast<float>(extent_.width);
    const float h = static_cast<float>(extent_.height);
    const float aspect = w / h;
    const float ndcX = ((2.0F * screenPx.x) / w) - 1.0F;
    const float ndcY = 1.0F - ((2.0F * screenPx.y) / h);

    const blutmond::CameraInfo info = view_->camera().info(aspect);
    glm::mat4 proj = info.proj;
    proj[1][1] = -proj[1][1];
    const glm::mat4 invViewProj = glm::inverse(proj * info.view);
    glm::vec4 nearClip = invViewProj * glm::vec4{ndcX, ndcY, 0.99F, 1.0F};
    glm::vec4 farClip = invViewProj * glm::vec4{ndcX, ndcY, 0.25F, 1.0F};
    if (std::abs(nearClip.w) <= 1e-6F || std::abs(farClip.w) <= 1e-6F) {
        return false;
    }
    nearClip /= nearClip.w;
    farClip /= farClip.w;

    outOrigin = glm::vec3(nearClip);
    const glm::vec3 delta = glm::vec3(farClip) - outOrigin;
    const float lenSq = glm::dot(delta, delta);
    if (lenSq <= 1e-8F) {
        return false;
    }
    outDir = delta / std::sqrt(lenSq);
    return true;
}

auto Runtime::worldToScreen(const glm::vec3& worldPos, glm::vec2& outPx) const -> bool {
    if (extent_.width == 0 || extent_.height == 0 || !view_) {
        return false;
    }
    const float w = static_cast<float>(extent_.width);
    const float h = static_cast<float>(extent_.height);
    const float aspect = w / h;
    const blutmond::CameraInfo info = view_->camera().info(aspect);
    glm::mat4 proj = info.proj;
    proj[1][1] = -proj[1][1];
    const glm::mat4 viewProj = proj * info.view;
    const glm::vec4 clip = viewProj * glm::vec4{worldPos, 1.0F};
    if (clip.w <= 1e-5F) {
        return false;
    }
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    outPx.x = (ndc.x * 0.5F + 0.5F) * w;
    outPx.y = (0.5F - ndc.y * 0.5F) * h;
    return ndc.z >= 0.0F && ndc.z <= 1.0F;
}

void Runtime::savePersistentBytes(const std::string_view key, std::vector<uint8_t> data) {
    persistentState_[std::string{key}] = std::move(data);
}

auto Runtime::loadPersistentBytes(const std::string_view key) const -> const std::vector<uint8_t>* {
    const auto it = persistentState_.find(std::string{key});
    if (it == persistentState_.end()) {
        return nullptr;
    }
    return &it->second;
}

void Runtime::clearPersistentState() {
    persistentState_.clear();
}

void Runtime::rebuildPhysics() {
    physics_.rebuild(world_, scene_.get());
    physicsActive_ = true;
    fixedAccumulator_ = 0.0F;
}

void Runtime::stepSimulation(const float dt, const bool runScripts) {
    elapsedTime_ += dt;
    ++frameCount_;

    constexpr float kFixedStep = PhysicsWorld::kFixedStep;
    fixedAccumulator_ = std::min(fixedAccumulator_ + dt, kFixedStep * 4.0F);

    while (fixedAccumulator_ >= kFixedStep) {
        if (runScripts) {
            runScriptPhase(kFixedStep, 0);
        }
        physics_.stepFixed(kFixedStep);
        if (runScripts) {
            dispatchPhysicsEvents();
        }
        fixedAccumulator_ -= kFixedStep;
    }

    const float alpha = fixedAccumulator_ / kFixedStep;
    const std::vector<Entity>& moved = physics_.syncInterpolated(alpha, world_);
    for (const Entity e : moved) {
        syncEntityTransform(e);
    }

    if (runScripts) {
        runScriptPhase(dt, 1);
        runScriptPhase(dt, 2);
        commands_.flush(world_);
        flushPendingDestroys();
        syncDirtyTransforms();
        syncActiveCamera();
    }
}

void Runtime::stopPhysics() {
    physics_.clear();
    physicsActive_ = false;
    fixedAccumulator_ = 0.0F;
}

void Runtime::dispatchPhysicsEvents() {
    const std::vector<TriggerEvent> triggers = physics_.drainTriggerEvents();
    for (const TriggerEvent& ev : triggers) {
        if (!world_.valid(ev.trigger) || !world_.valid(ev.other)) {
            continue;
        }
        auto* sc = world_.tryGet<ScriptComponent>(ev.trigger);
        if (sc == nullptr) {
            continue;
        }
        ScriptContext ctx(*this, world_, commands_, input_, physics_, view_->camera(), ev.trigger);
        for (ScriptSlot& slot : sc->slots) {
            if (!slot.enabled || slot.instance == nullptr) {
                continue;
            }
            if (ev.entered) {
                slot.instance->onTriggerEnter(ctx, ev.other);
            } else {
                slot.instance->onTriggerExit(ctx, ev.other);
            }
        }
    }

    const std::vector<CollisionEvent> collisions = physics_.drainCollisionEvents();
    for (const CollisionEvent& ev : collisions) {
        auto dispatchTo = [&](const Entity target) {
            if (!world_.valid(target)) {
                return;
            }
            auto* sc = world_.tryGet<ScriptComponent>(target);
            if (sc == nullptr) {
                return;
            }
            ScriptContext ctx(*this, world_, commands_, input_, physics_, view_->camera(), target);
            for (ScriptSlot& slot : sc->slots) {
                if (slot.enabled && slot.instance != nullptr) {
                    slot.instance->onCollisionEnter(ctx, ev);
                }
            }
        };
        dispatchTo(ev.a);
        dispatchTo(ev.b);
    }
}

void Runtime::runScriptPhase(const float dt, const uint8_t phase) {
    const auto* poolPtr = world_.tryPool<ScriptComponent>();
    if (poolPtr == nullptr || poolPtr->size() == 0) {
        return;
    }

    scriptScratch_.assign(poolPtr->entities().begin(), poolPtr->entities().end());
    for (const Entity e : scriptScratch_) {
        if (!world_.valid(e)) {
            continue;
        }
        auto* sc = world_.tryGet<ScriptComponent>(e);
        if (sc == nullptr) {
            continue;
        }
        ScriptContext ctx(*this, world_, commands_, input_, physics_, view_->camera(), e);
        for (ScriptSlot& slot : sc->slots) {
            if (!slot.enabled) {
                continue;
            }
            if (slot.instance == nullptr) {
                slot.instance = ScriptRegistry::global().create(slot.typeName);
                if (slot.instance == nullptr) {
                    continue;
                }
            }
            if (!slot.started) {
                slot.started = true;
                slot.instance->onStart(ctx);
            }
            if (phase == 0) {
                slot.instance->onFixedUpdate(ctx, dt);
            } else if (phase == 1) {
                slot.instance->onUpdate(ctx, dt);
            } else {
                slot.instance->onLateUpdate(ctx, dt);
            }
        }
    }
}

void Runtime::stopScripts() {
    if (const auto* poolPtr = world_.tryPool<ScriptComponent>()) {
        const std::vector<Entity> scriptEntities = poolPtr->entities();
        for (const Entity e : scriptEntities) {
            if (!world_.valid(e)) {
                continue;
            }
            auto* sc = world_.tryGet<ScriptComponent>(e);
            if (sc == nullptr) {
                continue;
            }
            ScriptContext ctx(*this, world_, commands_, input_, physics_, view_->camera(), e);
            for (ScriptSlot& slot : sc->slots) {
                if (slot.instance != nullptr && slot.started) {
                    slot.instance->onDestroy(ctx);
                }
                slot.started = false;
                slot.instance.reset();
            }
        }
    }
    commands_.clear();
}

void Runtime::focusCameraOnScene() {
    const auto& bounds = scene_->bounds();
    if (!bounds.has_value()) {
        view_->camera().setPose({.position = {1.8F, 1.2F, 2.2F}, .yaw = -2.25F, .pitch = -0.36F});
        return;
    }
    const glm::vec3 center = 0.5F * (bounds->min + bounds->max);
    const float radius = std::max(0.5F * glm::length(bounds->max - bounds->min), 0.5F);
    const glm::vec3 pos = center + glm::vec3{radius * 1.6F, radius * 0.9F, radius * 2.0F};
    const glm::vec3 dir = glm::normalize(center - pos);
    const float yaw = std::atan2(dir.z, dir.x);
    const float pitch = std::asin(std::clamp(dir.y, -0.99F, 0.99F));
    view_->camera().setPose({.position = pos, .yaw = yaw, .pitch = pitch});
}

void Runtime::resize(const gfx::Extent2D extent) {
    if (extent.width == 0 || extent.height == 0) {
        return;
    }
    extent_ = extent;
    if (viewResources_) {
        viewResources_->resize(extent);
        scene_->afterResize();
        return;
    }
    if (device_) {
        device_->requestResize(extent);
        if (device_->onResize()) {
            scene_->afterResize();
            view_->afterResize();
        }
    }
}

void Runtime::renderToTarget(gfx::CommandEncoder& cmd, const uint32_t slot, const uint64_t frameIndex,
                             const float dt,
                             const blutmond::RenderTarget& target, const float smoothedFrameMs) {
    view_->setFrameDt(dt);
    renderer_->renderView(*view_, blutmond::FrameContext{
                                      .slot = slot,
                                      .frameIndex = frameIndex,
                                      .dt = dt,
                                      .encoder = &cmd,
                                      .target = target,
                                      .smoothedFrameMs = smoothedFrameMs,
                                  });
}

}  // namespace onora
