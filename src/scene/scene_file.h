#pragma once
#include <glaze/glaze.hpp>
#include <optional>
#include <string>
#include <vector>

struct TransformDesc {
    std::optional<std::array<float, 3>> position;
    std::optional<std::array<float, 4>> rotation;
    std::optional<std::array<float, 3>> scale;
    std::optional<std::array<float, 16>> matrix;
};

struct MaterialDesc {
    std::optional<std::string> albedoTexture;
    std::optional<std::array<float, 4>> albedoFactor;
    std::optional<float> metallic;
    std::optional<float> roughness;
    std::optional<float> alphaCutoff;
    std::optional<std::string> alphaMode;
};

struct MeshDesc {
    std::optional<std::string> model;
    std::optional<std::string> primitive;
    std::optional<std::array<float, 3>> halfExtents;
    std::optional<std::array<float, 2>> halfExtents2;
    std::optional<MaterialDesc> material;
};

struct LightDesc {
    std::string type = "point";
    std::optional<std::array<float, 3>> color;
    std::optional<float> intensity;
    std::optional<std::array<float, 3>> direction;
    std::optional<float> range;
    std::optional<std::array<float, 3>> position;
};

struct RigidbodyDesc {
    std::string shape = "box";
    std::optional<std::array<float, 3>> halfExtents;
    std::optional<float> radius;
    std::optional<float> height;
    std::optional<bool> isStatic;
    std::optional<bool> isKinematic;
    std::optional<bool> isSensor;
    std::optional<float> restitution;
    std::optional<float> friction;
    std::optional<float> mass;
    std::optional<float> linearDamping;
    std::optional<float> angularDamping;
    std::optional<float> gravityFactor;
    std::optional<bool> allowSleeping;
};
struct JointDesc {
    std::string type = "fixed";
    std::optional<std::string> connected;
    std::optional<uint64_t> connectedId;
    std::optional<std::array<float, 3>> point1;
    std::optional<std::array<float, 3>> point2;
    std::optional<std::array<float, 3>> axis1;
    std::optional<std::array<float, 3>> axis2;
    std::optional<float> limitsMin;
    std::optional<float> limitsMax;
    std::optional<float> distanceMin;
    std::optional<float> distanceMax;
    std::optional<bool> enableLimits;
};

struct CameraDesc {
    std::optional<float> fov;
    std::optional<float> nearPlane;
    std::optional<float> farPlane;
    std::optional<float> yaw;
    std::optional<float> pitch;
    std::optional<float> speed;
    std::optional<float> sensitivity;
    std::optional<bool> active;
    std::optional<std::string> mode;
};

struct PortalDesc {
    std::string targetScene;
    std::optional<std::string> targetSpawn;
    std::optional<bool> makeActive;
    std::optional<bool> additive;
};

struct EntityDesc {
    std::optional<uint64_t> id;
    std::optional<std::string> name;
    std::optional<TransformDesc> transform;
    std::optional<MeshDesc> mesh;
    std::optional<LightDesc> light;
    std::optional<RigidbodyDesc> rigidbody;
    std::optional<JointDesc> joint;
    std::optional<CameraDesc> camera;
    std::optional<PortalDesc> portal;
    std::optional<std::string> tag;
    std::vector<EntityDesc> children;
};

struct EnvironmentDesc {
    std::optional<std::string> skyHdr;
    std::optional<std::array<float, 3>> ambient;
    std::optional<float> ambientIntensity;
};

struct SceneFile {
    std::string name;
    std::optional<EnvironmentDesc> environment;
    std::vector<EntityDesc> entities;
    std::optional<std::array<float, 3>> gravity;
};

template <>
struct glz::meta<TransformDesc> {
    using T = TransformDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("position", &T::position, "rotation", &T::rotation, "scale", &T::scale, "matrix", &T::matrix);
};
template <>
struct glz::meta<MaterialDesc> {
    using T = MaterialDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("albedoTexture", &T::albedoTexture, "albedoFactor", &T::albedoFactor, "metallic", &T::metallic,
                    "roughness", &T::roughness, "alphaCutoff", &T::alphaCutoff, "alphaMode", &T::alphaMode);
};
template <>
struct glz::meta<MeshDesc> {
    using T = MeshDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("model", &T::model, "primitive", &T::primitive, "halfExtents", &T::halfExtents, "halfExtents2",
                    &T::halfExtents2, "material", &T::material);
};
template <>
struct glz::meta<LightDesc> {
    using T = LightDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("type", &T::type, "color", &T::color, "intensity", &T::intensity, "direction", &T::direction,
                    "range", &T::range, "position", &T::position);
};
template <>
struct glz::meta<RigidbodyDesc> {
    using T = RigidbodyDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("shape", &T::shape, "halfExtents", &T::halfExtents, "radius", &T::radius, "height", &T::height,
                    "isStatic", &T::isStatic, "isKinematic", &T::isKinematic, "isSensor", &T::isSensor, "restitution",
                    &T::restitution, "friction", &T::friction, "mass", &T::mass, "linearDamping", &T::linearDamping,
                    "angularDamping", &T::angularDamping, "gravityFactor", &T::gravityFactor, "allowSleeping",
                    &T::allowSleeping);
};
template <>
struct glz::meta<JointDesc> {
    using T = JointDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("type", &T::type, "connected", &T::connected, "connectedId", &T::connectedId, "point1", &T::point1,
                    "point2", &T::point2, "axis1", &T::axis1, "axis2", &T::axis2, "limitsMin", &T::limitsMin,
                    "limitsMax", &T::limitsMax, "distanceMin", &T::distanceMin, "distanceMax", &T::distanceMax,
                    "enableLimits", &T::enableLimits);
};
template <>
struct glz::meta<CameraDesc> {
    using T = CameraDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("fov", &T::fov, "nearPlane", &T::nearPlane, "farPlane", &T::farPlane, "yaw", &T::yaw, "pitch",
                    &T::pitch, "speed", &T::speed, "sensitivity", &T::sensitivity, "active", &T::active, "mode",
                    &T::mode);
};
template <>
struct glz::meta<PortalDesc> {
    using T = PortalDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("targetScene", &T::targetScene, "targetSpawn", &T::targetSpawn, "makeActive", &T::makeActive,
                    "additive", &T::additive);
};
template <>
struct glz::meta<EntityDesc> {
    using T = EntityDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("id", &T::id, "name", &T::name, "transform", &T::transform, "mesh", &T::mesh, "light", &T::light,
                    "rigidbody", &T::rigidbody, "joint", &T::joint, "camera", &T::camera, "portal", &T::portal, "tag",
                    &T::tag, "children", &T::children);
};
template <>
struct glz::meta<EnvironmentDesc> {
    using T = EnvironmentDesc;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("skyHdr", &T::skyHdr, "ambient", &T::ambient, "ambientIntensity", &T::ambientIntensity);
};
template <>
struct glz::meta<SceneFile> {
    using T = SceneFile;
    static constexpr auto value =  // NOLINT(readability-identifier-naming)
        glz::object("name", &T::name, "environment", &T::environment, "entities", &T::entities, "gravity", &T::gravity);
};

auto loadSceneFile(const std::string& path, SceneFile& out, std::string& err) -> bool;
auto saveSceneFile(const std::string& path, const SceneFile& scene, std::string& err) -> bool;
