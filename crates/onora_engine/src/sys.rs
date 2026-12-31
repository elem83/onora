use std::ffi::c_char;

pub const ONORA_CAPI_ABI_VERSION: u32 = 2;
pub const ONORA_ENTITY_NULL: u64 = 0;

#[repr(C)]
pub struct OnoraEngine {
    _private: [u8; 0],
}

pub type OnoraEntityId = u64;

#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OnoraStatus {
    Ok = 0,
    InvalidArgument = 1,
    AbiMismatch = 2,
    WrongThread = 3,
    EngineError = 4,
    Unsupported = 5,
    OutOfRange = 6,
}

#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OnoraSurfaceKind {
    None = 0,
    LinuxDmaBuf = 1,
    MacIosurface = 2,
    Win32Handle = 3,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraVec2 {
    pub x: f32,
    pub y: f32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraVec3 {
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct OnoraTransform {
    pub position: OnoraVec3,
    pub rotation_deg: OnoraVec3,
    pub scale: OnoraVec3,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraRay {
    pub origin: OnoraVec3,
    pub direction: OnoraVec3,
}

#[repr(C)]
pub struct OnoraEngineConfig {
    pub struct_size: u32,
    pub abi_version: u32,
    pub title: *const c_char,
    pub initial_scene: *const c_char,
    pub width: u32,
    pub height: u32,
    pub validation_layers: u8,
    pub headless: u8,
    pub taa: u8,
    pub reserved: u8,
}

#[repr(C)]
pub struct OnoraEntityInfo {
    pub id: OnoraEntityId,
    pub parent_id: OnoraEntityId,
    pub transform: OnoraTransform,
    pub name_ptr: *const c_char,
    pub name_len: usize,
    pub mesh_ptr: *const c_char,
    pub mesh_len: usize,
    pub visible: u8,
    pub has_mesh: u8,
    pub has_light: u8,
    pub has_camera: u8,
    pub cast_shadows: u8,
    pub has_fog_volume: u8,
    pub has_animation: u8,
    pub has_rigid_body: u8,
}

#[repr(C)]
pub struct OnoraEntitySnapshot {
    pub ptr: *const OnoraEntityInfo,
    pub len: usize,
    pub generation: u64,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct OnoraSharedSurfaceHandle {
    pub kind: i32,
    pub width: u32,
    pub height: u32,
    pub format: u32,
    pub stride: u32,
    pub offset: u64,
    pub modifier: u64,
    pub native_handle: i64,
    pub sync_handle: i64,
    pub generation: u64,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct OnoraFrameStats {
    pub frame_count: u64,
    pub state_generation: u64,
    pub triangle_count: u64,
    pub elapsed_time: f32,
    pub last_step_ms: f32,
    pub viewport_width: u32,
    pub viewport_height: u32,
    pub entity_count: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraEnvironment {
    pub sun_elevation_deg: f32,
    pub sun_azimuth_deg: f32,
    pub sun_intensity: f32,
    pub ambient: f32,
    pub exposure_ev: f32,
    pub bloom_strength: f32,
    pub debug_view: i32,
    pub taa_enabled: u8,
    pub reserved: [u8; 3],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraLightProps {
    pub color: OnoraVec3,
    pub intensity: f32,
    pub radius: f32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct OnoraMeshProps {
    pub visible: u8,
    pub cast_shadows: u8,
    pub reserved: [u8; 2],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraPhysicsProps {
    pub motion: u8,
    pub collider_shape: u8,
    pub is_trigger: u8,
    pub lock_rot_x: u8,
    pub lock_rot_y: u8,
    pub lock_rot_z: u8,
    pub reserved: [u8; 2],
    pub half_extents: OnoraVec3,
    pub offset: OnoraVec3,
    pub radius: f32,
    pub half_height: f32,
    pub mass: f32,
    pub restitution: f32,
    pub friction: f32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct OnoraAnimationProps {
    pub clip: [u8; 128],
    pub blend_clip: [u8; 128],
    pub mode: u8,
    pub state: u8,
    pub reserved: [u8; 2],
    pub speed: f32,
    pub blend_weight: f32,
    pub root_motion: f32,
}

impl Default for OnoraAnimationProps {
    fn default() -> Self {
        Self {
            clip: [0u8; 128],
            blend_clip: [0u8; 128],
            mode: 0,
            state: 0,
            reserved: [0u8; 2],
            speed: 1.0,
            blend_weight: 0.0,
            root_motion: 0.0,
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraFogVolumeProps {
    pub color: OnoraVec3,
    pub density: f32,
    pub emission: OnoraVec3,
    pub anisotropy: f32,
    pub edge_falloff: f32,
    pub blend: f32,
    pub shape: u8,
    pub additive: u8,
    pub use_height_falloff: u8,
    pub use_noise: u8,
    pub base_height: f32,
    pub height_falloff: f32,
    pub noise_strength: f32,
    pub noise_scale: f32,
    pub noise_speed: OnoraVec3,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnoraCameraProps {
    pub position: OnoraVec3,
    pub rotation_deg: OnoraVec3,
    pub fov_deg: f32,
}

const _: () = {
    assert!(std::mem::size_of::<OnoraVec2>() == 8);
    assert!(std::mem::size_of::<OnoraVec3>() == 12);
    assert!(std::mem::size_of::<OnoraTransform>() == 36);
    assert!(std::mem::size_of::<OnoraRay>() == 24);
    assert!(std::mem::size_of::<OnoraStatus>() == 4);
    assert!(std::mem::size_of::<OnoraSurfaceKind>() == 4);
    assert!(std::mem::size_of::<OnoraFrameStats>() == 48);
    assert!(std::mem::size_of::<OnoraEnvironment>() == 32);
    assert!(std::mem::size_of::<OnoraLightProps>() == 20);
    assert!(std::mem::size_of::<OnoraPhysicsProps>() == 52);
};

#[cfg(feature = "linked")]
#[link(name = "onora_capi")]
unsafe extern "C" {
    pub fn onora_capi_abi_version() -> u32;
    pub fn onora_capi_last_error(engine: *const OnoraEngine) -> *const c_char;
    pub fn onora_engine_create(
        config: *const OnoraEngineConfig,
        out_engine: *mut *mut OnoraEngine,
    ) -> OnoraStatus;
    pub fn onora_engine_destroy(engine: *mut OnoraEngine);
    pub fn onora_engine_load_scene(engine: *mut OnoraEngine, path: *const c_char) -> OnoraStatus;
    pub fn onora_engine_save_scene(engine: *mut OnoraEngine, path: *const c_char) -> OnoraStatus;
    pub fn onora_engine_resize(engine: *mut OnoraEngine, width: u32, height: u32) -> OnoraStatus;
    pub fn onora_engine_step(engine: *mut OnoraEngine, dt: f32, run_scripts: u8) -> OnoraStatus;
    pub fn onora_engine_focus_scene(engine: *mut OnoraEngine) -> OnoraStatus;
    pub fn onora_engine_state_generation(engine: *const OnoraEngine) -> u64;
    pub fn onora_engine_frame_stats(
        engine: *const OnoraEngine,
        out_stats: *mut OnoraFrameStats,
    ) -> OnoraStatus;
    pub fn onora_engine_entities_snapshot(
        engine: *mut OnoraEngine,
        out_snapshot: *mut OnoraEntitySnapshot,
    ) -> OnoraStatus;
    pub fn onora_engine_set_transform(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        transform: *const OnoraTransform,
    ) -> OnoraStatus;
    pub fn onora_engine_set_transforms_batch(
        engine: *mut OnoraEngine,
        ids: *const OnoraEntityId,
        transforms: *const OnoraTransform,
        count: usize,
    ) -> OnoraStatus;
    pub fn onora_engine_spawn_entity(
        engine: *mut OnoraEngine,
        name: *const c_char,
        mesh_asset: *const c_char,
        transform: *const OnoraTransform,
        out_id: *mut OnoraEntityId,
    ) -> OnoraStatus;
    pub fn onora_engine_remove_entity(engine: *mut OnoraEngine, id: OnoraEntityId) -> OnoraStatus;
    pub fn onora_engine_screen_point_to_ray(
        engine: *const OnoraEngine,
        screen_px: OnoraVec2,
        out_ray: *mut OnoraRay,
    ) -> OnoraStatus;
    pub fn onora_engine_world_to_screen(
        engine: *const OnoraEngine,
        world_pos: OnoraVec3,
        out_screen_px: *mut OnoraVec2,
    ) -> OnoraStatus;
    pub fn onora_engine_render_frame(engine: *mut OnoraEngine, dt: f32) -> OnoraStatus;
    pub fn onora_engine_surface_export(
        engine: *mut OnoraEngine,
        out_handle: *mut OnoraSharedSurfaceHandle,
    ) -> OnoraStatus;
    pub fn onora_engine_get_environment(
        engine: *const OnoraEngine,
        out_env: *mut OnoraEnvironment,
    ) -> OnoraStatus;
    pub fn onora_engine_set_environment(
        engine: *mut OnoraEngine,
        env: *const OnoraEnvironment,
    ) -> OnoraStatus;
    pub fn onora_engine_get_scene_name(
        engine: *const OnoraEngine,
        out_buf: *mut c_char,
        buf_len: usize,
    ) -> OnoraStatus;
    pub fn onora_engine_set_scene_name(
        engine: *mut OnoraEngine,
        name: *const c_char,
    ) -> OnoraStatus;
    pub fn onora_engine_rename_entity(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        name: *const c_char,
    ) -> OnoraStatus;
    pub fn onora_engine_duplicate_entity(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        out_id: *mut OnoraEntityId,
    ) -> OnoraStatus;
    pub fn onora_engine_get_light(
        engine: *const OnoraEngine,
        id: OnoraEntityId,
        out_light: *mut OnoraLightProps,
    ) -> OnoraStatus;
    pub fn onora_engine_set_light(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        light: *const OnoraLightProps,
    ) -> OnoraStatus;
    pub fn onora_engine_add_point_light(
        engine: *mut OnoraEngine,
        name: *const c_char,
        position: OnoraVec3,
        out_id: *mut OnoraEntityId,
    ) -> OnoraStatus;
    pub fn onora_engine_set_mesh_props(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        props: *const OnoraMeshProps,
    ) -> OnoraStatus;
    pub fn onora_engine_remove_mesh(engine: *mut OnoraEngine, id: OnoraEntityId) -> OnoraStatus;
    pub fn onora_engine_get_physics(
        engine: *const OnoraEngine,
        id: OnoraEntityId,
        out_props: *mut OnoraPhysicsProps,
    ) -> OnoraStatus;
    pub fn onora_engine_set_physics(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        props: *const OnoraPhysicsProps,
    ) -> OnoraStatus;
    pub fn onora_engine_get_animation(
        engine: *const OnoraEngine,
        id: OnoraEntityId,
        out_props: *mut OnoraAnimationProps,
    ) -> OnoraStatus;
    pub fn onora_engine_set_animation(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        props: *const OnoraAnimationProps,
    ) -> OnoraStatus;
    pub fn onora_engine_remove_animation(engine: *mut OnoraEngine, id: OnoraEntityId) -> OnoraStatus;
    pub fn onora_engine_get_fog_volume(
        engine: *const OnoraEngine,
        id: OnoraEntityId,
        out_props: *mut OnoraFogVolumeProps,
    ) -> OnoraStatus;
    pub fn onora_engine_set_fog_volume(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        props: *const OnoraFogVolumeProps,
    ) -> OnoraStatus;
    pub fn onora_engine_add_fog_volume(
        engine: *mut OnoraEngine,
        name: *const c_char,
        position: OnoraVec3,
        out_id: *mut OnoraEntityId,
    ) -> OnoraStatus;
    pub fn onora_engine_get_camera(
        engine: *const OnoraEngine,
        id: OnoraEntityId,
        out_props: *mut OnoraCameraProps,
    ) -> OnoraStatus;
    pub fn onora_engine_set_camera(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
        props: *const OnoraCameraProps,
    ) -> OnoraStatus;
    pub fn onora_engine_match_camera_to_preview(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
    ) -> OnoraStatus;
    pub fn onora_engine_snap_preview_to_camera(
        engine: *mut OnoraEngine,
        id: OnoraEntityId,
    ) -> OnoraStatus;
    pub fn onora_engine_preview_camera_orbit(
        engine: *mut OnoraEngine,
        dx_deg: f32,
        dy_deg: f32,
    ) -> OnoraStatus;
    pub fn onora_engine_preview_camera_pan(
        engine: *mut OnoraEngine,
        dx: f32,
        dy: f32,
    ) -> OnoraStatus;
    pub fn onora_engine_preview_camera_zoom(engine: *mut OnoraEngine, delta: f32) -> OnoraStatus;
    pub fn onora_engine_preview_camera_forward(
        engine: *const OnoraEngine,
        distance: f32,
        out_pos: *mut OnoraVec3,
    ) -> OnoraStatus;
    pub fn onora_engine_spawn_preset(
        engine: *mut OnoraEngine,
        preset_kind: u32,
        position: OnoraVec3,
        out_id: *mut OnoraEntityId,
    ) -> OnoraStatus;
}
