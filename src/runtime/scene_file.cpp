#include "runtime/scene_file.hpp"
#include "runtime/materials/serialization.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <print>
#include <simdjson.h>

namespace onora {

namespace {

void readVec3(simdjson::simdjson_result<simdjson::dom::element> res, glm::vec3& out) {
    simdjson::dom::array arr;
    if (res.get(arr) != simdjson::SUCCESS) {
        return;
    }
    size_t i = 0;
    for (simdjson::dom::element v : arr) {
        if (i >= 3) {
            break;
        }
        double d = 0.0;
        if (v.get(d) == simdjson::SUCCESS) {
            out[static_cast<glm::length_t>(i)] = static_cast<float>(d);
        }
        ++i;
    }
}

void readBool3(simdjson::simdjson_result<simdjson::dom::element> res, bool& x, bool& y, bool& z) {
    simdjson::dom::array arr;
    if (res.get(arr) != simdjson::SUCCESS) {
        return;
    }
    size_t i = 0;
    for (simdjson::dom::element v : arr) {
        bool b = false;
        if (v.get(b) == simdjson::SUCCESS) {
            if (i == 0) {
                x = b;
            } else if (i == 1) {
                y = b;
            } else if (i == 2) {
                z = b;
            }
        }
        ++i;
    }
}

auto readFloat(simdjson::simdjson_result<simdjson::dom::element> res, const float fallback) -> float {
    double d = 0.0;
    if (res.get(d) == simdjson::SUCCESS) {
        return static_cast<float>(d);
    }
    return fallback;
}

auto readBool(simdjson::simdjson_result<simdjson::dom::element> res, const bool fallback) -> bool {
    bool b = false;
    if (res.get(b) == simdjson::SUCCESS) {
        return b;
    }
    return fallback;
}

auto readString(simdjson::simdjson_result<simdjson::dom::element> res, std::string fallback) -> std::string {
    std::string_view sv;
    if (res.get(sv) == simdjson::SUCCESS) {
        return std::string{sv};
    }
    return fallback;
}

void readStringList(simdjson::simdjson_result<simdjson::dom::element> arrayRes,
                    simdjson::simdjson_result<simdjson::dom::element> singleRes,
                    std::vector<std::string>& out) {
    if (simdjson::dom::array arr; arrayRes.get(arr) == simdjson::SUCCESS) {
        for (simdjson::dom::element item : arr) {
            std::string_view value;
            if (item.get(value) == simdjson::SUCCESS && !value.empty()) {
                out.emplace_back(value);
            }
        }
    }
    std::string_view value;
    if (singleRes.get(value) == simdjson::SUCCESS && !value.empty()) {
        out.emplace_back(value);
    }
}

auto parseMotion(const std::string_view s) -> BodyMotion {
    if (s == "static") {
        return BodyMotion::Static;
    }
    if (s == "dynamic") {
        return BodyMotion::Dynamic;
    }
    if (s == "kinematic") {
        return BodyMotion::Kinematic;
    }
    return BodyMotion::None;
}

auto parseAnimMode(const std::string_view s) -> AnimationMode {
    if (s == "once") {
        return AnimationMode::Once;
    }
    if (s == "pingpong") {
        return AnimationMode::PingPong;
    }
    return AnimationMode::Loop;
}

auto parseAnimState(const std::string_view s) -> AnimationState {
    if (s == "paused") {
        return AnimationState::Paused;
    }
    if (s == "stopped") {
        return AnimationState::Stopped;
    }
    return AnimationState::Playing;
}

auto animStateName(const AnimationState s) -> std::string_view {
    switch (s) {
        case AnimationState::Paused:
            return "paused";
        case AnimationState::Stopped:
            return "stopped";
        case AnimationState::Playing:
        default:
            return "playing";
    }
}

auto animModeName(const AnimationMode m) -> std::string_view {
    switch (m) {
        case AnimationMode::Once:
            return "once";
        case AnimationMode::PingPong:
            return "pingpong";
        case AnimationMode::Loop:
        default:
            return "loop";
    }
}

auto motionName(const BodyMotion m) -> std::string_view {
    switch (m) {
        case BodyMotion::Static:
            return "static";
        case BodyMotion::Dynamic:
            return "dynamic";
        case BodyMotion::Kinematic:
            return "kinematic";
        case BodyMotion::None:
        default:
            return "none";
    }
}

auto parseShape(const std::string_view s) -> ColliderShape {
    if (s == "sphere") {
        return ColliderShape::Sphere;
    }
    if (s == "capsule") {
        return ColliderShape::Capsule;
    }
    if (s == "cylinder") {
        return ColliderShape::Cylinder;
    }
    if (s == "mesh") {
        return ColliderShape::Mesh;
    }
    return ColliderShape::Box;
}

auto shapeName(const ColliderShape s) -> std::string_view {
    switch (s) {
        case ColliderShape::Sphere:
            return "sphere";
        case ColliderShape::Capsule:
            return "capsule";
        case ColliderShape::Cylinder:
            return "cylinder";
        case ColliderShape::Mesh:
            return "mesh";
        case ColliderShape::Box:
        default:
            return "box";
    }
}

auto escapeJson(std::string_view s) -> std::string;

void readShaderParams(simdjson::simdjson_result<simdjson::dom::element> res,
                      std::vector<SceneShaderParam>& out) {
    simdjson::dom::object params;
    if (res.get(params) != simdjson::SUCCESS) {
        return;
    }
    for (auto [key, value] : params) {
        SceneShaderParam param;
        param.name = std::string{key};
        double d = 0.0;
        if (value.get(d) == simdjson::SUCCESS) {
            param.values.push_back(static_cast<float>(d));
        } else if (simdjson::dom::array arr; value.get(arr) == simdjson::SUCCESS) {
            for (simdjson::dom::element item : arr) {
                if (item.get(d) == simdjson::SUCCESS) {
                    param.values.push_back(static_cast<float>(d));
                }
            }
        }
        out.push_back(std::move(param));
    }
}

void readShaderTextures(simdjson::simdjson_result<simdjson::dom::element> res,
                        std::vector<SceneShaderTexture>& out) {
    simdjson::dom::object textures;
    if (res.get(textures) != simdjson::SUCCESS) {
        return;
    }
    for (auto [key, value] : textures) {
        std::string_view path;
        if (value.get(path) == simdjson::SUCCESS && !path.empty()) {
            out.push_back(SceneShaderTexture{.uniform = std::string{key}, .path = std::string{path}});
        } else if (simdjson::dom::object obj; value.get(obj) == simdjson::SUCCESS) {
            const std::string texPath = readString(obj["path"], "");
            bool srgb = false;
            (void)obj["srgb"].get(srgb);
            if (!texPath.empty()) {
                out.push_back(SceneShaderTexture{
                    .uniform = std::string{key}, .path = texPath, .srgb = srgb});
            }
        }
    }
}

void readShaderFeatures(simdjson::simdjson_result<simdjson::dom::element> res,
                        std::vector<SceneShaderFeature>& out) {
    simdjson::dom::object features;
    if (res.get(features) != simdjson::SUCCESS) {
        return;
    }
    for (auto [key, value] : features) {
        bool enabled = false;
        if (value.get(enabled) == simdjson::SUCCESS) {
            out.push_back(SceneShaderFeature{.name = std::string{key}, .value = enabled});
        }
    }
}

void writeShaderFeatures(std::ostream& out, const std::vector<SceneShaderFeature>& features,
                         std::string_view indent) {
    out << "\"features\": {\n";
    for (size_t i = 0; i < features.size(); ++i) {
        const SceneShaderFeature& feature = features[i];
        out << std::format("{}\"{}\"{}{}", indent, escapeJson(feature.name),
                           feature.value ? ": true" : ": false",
                           i + 1 < features.size() ? ",\n" : "\n");
    }
    out << indent << "}";
}

void writeShaderTextures(std::ostream& out, const std::vector<SceneShaderTexture>& textures,
                         std::string_view indent) {
    for (size_t i = 0; i < textures.size(); ++i) {
        const SceneShaderTexture& texture = textures[i];
        if (texture.srgb) {
            out << std::format("{}\"{}\": {{ \"path\": \"{}\", \"srgb\": true }}{}", indent,
                               escapeJson(texture.uniform), escapeJson(texture.path),
                               i + 1 < textures.size() ? ",\n" : "\n");
        } else {
            out << std::format("{}\"{}\": \"{}\"{}", indent, escapeJson(texture.uniform),
                               escapeJson(texture.path), i + 1 < textures.size() ? ",\n" : "\n");
        }
    }
}

void writeShaderParams(std::ostream& out, const std::vector<SceneShaderParam>& params, std::string_view indent) {
    for (size_t i = 0; i < params.size(); ++i) {
        const SceneShaderParam& param = params[i];
        out << std::format("{}\"{}\": ", indent, escapeJson(param.name));
        if (param.values.size() == 1) {
            out << std::format("{:.6f}", param.values[0]);
        } else {
            out << "[";
            for (size_t v = 0; v < param.values.size(); ++v) {
                if (v > 0) {
                    out << ", ";
                }
                out << std::format("{:.6f}", param.values[v]);
            }
            out << "]";
        }
        out << (i + 1 < params.size() ? ",\n" : "\n");
    }
}

void readMaterialGraph(simdjson::simdjson_result<simdjson::dom::element> res, materials::MaterialGraph& graph) {
    simdjson::dom::object obj;
    if (res.get(obj) != simdjson::SUCCESS) {
        return;
    }
    const std::string json = simdjson::minify(res.value());
    if (auto parsed = materials::parseMaterialGraph(json)) {
        graph = std::move(*parsed);
    }
}

void writeMaterialGraph(std::ostream& out, const materials::MaterialGraph& graph, std::string_view) {
    out << "\"graph\": " << materials::serializeMaterialGraph(graph);
}

auto parseMaterialAsset(simdjson::dom::element m) -> SceneMaterialAsset {
    SceneMaterialAsset asset;
    asset.name = readString(m["name"], "");
    asset.shader = readString(m["shader"], "");
    readShaderParams(m["params"], asset.params);
    readShaderTextures(m["textures"], asset.textures);
    readShaderFeatures(m["features"], asset.features);
    readMaterialGraph(m["graph"], asset.graph);
    return asset;
}

auto parseMaterialInstance(simdjson::dom::element m) -> SceneMaterialInstance {
    SceneMaterialInstance instance;
    instance.name = readString(m["name"], "");
    instance.parent = readString(m["parent"], "");
    readShaderParams(m["params"], instance.params);
    readShaderTextures(m["textures"], instance.textures);
    readShaderFeatures(m["features"], instance.features);
    return instance;
}

auto writeMaterialAsset(std::ostream& out, const SceneMaterialAsset& asset) {
    out << "{\n";
    out << std::format("  \"name\": \"{}\"", escapeJson(asset.name));
    if (!asset.shader.empty() && asset.graph.nodes.empty()) {
        out << ",\n";
        out << std::format("  \"shader\": \"{}\"", escapeJson(asset.shader));
    }
    if (!asset.params.empty()) {
        out << ",\n  \"params\": {\n";
        writeShaderParams(out, asset.params, "    ");
        out << "  }";
    }
    if (!asset.textures.empty()) {
        out << ",\n  \"textures\": {\n";
        writeShaderTextures(out, asset.textures, "    ");
        out << "  }";
    }
    if (!asset.graph.nodes.empty()) {
        out << ",\n  ";
        writeMaterialGraph(out, asset.graph, "  ");
    }
    if (!asset.features.empty()) {
        out << ",\n  ";
        writeShaderFeatures(out, asset.features, "    ");
    }
    out << "\n}\n";
}

auto writeMaterialInstance(std::ostream& out, const SceneMaterialInstance& instance) {
    out << "{\n";
    out << std::format("  \"name\": \"{}\",\n", escapeJson(instance.name));
    out << std::format("  \"parent\": \"{}\"", escapeJson(instance.parent));
    if (!instance.params.empty()) {
        out << ",\n  \"params\": {\n";
        writeShaderParams(out, instance.params, "    ");
        out << "  }";
    }
    if (!instance.textures.empty()) {
        out << ",\n  \"textures\": {\n";
        writeShaderTextures(out, instance.textures, "    ");
        out << "  }";
    }
    if (!instance.features.empty()) {
        out << ",\n  ";
        writeShaderFeatures(out, instance.features, "    ");
    }
    out << "\n}\n";
}

auto escapeJson(const std::string_view s) -> std::string {
    std::string out;
    out.reserve(s.size());
    for (const char ch : s) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

}  // namespace

auto SceneEntity::worldMatrix() const -> glm::mat4 {
    glm::mat4 m{1.0F};
    m = glm::translate(m, position);
    m = glm::rotate(m, glm::radians(rotationDeg.y), glm::vec3{0.0F, 1.0F, 0.0F});
    m = glm::rotate(m, glm::radians(rotationDeg.x), glm::vec3{1.0F, 0.0F, 0.0F});
    m = glm::rotate(m, glm::radians(rotationDeg.z), glm::vec3{0.0F, 0.0F, 1.0F});
    m = glm::scale(m, scale);
    return m;
}

auto loadSceneFile(const std::filesystem::path& path) -> std::expected<SceneData, std::string> {
    simdjson::padded_string json;
    if (const auto err = simdjson::padded_string::load(path.string()).get(json); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("cannot read '{}': {}", path.string(), simdjson::error_message(err)));
    }

    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (const auto err = parser.parse(json).get(root); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("invalid JSON in '{}': {}", path.string(), simdjson::error_message(err)));
    }

    SceneData scene;
    scene.name = readString(root["name"], path.stem().string());
    scene.gameModule = readString(root["module"], "");

    if (simdjson::dom::element cam; root["camera"].get(cam) == simdjson::SUCCESS) {
        readVec3(cam["position"], scene.camera.position);
        scene.camera.yawDeg = readFloat(cam["yawDeg"], scene.camera.yawDeg);
        scene.camera.pitchDeg = readFloat(cam["pitchDeg"], scene.camera.pitchDeg);
        scene.camera.fovDeg = readFloat(cam["fovDeg"], scene.camera.fovDeg);
        if (simdjson::dom::array scriptsArr; cam["scripts"].get(scriptsArr) == simdjson::SUCCESS) {
            for (simdjson::dom::element s : scriptsArr) {
                std::string_view sName;
                if (s.get(sName) == simdjson::SUCCESS && !sName.empty()) {
                    scene.camera.scripts.emplace_back(sName);
                }
            }
        }
    }

    if (simdjson::dom::element env; root["environment"].get(env) == simdjson::SUCCESS) {
        scene.environment.sunElevationDeg = readFloat(env["sunElevationDeg"], scene.environment.sunElevationDeg);
        scene.environment.sunAzimuthDeg = readFloat(env["sunAzimuthDeg"], scene.environment.sunAzimuthDeg);
        scene.environment.sunIntensity = readFloat(env["sunIntensity"], scene.environment.sunIntensity);
        scene.environment.ambient = readFloat(env["ambient"], scene.environment.ambient);
        scene.environment.exposureEv = readFloat(env["exposureEv"], scene.environment.exposureEv);
        scene.environment.bloomStrength = readFloat(env["bloomStrength"], scene.environment.bloomStrength);
    }

    if (simdjson::dom::element sh; root["shaders"].get(sh) == simdjson::SUCCESS) {
        scene.shaders.vertex = readString(sh["vertex"], "");
        scene.shaders.material = readString(sh["material"], "");
        readShaderParams(sh["vertexParams"], scene.shaders.vertexParams);
        readShaderParams(sh["materialParams"], scene.shaders.materialParams);
        readShaderTextures(sh["vertexTextures"], scene.shaders.vertexTextures);
        readShaderTextures(sh["materialTextures"], scene.shaders.materialTextures);
        if (simdjson::dom::array postsArr; sh["posts"].get(postsArr) == simdjson::SUCCESS) {
            for (simdjson::dom::element p : postsArr) {
                SceneShaderPost post;
                post.path = readString(p["path"], "");
                post.name = readString(p["name"], "");
                readShaderParams(p["params"], post.params);
                readShaderTextures(p["textures"], post.textures);
                if (!post.path.empty()) {
                    scene.shaders.posts.push_back(std::move(post));
                }
            }
        }
        if (simdjson::dom::array materialsArr; sh["materials"].get(materialsArr) == simdjson::SUCCESS) {
            for (simdjson::dom::element m : materialsArr) {
                SceneMaterialAsset asset = parseMaterialAsset(m);
                if (!asset.name.empty()) {
                    scene.shaders.materials.push_back(std::move(asset));
                }
            }
        }
        if (simdjson::dom::array bindingsArr; sh["materialBindings"].get(bindingsArr) == simdjson::SUCCESS) {
            for (simdjson::dom::element b : bindingsArr) {
                SceneShaderBinding binding;
                binding.shader = readString(b["shader"], "");
                binding.materialAsset = readString(b["materialAsset"], "");
                readStringList(b["entities"], b["entity"], binding.entities);
                readStringList(b["materials"], b["material"], binding.materials);
                readShaderParams(b["params"], binding.params);
                readShaderTextures(b["textures"], binding.textures);
                readShaderFeatures(b["features"], binding.features);
                if (!binding.shader.empty() || !binding.materialAsset.empty() ||
                    !binding.entities.empty() || !binding.materials.empty()) {
                    scene.shaders.bindings.push_back(std::move(binding));
                }
            }
        }
    }

    simdjson::dom::array entitiesArr;
    if (root["entities"].get(entitiesArr) == simdjson::SUCCESS) {
        for (simdjson::dom::element e : entitiesArr) {
            SceneEntity ent;
            ent.name = readString(e["name"], "Entity");
            ent.asset = readString(e["asset"], "");
            readVec3(e["position"], ent.position);
            readVec3(e["rotationDeg"], ent.rotationDeg);
            readVec3(e["scale"], ent.scale);
            ent.visible = readBool(e["visible"], true);
            ent.castShadows = readBool(e["castShadows"], true);
            if (simdjson::dom::element phys; e["physics"].get(phys) == simdjson::SUCCESS) {
                ent.motion = parseMotion(readString(phys["motion"], "none"));
                ent.colliderShape = parseShape(readString(phys["shape"], "box"));
                readVec3(phys["halfExtents"], ent.colliderHalfExtents);
                ent.colliderRadius = readFloat(phys["radius"], ent.colliderRadius);
                ent.colliderHalfHeight = readFloat(phys["halfHeight"], ent.colliderHalfHeight);
                readVec3(phys["offset"], ent.colliderOffset);
                ent.mass = readFloat(phys["mass"], ent.mass);
                ent.restitution = readFloat(phys["restitution"], ent.restitution);
                ent.friction = readFloat(phys["friction"], ent.friction);
                readBool3(phys["lockRotation"], ent.lockRotationX, ent.lockRotationY, ent.lockRotationZ);
                ent.isTrigger = readBool(phys["isTrigger"], false);
            }
            if (simdjson::dom::element baked; e["bakedMesh"].get(baked) == simdjson::SUCCESS) {
                ent.hasBakedMesh = true;
                ent.bakedAsset = readString(baked["asset"], "");
                ent.bakedVisible = readBool(baked["visible"], true);
                ent.bakedSourceTriangles =
                    static_cast<uint32_t>(std::max(readFloat(baked["sourceTriangles"], 0.0F), 0.0F));
                ent.bakedTriangles =
                    static_cast<uint32_t>(std::max(readFloat(baked["bakedTriangles"], 0.0F), 0.0F));
            }
            if (simdjson::dom::element anim; e["animation"].get(anim) == simdjson::SUCCESS) {
                ent.hasAnimation = true;
                ent.animClip = readString(anim["clip"], "");
                ent.animMode = parseAnimMode(readString(anim["mode"], "loop"));
                ent.animSpeed = readFloat(anim["speed"], ent.animSpeed);
                ent.animBlendClip = readString(anim["blendClip"], "");
                ent.animBlendWeight = readFloat(anim["blendWeight"], ent.animBlendWeight);
                ent.animRootMotion = readFloat(anim["rootMotion"], ent.animRootMotion);
                ent.animState = parseAnimState(readString(anim["state"], "playing"));
                if (const bool legacyPlaying = readBool(anim["playing"], true); !legacyPlaying) {
                    ent.animState = AnimationState::Paused;
                }
                if (readBool(anim["stopped"], false)) {
                    ent.animState = AnimationState::Stopped;
                }
            }
            if (simdjson::dom::array scriptsArr; e["scripts"].get(scriptsArr) == simdjson::SUCCESS) {
                for (simdjson::dom::element s : scriptsArr) {
                    std::string_view sName;
                    if (s.get(sName) == simdjson::SUCCESS && !sName.empty()) {
                        ent.scripts.emplace_back(sName);
                    }
                }
            }
            if (!ent.asset.empty() || ent.hasBakedMesh || ent.motion != BodyMotion::None ||
                !ent.scripts.empty()) {
                scene.entities.push_back(std::move(ent));
            }
        }
    }

    simdjson::dom::array lightsArr;
    if (root["lights"].get(lightsArr) == simdjson::SUCCESS) {
        for (simdjson::dom::element l : lightsArr) {
            SceneLight light;
            light.name = readString(l["name"], "Point Light");
            readVec3(l["position"], light.position);
            readVec3(l["color"], light.color);
            light.intensity = readFloat(l["intensity"], light.intensity);
            light.radius = readFloat(l["radius"], light.radius);
            scene.lights.push_back(std::move(light));
        }
    }

    simdjson::dom::array fogArr;
    if (root["fogVolumes"].get(fogArr) == simdjson::SUCCESS) {
        for (simdjson::dom::element fv : fogArr) {
            SceneFogVolume vol;
            vol.name = readString(fv["name"], "Fog Volume");
            readVec3(fv["position"], vol.position);
            readVec3(fv["rotationDeg"], vol.rotationDeg);
            readVec3(fv["scale"], vol.scale);
            readVec3(fv["color"], vol.color);
            vol.density = readFloat(fv["density"], vol.density);
            readVec3(fv["emission"], vol.emission);
            vol.anisotropy = readFloat(fv["anisotropy"], vol.anisotropy);
            vol.edgeFalloff = readFloat(fv["edgeFalloff"], vol.edgeFalloff);
            vol.heightFalloff = readFloat(fv["heightFalloff"], vol.heightFalloff);
            vol.baseHeight = readFloat(fv["baseHeight"], vol.baseHeight);
            vol.noiseStrength = readFloat(fv["noiseStrength"], vol.noiseStrength);
            vol.noiseScale = readFloat(fv["noiseScale"], vol.noiseScale);
            readVec3(fv["noiseSpeed"], vol.noiseSpeed);
            vol.blend = readFloat(fv["blend"], vol.blend);
            const std::string shapeStr = readString(fv["shape"], "box");
            if (shapeStr == "sphere") {
                vol.shape = FogVolumeShape::Sphere;
            } else if (shapeStr == "cylinder") {
                vol.shape = FogVolumeShape::Cylinder;
            } else {
                vol.shape = FogVolumeShape::Box;
            }
            vol.additive = readBool(fv["additive"], vol.additive);
            vol.useHeightFalloff = readBool(fv["useHeightFalloff"], vol.useHeightFalloff);
            vol.useNoise = readBool(fv["useNoise"], vol.useNoise);
            scene.fogVolumes.push_back(std::move(vol));
        }
    }

    return scene;
}

auto saveSceneFile(const std::filesystem::path& path, const SceneData& scene) -> bool {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path);
    if (!out) {
        std::println(stderr, "onora: cannot write scene '{}'", path.string());
        return false;
    }

    out << "{\n";
    out << std::format("  \"name\": \"{}\",\n", escapeJson(scene.name));
    if (!scene.gameModule.empty()) {
        out << std::format("  \"module\": \"{}\",\n", escapeJson(scene.gameModule));
    }
    out << "  \"camera\": {\n";
    out << std::format("    \"position\": [{:.4f}, {:.4f}, {:.4f}],\n", scene.camera.position.x,
                       scene.camera.position.y, scene.camera.position.z);
    out << std::format("    \"yawDeg\": {:.4f},\n", scene.camera.yawDeg);
    out << std::format("    \"pitchDeg\": {:.4f},\n", scene.camera.pitchDeg);
    out << std::format("    \"fovDeg\": {:.4f}{}\n", scene.camera.fovDeg, scene.camera.scripts.empty() ? "" : ",");
    if (!scene.camera.scripts.empty()) {
        out << "    \"scripts\": [";
        for (size_t si = 0; si < scene.camera.scripts.size(); ++si) {
            out << std::format("\"{}\"{}", escapeJson(scene.camera.scripts[si]),
                               si + 1 < scene.camera.scripts.size() ? ", " : "");
        }
        out << "]\n";
    }
    out << "  },\n";
    out << "  \"environment\": {\n";
    out << std::format("    \"sunElevationDeg\": {:.4f},\n", scene.environment.sunElevationDeg);
    out << std::format("    \"sunAzimuthDeg\": {:.4f},\n", scene.environment.sunAzimuthDeg);
    out << std::format("    \"sunIntensity\": {:.4f},\n", scene.environment.sunIntensity);
    out << std::format("    \"ambient\": {:.4f},\n", scene.environment.ambient);
    out << std::format("    \"exposureEv\": {:.4f},\n", scene.environment.exposureEv);
    out << std::format("    \"bloomStrength\": {:.4f}\n", scene.environment.bloomStrength);
    out << "  },\n";

    if (!scene.shaders.empty()) {
        out << "  \"shaders\": {\n";
        bool first = true;
        auto sep = [&]() {
            if (!first) {
                out << ",\n";
            }
            first = false;
        };
        if (!scene.shaders.vertex.empty()) {
            sep();
            out << std::format("    \"vertex\": \"{}\"", escapeJson(scene.shaders.vertex));
        }
        if (!scene.shaders.vertexParams.empty()) {
            sep();
            out << "    \"vertexParams\": {\n";
            writeShaderParams(out, scene.shaders.vertexParams, "      ");
            out << "    }";
        }
        if (!scene.shaders.vertexTextures.empty()) {
            sep();
            out << "    \"vertexTextures\": {\n";
            writeShaderTextures(out, scene.shaders.vertexTextures, "      ");
            out << "    }";
        }
        if (!scene.shaders.material.empty()) {
            sep();
            out << std::format("    \"material\": \"{}\"", escapeJson(scene.shaders.material));
        }
        if (!scene.shaders.materialParams.empty()) {
            sep();
            out << "    \"materialParams\": {\n";
            writeShaderParams(out, scene.shaders.materialParams, "      ");
            out << "    }";
        }
        if (!scene.shaders.materialTextures.empty()) {
            sep();
            out << "    \"materialTextures\": {\n";
            writeShaderTextures(out, scene.shaders.materialTextures, "      ");
            out << "    }";
        }
        if (!scene.shaders.materials.empty()) {
            sep();
            out << "    \"materials\": [\n";
            for (size_t mi = 0; mi < scene.shaders.materials.size(); ++mi) {
                const SceneMaterialAsset& asset = scene.shaders.materials[mi];
                out << "      {\n";
                out << std::format("        \"name\": \"{}\"", escapeJson(asset.name));
                if (!asset.shader.empty()) {
                    out << ",\n";
                    out << std::format("        \"shader\": \"{}\"", escapeJson(asset.shader));
                }
                if (!asset.params.empty()) {
                    out << ",\n        \"params\": {\n";
                    writeShaderParams(out, asset.params, "          ");
                    out << "        }";
                }
                if (!asset.textures.empty()) {
                    out << ",\n        \"textures\": {\n";
                    writeShaderTextures(out, asset.textures, "          ");
                    out << "        }";
                }
                if (!asset.features.empty()) {
                    out << ",\n        ";
                    writeShaderFeatures(out, asset.features, "          ");
                }
                out << (mi + 1 < scene.shaders.materials.size() ? "\n      },\n" : "\n      }\n");
            }
            out << "    ]";
        }
        if (!scene.shaders.posts.empty()) {
            sep();
            out << "    \"posts\": [\n";
            for (size_t pi = 0; pi < scene.shaders.posts.size(); ++pi) {
                const SceneShaderPost& post = scene.shaders.posts[pi];
                out << "      {\n";
                out << std::format("        \"path\": \"{}\",\n", escapeJson(post.path));
                out << std::format("        \"name\": \"{}\"", escapeJson(post.name));
                const bool hasPostExtra = !post.params.empty() || !post.textures.empty();
                if (!post.params.empty()) {
                    out << ",\n        \"params\": {\n";
                    writeShaderParams(out, post.params, "          ");
                    out << "        }";
                }
                if (!post.textures.empty()) {
                    out << (post.params.empty() ? ",\n" : ",\n");
                    out << "        \"textures\": {\n";
                    writeShaderTextures(out, post.textures, "          ");
                    out << "        }";
                }
                out << (hasPostExtra ? "\n" : "\n");
                out << (pi + 1 < scene.shaders.posts.size() ? "      },\n" : "      }\n");
            }
            out << "    ]";
        }
        if (!scene.shaders.bindings.empty()) {
            sep();
            out << "    \"materialBindings\": [\n";
            for (size_t bi = 0; bi < scene.shaders.bindings.size(); ++bi) {
                const SceneShaderBinding& binding = scene.shaders.bindings[bi];
                out << "      {\n";
                bool bFirst = true;
                auto bsep = [&]() {
                    if (!bFirst) {
                        out << ",\n";
                    }
                    bFirst = false;
                };
                if (!binding.shader.empty()) {
                    bsep();
                    out << std::format("        \"shader\": \"{}\"", escapeJson(binding.shader));
                }
                if (!binding.materialAsset.empty()) {
                    bsep();
                    out << std::format("        \"materialAsset\": \"{}\"", escapeJson(binding.materialAsset));
                }
                if (!binding.entities.empty()) {
                    bsep();
                    out << "        \"entities\": [";
                    for (size_t i = 0; i < binding.entities.size(); ++i) {
                        out << std::format("\"{}\"{}", escapeJson(binding.entities[i]),
                                           i + 1 < binding.entities.size() ? ", " : "");
                    }
                    out << "]";
                }
                if (!binding.materials.empty()) {
                    bsep();
                    out << "        \"materials\": [";
                    for (size_t i = 0; i < binding.materials.size(); ++i) {
                        out << std::format("\"{}\"{}", escapeJson(binding.materials[i]),
                                           i + 1 < binding.materials.size() ? ", " : "");
                    }
                    out << "]";
                }
                if (!binding.params.empty()) {
                    bsep();
                    out << "        \"params\": {\n";
                    writeShaderParams(out, binding.params, "          ");
                    out << "        }";
                }
                if (!binding.textures.empty()) {
                    bsep();
                    out << "        \"textures\": {\n";
                    writeShaderTextures(out, binding.textures, "          ");
                    out << "        }";
                }
                if (!binding.features.empty()) {
                    bsep();
                    out << "        ";
                    writeShaderFeatures(out, binding.features, "          ");
                }
                out << (bi + 1 < scene.shaders.bindings.size() ? "\n      },\n" : "\n      }\n");
            }
            out << "    ]";
        }
        out << "\n  },\n";
    }

    out << "  \"entities\": [\n";
    for (size_t i = 0; i < scene.entities.size(); ++i) {
        const SceneEntity& e = scene.entities[i];
        out << "    {\n";
        out << std::format("      \"name\": \"{}\",\n", escapeJson(e.name));
        out << std::format("      \"asset\": \"{}\",\n", escapeJson(e.asset));
        out << std::format("      \"position\": [{:.4f}, {:.4f}, {:.4f}],\n", e.position.x, e.position.y, e.position.z);
        out << std::format("      \"rotationDeg\": [{:.4f}, {:.4f}, {:.4f}],\n", e.rotationDeg.x, e.rotationDeg.y,
                           e.rotationDeg.z);
        out << std::format("      \"scale\": [{:.4f}, {:.4f}, {:.4f}],\n", e.scale.x, e.scale.y, e.scale.z);
        out << std::format("      \"visible\": {},\n", e.visible ? "true" : "false");
        const bool hasPhysics = e.motion != BodyMotion::None;
        const bool hasBakedMesh = e.hasBakedMesh;
        const bool hasAnimation = e.hasAnimation;
        const bool hasScripts = !e.scripts.empty();
        out << std::format("      \"castShadows\": {}{}\n", e.castShadows ? "true" : "false",
                           (hasPhysics || hasBakedMesh || hasAnimation || hasScripts) ? "," : "");
        if (hasPhysics) {
            out << "      \"physics\": {\n";
            out << std::format("        \"motion\": \"{}\",\n", motionName(e.motion));
            out << std::format("        \"shape\": \"{}\",\n", shapeName(e.colliderShape));
            out << std::format("        \"halfExtents\": [{:.4f}, {:.4f}, {:.4f}],\n", e.colliderHalfExtents.x,
                               e.colliderHalfExtents.y, e.colliderHalfExtents.z);
            out << std::format("        \"radius\": {:.4f},\n", e.colliderRadius);
            out << std::format("        \"halfHeight\": {:.4f},\n", e.colliderHalfHeight);
            out << std::format("        \"offset\": [{:.4f}, {:.4f}, {:.4f}],\n", e.colliderOffset.x,
                               e.colliderOffset.y, e.colliderOffset.z);
            out << std::format("        \"mass\": {:.4f},\n", e.mass);
            out << std::format("        \"restitution\": {:.4f},\n", e.restitution);
            out << std::format("        \"friction\": {:.4f},\n", e.friction);
            out << std::format("        \"lockRotation\": [{}, {}, {}],\n", e.lockRotationX ? "true" : "false",
                               e.lockRotationY ? "true" : "false", e.lockRotationZ ? "true" : "false");
            out << std::format("        \"isTrigger\": {}\n", e.isTrigger ? "true" : "false");
            out << (hasBakedMesh || hasAnimation || hasScripts ? "      },\n" : "      }\n");
        }
        if (hasBakedMesh) {
            out << "      \"bakedMesh\": {\n";
            out << std::format("        \"asset\": \"{}\",\n", escapeJson(e.bakedAsset));
            out << std::format("        \"visible\": {},\n", e.bakedVisible ? "true" : "false");
            out << std::format("        \"sourceTriangles\": {},\n", e.bakedSourceTriangles);
            out << std::format("        \"bakedTriangles\": {}\n", e.bakedTriangles);
            out << (hasAnimation || hasScripts ? "      },\n" : "      }\n");
        }
        if (hasAnimation) {
            out << "      \"animation\": {\n";
            out << std::format("        \"clip\": \"{}\",\n", escapeJson(e.animClip));
            out << std::format("        \"mode\": \"{}\",\n", animModeName(e.animMode));
            out << std::format("        \"speed\": {:.4f},\n", e.animSpeed);
            out << std::format("        \"blendClip\": \"{}\",\n", escapeJson(e.animBlendClip));
            out << std::format("        \"blendWeight\": {:.4f},\n", e.animBlendWeight);
            out << std::format("        \"rootMotion\": {:.4f},\n", e.animRootMotion);
            out << std::format("        \"state\": \"{}\"\n", animStateName(e.animState));
            out << (hasScripts ? "      },\n" : "      }\n");
        }
        if (hasScripts) {
            out << "      \"scripts\": [";
            for (size_t si = 0; si < e.scripts.size(); ++si) {
                out << std::format("\"{}\"{}", escapeJson(e.scripts[si]), si + 1 < e.scripts.size() ? ", " : "");
            }
            out << "]\n";
        }
        out << (i + 1 < scene.entities.size() ? "    },\n" : "    }\n");
    }
    out << "  ],\n";

    out << "  \"lights\": [\n";
    for (size_t i = 0; i < scene.lights.size(); ++i) {
        const SceneLight& l = scene.lights[i];
        out << "    {\n";
        out << std::format("      \"name\": \"{}\",\n", escapeJson(l.name));
        out << std::format("      \"position\": [{:.4f}, {:.4f}, {:.4f}],\n", l.position.x, l.position.y, l.position.z);
        out << std::format("      \"color\": [{:.4f}, {:.4f}, {:.4f}],\n", l.color.x, l.color.y, l.color.z);
        out << std::format("      \"intensity\": {:.4f},\n", l.intensity);
        out << std::format("      \"radius\": {:.4f}\n", l.radius);
        out << (i + 1 < scene.lights.size() ? "    },\n" : "    }\n");
    }
    out << "  ],\n";

    out << "  \"fogVolumes\": [\n";
    for (size_t i = 0; i < scene.fogVolumes.size(); ++i) {
        const SceneFogVolume& fv = scene.fogVolumes[i];
        const char* shapeName = fv.shape == FogVolumeShape::Sphere
                                    ? "sphere"
                                    : (fv.shape == FogVolumeShape::Cylinder ? "cylinder" : "box");
        out << "    {\n";
        out << std::format("      \"name\": \"{}\",\n", escapeJson(fv.name));
        out << std::format("      \"position\": [{:.4f}, {:.4f}, {:.4f}],\n", fv.position.x, fv.position.y, fv.position.z);
        out << std::format("      \"rotationDeg\": [{:.4f}, {:.4f}, {:.4f}],\n", fv.rotationDeg.x, fv.rotationDeg.y,
                           fv.rotationDeg.z);
        out << std::format("      \"scale\": [{:.4f}, {:.4f}, {:.4f}],\n", fv.scale.x, fv.scale.y, fv.scale.z);
        out << std::format("      \"color\": [{:.4f}, {:.4f}, {:.4f}],\n", fv.color.x, fv.color.y, fv.color.z);
        out << std::format("      \"density\": {:.4f},\n", fv.density);
        out << std::format("      \"emission\": [{:.4f}, {:.4f}, {:.4f}],\n", fv.emission.x, fv.emission.y, fv.emission.z);
        out << std::format("      \"anisotropy\": {:.4f},\n", fv.anisotropy);
        out << std::format("      \"edgeFalloff\": {:.4f},\n", fv.edgeFalloff);
        out << std::format("      \"heightFalloff\": {:.4f},\n", fv.heightFalloff);
        out << std::format("      \"baseHeight\": {:.4f},\n", fv.baseHeight);
        out << std::format("      \"noiseStrength\": {:.4f},\n", fv.noiseStrength);
        out << std::format("      \"noiseScale\": {:.4f},\n", fv.noiseScale);
        out << std::format("      \"noiseSpeed\": [{:.4f}, {:.4f}, {:.4f}],\n", fv.noiseSpeed.x, fv.noiseSpeed.y,
                           fv.noiseSpeed.z);
        out << std::format("      \"blend\": {:.4f},\n", fv.blend);
        out << std::format("      \"shape\": \"{}\",\n", shapeName);
        out << std::format("      \"additive\": {},\n", fv.additive ? "true" : "false");
        out << std::format("      \"useHeightFalloff\": {},\n", fv.useHeightFalloff ? "true" : "false");
        out << std::format("      \"useNoise\": {}\n", fv.useNoise ? "true" : "false");
        out << (i + 1 < scene.fogVolumes.size() ? "    },\n" : "    }\n");
    }
    out << "  ]\n";
    out << "}\n";
    return out.good();
}


auto loadMaterialInstance(const std::filesystem::path& path) -> std::expected<SceneMaterialInstance, std::string> {
    simdjson::padded_string json;
    if (const auto err = simdjson::padded_string::load(path.string()).get(json); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("cannot read '{}': {}", path.string(), simdjson::error_message(err)));
    }
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (const auto err = parser.parse(json).get(root); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("invalid JSON in '{}': {}", path.string(), simdjson::error_message(err)));
    }
    SceneMaterialInstance instance = parseMaterialInstance(root);
    if (instance.name.empty()) {
        instance.name = path.stem().stem().string();
    }
    if (instance.name.empty()) {
        return std::unexpected(std::format("material instance '{}' has no name", path.string()));
    }
    if (instance.parent.empty()) {
        return std::unexpected(std::format("material instance '{}' has no parent", path.string()));
    }
    return instance;
}

auto loadMaterialAsset(const std::filesystem::path& path) -> std::expected<SceneMaterialAsset, std::string> {
    simdjson::padded_string json;
    if (const auto err = simdjson::padded_string::load(path.string()).get(json); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("cannot read '{}': {}", path.string(), simdjson::error_message(err)));
    }
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (const auto err = parser.parse(json).get(root); err != simdjson::SUCCESS) {
        return std::unexpected(std::format("invalid JSON in '{}': {}", path.string(), simdjson::error_message(err)));
    }
    SceneMaterialAsset asset = parseMaterialAsset(root);
    if (asset.name.empty()) {
        asset.name = path.stem().stem().string();
    }
    if (asset.name.empty()) {
        return std::unexpected(std::format("material asset '{}' has no name", path.string()));
    }
    return asset;
}

auto saveMaterialInstance(const std::filesystem::path& path, const SceneMaterialInstance& instance) -> bool {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    writeMaterialInstance(out, instance);
    return out.good();
}

auto saveMaterialAsset(const std::filesystem::path& path, const SceneMaterialAsset& asset) -> bool {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    writeMaterialAsset(out, asset);
    return out.good();
}

}  // namespace onora
