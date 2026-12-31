#ifndef ONORA_CAPI_H
#define ONORA_CAPI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#define ONORA_API __declspec(dllexport)
#else
#define ONORA_API __attribute__((visibility("default")))
#endif

#define ONORA_CAPI_ABI_VERSION 2u

typedef struct OnoraEngine OnoraEngine;

typedef uint64_t OnoraEntityId;
#define ONORA_ENTITY_NULL 0ull

typedef enum OnoraStatus {
    ONORA_STATUS_OK = 0,
    ONORA_STATUS_INVALID_ARGUMENT = 1,
    ONORA_STATUS_ABI_MISMATCH = 2,
    ONORA_STATUS_WRONG_THREAD = 3,
    ONORA_STATUS_ENGINE_ERROR = 4,
    ONORA_STATUS_UNSUPPORTED = 5,
    ONORA_STATUS_OUT_OF_RANGE = 6
} OnoraStatus;

typedef enum OnoraSurfaceKind {
    ONORA_SURFACE_NONE = 0,
    ONORA_SURFACE_LINUX_DMABUF = 1,
    ONORA_SURFACE_MAC_IOSURFACE = 2,
    ONORA_SURFACE_WIN32_HANDLE = 3
} OnoraSurfaceKind;

typedef struct OnoraVec2 {
    float x;
    float y;
} OnoraVec2;

typedef struct OnoraVec3 {
    float x;
    float y;
    float z;
} OnoraVec3;

typedef struct OnoraTransform {
    OnoraVec3 position;
    OnoraVec3 rotation_deg;
    OnoraVec3 scale;
} OnoraTransform;

typedef struct OnoraRay {
    OnoraVec3 origin;
    OnoraVec3 direction;
} OnoraRay;

typedef struct OnoraEngineConfig {
    uint32_t struct_size;
    uint32_t abi_version;
    const char* title;
    const char* initial_scene;
    uint32_t width;
    uint32_t height;
    uint8_t validation_layers;
    uint8_t headless;
    uint8_t taa;
    uint8_t reserved;
} OnoraEngineConfig;

typedef struct OnoraEntityInfo {
    OnoraEntityId id;
    OnoraEntityId parent_id;
    OnoraTransform transform;
    const char* name_ptr;
    size_t name_len;
    const char* mesh_ptr;
    size_t mesh_len;
    uint8_t visible;
    uint8_t has_mesh;
    uint8_t has_light;
    uint8_t has_camera;
    uint8_t cast_shadows;
    uint8_t has_fog_volume;
    uint8_t has_animation;
    uint8_t has_rigid_body;
} OnoraEntityInfo;

typedef struct OnoraEntitySnapshot {
    const OnoraEntityInfo* ptr;
    size_t len;
    uint64_t generation;
} OnoraEntitySnapshot;

typedef struct OnoraSharedSurfaceHandle {
    OnoraSurfaceKind kind;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t stride;
    uint64_t offset;
    uint64_t modifier;
    int64_t native_handle;
    int64_t sync_handle;
    uint64_t generation;
} OnoraSharedSurfaceHandle;

typedef struct OnoraFrameStats {
    uint64_t frame_count;
    uint64_t state_generation;
    uint64_t triangle_count;
    float elapsed_time;
    float last_step_ms;
    uint32_t viewport_width;
    uint32_t viewport_height;
    uint32_t entity_count;
} OnoraFrameStats;

typedef struct OnoraEnvironment {
    float sun_elevation_deg;
    float sun_azimuth_deg;
    float sun_intensity;
    float ambient;
    float exposure_ev;
    float bloom_strength;
    int32_t debug_view;
    uint8_t taa_enabled;
    uint8_t reserved[3];
} OnoraEnvironment;

typedef struct OnoraLightProps {
    OnoraVec3 color;
    float intensity;
    float radius;
} OnoraLightProps;

typedef struct OnoraMeshProps {
    uint8_t visible;
    uint8_t cast_shadows;
    uint8_t reserved[2];
} OnoraMeshProps;

typedef struct OnoraPhysicsProps {
    uint8_t motion;
    uint8_t collider_shape;
    uint8_t is_trigger;
    uint8_t lock_rot_x;
    uint8_t lock_rot_y;
    uint8_t lock_rot_z;
    uint8_t reserved[2];
    OnoraVec3 half_extents;
    OnoraVec3 offset;
    float radius;
    float half_height;
    float mass;
    float restitution;
    float friction;
} OnoraPhysicsProps;

typedef struct OnoraAnimationProps {
    char clip[128];
    char blend_clip[128];
    uint8_t mode;
    uint8_t state;
    uint8_t reserved[2];
    float speed;
    float blend_weight;
    float root_motion;
} OnoraAnimationProps;

typedef struct OnoraFogVolumeProps {
    OnoraVec3 color;
    float density;
    OnoraVec3 emission;
    float anisotropy;
    float edge_falloff;
    float blend;
    uint8_t shape;
    uint8_t additive;
    uint8_t use_height_falloff;
    uint8_t use_noise;
    float base_height;
    float height_falloff;
    float noise_strength;
    float noise_scale;
    OnoraVec3 noise_speed;
} OnoraFogVolumeProps;

typedef struct OnoraCameraProps {
    OnoraVec3 position;
    OnoraVec3 rotation_deg;
    float fov_deg;
} OnoraCameraProps;

ONORA_API uint32_t onora_capi_abi_version(void);
ONORA_API const char* onora_capi_last_error(const OnoraEngine* engine);

ONORA_API OnoraStatus onora_engine_create(const OnoraEngineConfig* config, OnoraEngine** out_engine);
ONORA_API void onora_engine_destroy(OnoraEngine* engine);

ONORA_API OnoraStatus onora_engine_load_scene(OnoraEngine* engine, const char* path);
ONORA_API OnoraStatus onora_engine_save_scene(OnoraEngine* engine, const char* path);
ONORA_API OnoraStatus onora_engine_resize(OnoraEngine* engine, uint32_t width, uint32_t height);
ONORA_API OnoraStatus onora_engine_step(OnoraEngine* engine, float dt, uint8_t run_scripts);
ONORA_API OnoraStatus onora_engine_focus_scene(OnoraEngine* engine);

ONORA_API uint64_t onora_engine_state_generation(const OnoraEngine* engine);
ONORA_API OnoraStatus onora_engine_frame_stats(const OnoraEngine* engine, OnoraFrameStats* out_stats);

ONORA_API OnoraStatus onora_engine_entities_snapshot(OnoraEngine* engine, OnoraEntitySnapshot* out_snapshot);
ONORA_API OnoraStatus onora_engine_set_transform(OnoraEngine* engine, OnoraEntityId id,
                                                 const OnoraTransform* transform);
ONORA_API OnoraStatus onora_engine_set_transforms_batch(OnoraEngine* engine, const OnoraEntityId* ids,
                                                        const OnoraTransform* transforms, size_t count);
ONORA_API OnoraStatus onora_engine_spawn_entity(OnoraEngine* engine, const char* name,
                                                const char* mesh_asset, const OnoraTransform* transform,
                                                OnoraEntityId* out_id);
ONORA_API OnoraStatus onora_engine_remove_entity(OnoraEngine* engine, OnoraEntityId id);

ONORA_API OnoraStatus onora_engine_screen_point_to_ray(const OnoraEngine* engine, OnoraVec2 screen_px,
                                                       OnoraRay* out_ray);
ONORA_API OnoraStatus onora_engine_world_to_screen(const OnoraEngine* engine, OnoraVec3 world_pos,
                                                   OnoraVec2* out_screen_px);

ONORA_API OnoraStatus onora_engine_render_frame(OnoraEngine* engine, float dt);
ONORA_API OnoraStatus onora_engine_surface_export(OnoraEngine* engine,
                                                  OnoraSharedSurfaceHandle* out_handle);

ONORA_API OnoraStatus onora_engine_get_environment(const OnoraEngine* engine,
                                                   OnoraEnvironment* out_env);
ONORA_API OnoraStatus onora_engine_set_environment(OnoraEngine* engine,
                                                   const OnoraEnvironment* env);
ONORA_API OnoraStatus onora_engine_get_scene_name(const OnoraEngine* engine,
                                                  char* out_buf, size_t buf_len);
ONORA_API OnoraStatus onora_engine_set_scene_name(OnoraEngine* engine, const char* name);

ONORA_API OnoraStatus onora_engine_rename_entity(OnoraEngine* engine, OnoraEntityId id,
                                                 const char* name);
ONORA_API OnoraStatus onora_engine_duplicate_entity(OnoraEngine* engine, OnoraEntityId id,
                                                    OnoraEntityId* out_id);
ONORA_API OnoraStatus onora_engine_get_light(const OnoraEngine* engine, OnoraEntityId id,
                                             OnoraLightProps* out_light);
ONORA_API OnoraStatus onora_engine_set_light(OnoraEngine* engine, OnoraEntityId id,
                                             const OnoraLightProps* light);
ONORA_API OnoraStatus onora_engine_add_point_light(OnoraEngine* engine, const char* name,
                                                   OnoraVec3 position, OnoraEntityId* out_id);

ONORA_API OnoraStatus onora_engine_set_mesh_props(OnoraEngine* engine, OnoraEntityId id,
                                                  const OnoraMeshProps* props);
ONORA_API OnoraStatus onora_engine_remove_mesh(OnoraEngine* engine, OnoraEntityId id);

ONORA_API OnoraStatus onora_engine_get_physics(const OnoraEngine* engine, OnoraEntityId id,
                                               OnoraPhysicsProps* out_props);
ONORA_API OnoraStatus onora_engine_set_physics(OnoraEngine* engine, OnoraEntityId id,
                                               const OnoraPhysicsProps* props);

ONORA_API OnoraStatus onora_engine_get_animation(const OnoraEngine* engine, OnoraEntityId id,
                                                 OnoraAnimationProps* out_props);
ONORA_API OnoraStatus onora_engine_set_animation(OnoraEngine* engine, OnoraEntityId id,
                                                 const OnoraAnimationProps* props);
ONORA_API OnoraStatus onora_engine_remove_animation(OnoraEngine* engine, OnoraEntityId id);

ONORA_API OnoraStatus onora_engine_get_fog_volume(const OnoraEngine* engine, OnoraEntityId id,
                                                  OnoraFogVolumeProps* out_props);
ONORA_API OnoraStatus onora_engine_set_fog_volume(OnoraEngine* engine, OnoraEntityId id,
                                                  const OnoraFogVolumeProps* props);
ONORA_API OnoraStatus onora_engine_add_fog_volume(OnoraEngine* engine, const char* name,
                                                  OnoraVec3 position, OnoraEntityId* out_id);

ONORA_API OnoraStatus onora_engine_get_camera(const OnoraEngine* engine, OnoraEntityId id,
                                              OnoraCameraProps* out_props);
ONORA_API OnoraStatus onora_engine_set_camera(OnoraEngine* engine, OnoraEntityId id,
                                              const OnoraCameraProps* props);
ONORA_API OnoraStatus onora_engine_match_camera_to_preview(OnoraEngine* engine, OnoraEntityId id);
ONORA_API OnoraStatus onora_engine_snap_preview_to_camera(OnoraEngine* engine, OnoraEntityId id);
ONORA_API OnoraStatus onora_engine_preview_camera_orbit(OnoraEngine* engine, float dx_deg, float dy_deg);
ONORA_API OnoraStatus onora_engine_preview_camera_pan(OnoraEngine* engine, float dx, float dy);
ONORA_API OnoraStatus onora_engine_preview_camera_zoom(OnoraEngine* engine, float delta);
ONORA_API OnoraStatus onora_engine_preview_camera_forward(const OnoraEngine* engine, float distance,
                                                          OnoraVec3* out_pos);

ONORA_API OnoraStatus onora_engine_spawn_preset(OnoraEngine* engine, uint32_t preset_kind,
                                                OnoraVec3 position, OnoraEntityId* out_id);

#ifdef __cplusplus
}
#endif

#endif
