pub mod sys;

use std::marker::PhantomData;
#[cfg(feature = "linked")]
use std::ffi::{CStr, CString};
#[cfg(feature = "linked")]
use std::ptr;

pub use sys::{
    ONORA_CAPI_ABI_VERSION, ONORA_ENTITY_NULL, OnoraAnimationProps as AnimationProps,
    OnoraCameraProps as CameraProps, OnoraEnvironment as Environment,
    OnoraFogVolumeProps as FogVolumeProps, OnoraFrameStats as FrameStats,
    OnoraLightProps as LightProps, OnoraMeshProps as MeshProps,
    OnoraPhysicsProps as PhysicsProps, OnoraRay as Ray,
    OnoraSharedSurfaceHandle as SharedSurfaceHandle, OnoraStatus as Status,
    OnoraSurfaceKind as SurfaceKind, OnoraTransform as Transform, OnoraVec2 as Vec2,
    OnoraVec3 as Vec3,
};

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub struct EntityId(pub u64);

impl EntityId {
    pub const NULL: Self = Self(ONORA_ENTITY_NULL);

    pub fn is_valid(self) -> bool {
        self.0 != ONORA_ENTITY_NULL
    }
}

impl Default for Transform {
    fn default() -> Self {
        Self {
            position: Vec3 {
                x: 0.0,
                y: 0.0,
                z: 0.0,
            },
            rotation_deg: Vec3 {
                x: 0.0,
                y: 0.0,
                z: 0.0,
            },
            scale: Vec3 {
                x: 1.0,
                y: 1.0,
                z: 1.0,
            },
        }
    }
}

#[derive(Clone, Debug)]
pub struct EngineConfig {
    pub title: String,
    pub initial_scene: String,
    pub width: u32,
    pub height: u32,
    pub validation_layers: bool,
    pub headless: bool,
    pub taa: bool,
}

impl Default for EngineConfig {
    fn default() -> Self {
        Self {
            title: String::from("Onora"),
            initial_scene: String::from("assets/scenes/sandbox.scene.json"),
            width: 1280,
            height: 720,
            validation_layers: false,
            headless: true,
            taa: false,
        }
    }
}

#[derive(Debug, thiserror::Error)]
pub enum EngineError {
    #[error("status {status:?}: {message}")]
    Capi { status: Status, message: String },
    #[error("abi mismatch: header={expected}, runtime={actual}")]
    AbiMismatch { expected: u32, actual: u32 },
    #[error("invalid interior nul byte in string")]
    InvalidString,
    #[error("onora_engine built without 'linked' feature")]
    NotLinked,
}

pub struct EntityView<'a> {
    pub id: EntityId,
    pub parent_id: EntityId,
    pub transform: Transform,
    pub name: &'a str,
    pub mesh_asset: &'a str,
    pub visible: bool,
    pub cast_shadows: bool,
    pub has_mesh: bool,
    pub has_light: bool,
    pub has_camera: bool,
    pub has_fog_volume: bool,
    pub has_animation: bool,
    pub has_rigid_body: bool,
}

pub struct EntitySnapshot<'a> {
    ptr: *const sys::OnoraEntityInfo,
    len: usize,
    pub generation: u64,
    _borrow: PhantomData<&'a ()>,
}

impl<'a> EntitySnapshot<'a> {
    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn get(&self, index: usize) -> Option<EntityView<'a>> {
        if index >= self.len {
            return None;
        }
        let info = unsafe { &*self.ptr.add(index) };
        let name = if info.name_ptr.is_null() || info.name_len == 0 {
            ""
        } else {
            let bytes = unsafe { std::slice::from_raw_parts(info.name_ptr.cast::<u8>(), info.name_len) };
            std::str::from_utf8(bytes).unwrap_or("")
        };
        let mesh_asset = if info.mesh_ptr.is_null() || info.mesh_len == 0 {
            ""
        } else {
            let bytes = unsafe { std::slice::from_raw_parts(info.mesh_ptr.cast::<u8>(), info.mesh_len) };
            std::str::from_utf8(bytes).unwrap_or("")
        };
        Some(EntityView {
            id: EntityId(info.id),
            parent_id: EntityId(info.parent_id),
            transform: info.transform,
            name,
            mesh_asset,
            visible: info.visible != 0,
            cast_shadows: info.cast_shadows != 0,
            has_mesh: info.has_mesh != 0,
            has_light: info.has_light != 0,
            has_camera: info.has_camera != 0,
            has_fog_volume: info.has_fog_volume != 0,
            has_animation: info.has_animation != 0,
            has_rigid_body: info.has_rigid_body != 0,
        })
    }

    pub fn iter(&self) -> impl Iterator<Item = EntityView<'a>> + '_ {
        (0..self.len).filter_map(|i| self.get(i))
    }
}

pub struct Engine {
    #[cfg(feature = "linked")]
    ptr: *mut sys::OnoraEngine,
}

#[cfg(feature = "linked")]
impl Engine {
    pub fn new(config: &EngineConfig) -> Result<Self, EngineError> {
        let runtime_abi = unsafe { sys::onora_capi_abi_version() };
        if runtime_abi != ONORA_CAPI_ABI_VERSION {
            return Err(EngineError::AbiMismatch {
                expected: ONORA_CAPI_ABI_VERSION,
                actual: runtime_abi,
            });
        }
        let title = CString::new(config.title.as_str()).map_err(|_| EngineError::InvalidString)?;
        let initial_scene =
            CString::new(config.initial_scene.as_str()).map_err(|_| EngineError::InvalidString)?;
        let c_cfg = sys::OnoraEngineConfig {
            struct_size: std::mem::size_of::<sys::OnoraEngineConfig>() as u32,
            abi_version: ONORA_CAPI_ABI_VERSION,
            title: title.as_ptr(),
            initial_scene: initial_scene.as_ptr(),
            width: config.width,
            height: config.height,
            validation_layers: u8::from(config.validation_layers),
            headless: u8::from(config.headless),
            taa: u8::from(config.taa),
            reserved: 0,
        };
        let mut raw: *mut sys::OnoraEngine = ptr::null_mut();
        let status = unsafe { sys::onora_engine_create(&c_cfg, &mut raw) };
        if status != Status::Ok || raw.is_null() {
            return Err(EngineError::Capi {
                status,
                message: String::from("onora_engine_create failed"),
            });
        }
        Ok(Self { ptr: raw })
    }

    fn check(&self, status: Status) -> Result<(), EngineError> {
        if status == Status::Ok {
            return Ok(());
        }
        let msg_ptr = unsafe { sys::onora_capi_last_error(self.ptr) };
        let message = if msg_ptr.is_null() {
            String::from("unknown error")
        } else {
            unsafe { CStr::from_ptr(msg_ptr) }.to_string_lossy().into_owned()
        };
        Err(EngineError::Capi { status, message })
    }

    pub fn load_scene(&mut self, path: &str) -> Result<(), EngineError> {
        let c_path = CString::new(path).map_err(|_| EngineError::InvalidString)?;
        let status = unsafe { sys::onora_engine_load_scene(self.ptr, c_path.as_ptr()) };
        self.check(status)
    }

    pub fn save_scene(&mut self, path: Option<&str>) -> Result<(), EngineError> {
        let c_path = match path {
            Some(p) => Some(CString::new(p).map_err(|_| EngineError::InvalidString)?),
            None => None,
        };
        let ptr = c_path.as_ref().map_or(ptr::null(), |s| s.as_ptr());
        let status = unsafe { sys::onora_engine_save_scene(self.ptr, ptr) };
        self.check(status)
    }

    pub fn resize(&mut self, width: u32, height: u32) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_resize(self.ptr, width, height) };
        self.check(status)
    }

    pub fn step(&mut self, dt: f32, run_scripts: bool) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_step(self.ptr, dt, u8::from(run_scripts)) };
        self.check(status)
    }

    pub fn focus_scene(&mut self) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_focus_scene(self.ptr) };
        self.check(status)
    }

    pub fn state_generation(&self) -> u64 {
        unsafe { sys::onora_engine_state_generation(self.ptr) }
    }

    pub fn frame_stats(&self) -> Result<FrameStats, EngineError> {
        let mut stats = FrameStats::default();
        let status = unsafe { sys::onora_engine_frame_stats(self.ptr, &mut stats) };
        self.check(status)?;
        Ok(stats)
    }

    pub fn entities_snapshot(&mut self) -> Result<EntitySnapshot<'_>, EngineError> {
        let mut snap = sys::OnoraEntitySnapshot {
            ptr: ptr::null(),
            len: 0,
            generation: 0,
        };
        let status = unsafe { sys::onora_engine_entities_snapshot(self.ptr, &mut snap) };
        self.check(status)?;
        Ok(EntitySnapshot {
            ptr: snap.ptr,
            len: snap.len,
            generation: snap.generation,
            _borrow: PhantomData,
        })
    }

    pub fn set_transform(&mut self, id: EntityId, transform: &Transform) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_transform(self.ptr, id.0, transform) };
        self.check(status)
    }

    pub fn set_transforms_batch(
        &mut self,
        ids: &[EntityId],
        transforms: &[Transform],
    ) -> Result<(), EngineError> {
        assert_eq!(ids.len(), transforms.len());
        let raw_ids: *const u64 = ids.as_ptr().cast();
        let status = unsafe {
            sys::onora_engine_set_transforms_batch(self.ptr, raw_ids, transforms.as_ptr(), ids.len())
        };
        self.check(status)
    }

    pub fn spawn_entity(
        &mut self,
        name: &str,
        mesh_asset: Option<&str>,
        transform: &Transform,
    ) -> Result<EntityId, EngineError> {
        let c_name = CString::new(name).map_err(|_| EngineError::InvalidString)?;
        let c_mesh = match mesh_asset {
            Some(m) => Some(CString::new(m).map_err(|_| EngineError::InvalidString)?),
            None => None,
        };
        let mesh_ptr = c_mesh.as_ref().map_or(ptr::null(), |s| s.as_ptr());
        let mut out_id: u64 = 0;
        let status = unsafe {
            sys::onora_engine_spawn_entity(self.ptr, c_name.as_ptr(), mesh_ptr, transform, &mut out_id)
        };
        self.check(status)?;
        Ok(EntityId(out_id))
    }

    pub fn remove_entity(&mut self, id: EntityId) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_remove_entity(self.ptr, id.0) };
        self.check(status)
    }

    pub fn screen_point_to_ray(&self, screen_px: Vec2) -> Result<Ray, EngineError> {
        let mut ray = Ray::default();
        let status = unsafe { sys::onora_engine_screen_point_to_ray(self.ptr, screen_px, &mut ray) };
        self.check(status)?;
        Ok(ray)
    }

    pub fn world_to_screen(&self, world_pos: Vec3) -> Result<Vec2, EngineError> {
        let mut px = Vec2::default();
        let status = unsafe { sys::onora_engine_world_to_screen(self.ptr, world_pos, &mut px) };
        self.check(status)?;
        Ok(px)
    }

    pub fn render_frame(&mut self, dt: f32) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_render_frame(self.ptr, dt) };
        self.check(status)
    }

    pub fn export_surface(&mut self) -> Result<SharedSurfaceHandle, EngineError> {
        let mut handle = SharedSurfaceHandle::default();
        let status = unsafe { sys::onora_engine_surface_export(self.ptr, &mut handle) };
        self.check(status)?;
        Ok(handle)
    }

    pub fn environment(&self) -> Result<Environment, EngineError> {
        let mut env = Environment::default();
        let status = unsafe { sys::onora_engine_get_environment(self.ptr, &mut env) };
        self.check(status)?;
        Ok(env)
    }

    pub fn set_environment(&mut self, env: &Environment) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_environment(self.ptr, env) };
        self.check(status)
    }

    pub fn scene_name(&self) -> Result<String, EngineError> {
        let mut buf = [0u8; 256];
        let status = unsafe {
            sys::onora_engine_get_scene_name(self.ptr, buf.as_mut_ptr().cast(), buf.len())
        };
        self.check(status)?;
        let len = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
        Ok(String::from_utf8_lossy(&buf[..len]).into_owned())
    }

    pub fn set_scene_name(&mut self, name: &str) -> Result<(), EngineError> {
        let c_name = CString::new(name).map_err(|_| EngineError::InvalidString)?;
        let status = unsafe { sys::onora_engine_set_scene_name(self.ptr, c_name.as_ptr()) };
        self.check(status)
    }

    pub fn rename_entity(&mut self, id: EntityId, name: &str) -> Result<(), EngineError> {
        let c_name = CString::new(name).map_err(|_| EngineError::InvalidString)?;
        let status = unsafe { sys::onora_engine_rename_entity(self.ptr, id.0, c_name.as_ptr()) };
        self.check(status)
    }

    pub fn duplicate_entity(&mut self, id: EntityId) -> Result<EntityId, EngineError> {
        let mut out_id: u64 = 0;
        let status = unsafe { sys::onora_engine_duplicate_entity(self.ptr, id.0, &mut out_id) };
        self.check(status)?;
        Ok(EntityId(out_id))
    }

    pub fn light_props(&self, id: EntityId) -> Result<LightProps, EngineError> {
        let mut out = LightProps::default();
        let status = unsafe { sys::onora_engine_get_light(self.ptr, id.0, &mut out) };
        self.check(status)?;
        Ok(out)
    }

    pub fn set_light_props(&mut self, id: EntityId, props: &LightProps) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_light(self.ptr, id.0, props) };
        self.check(status)
    }

    pub fn add_point_light(&mut self, name: &str, position: Vec3) -> Result<EntityId, EngineError> {
        let c_name = CString::new(name).map_err(|_| EngineError::InvalidString)?;
        let mut out_id: u64 = 0;
        let status = unsafe {
            sys::onora_engine_add_point_light(self.ptr, c_name.as_ptr(), position, &mut out_id)
        };
        self.check(status)?;
        Ok(EntityId(out_id))
    }

    pub fn set_mesh_props(&mut self, id: EntityId, props: &MeshProps) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_mesh_props(self.ptr, id.0, props) };
        self.check(status)
    }

    pub fn remove_mesh(&mut self, id: EntityId) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_remove_mesh(self.ptr, id.0) };
        self.check(status)
    }

    pub fn physics_props(&self, id: EntityId) -> Result<PhysicsProps, EngineError> {
        let mut out = PhysicsProps::default();
        let status = unsafe { sys::onora_engine_get_physics(self.ptr, id.0, &mut out) };
        self.check(status)?;
        Ok(out)
    }

    pub fn set_physics_props(&mut self, id: EntityId, props: &PhysicsProps) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_physics(self.ptr, id.0, props) };
        self.check(status)
    }

    pub fn animation_props(&self, id: EntityId) -> Result<AnimationProps, EngineError> {
        let mut out = AnimationProps::default();
        let status = unsafe { sys::onora_engine_get_animation(self.ptr, id.0, &mut out) };
        self.check(status)?;
        Ok(out)
    }

    pub fn set_animation_props(&mut self, id: EntityId, props: &AnimationProps) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_animation(self.ptr, id.0, props) };
        self.check(status)
    }

    pub fn remove_animation(&mut self, id: EntityId) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_remove_animation(self.ptr, id.0) };
        self.check(status)
    }

    pub fn fog_volume_props(&self, id: EntityId) -> Result<FogVolumeProps, EngineError> {
        let mut out = FogVolumeProps::default();
        let status = unsafe { sys::onora_engine_get_fog_volume(self.ptr, id.0, &mut out) };
        self.check(status)?;
        Ok(out)
    }

    pub fn set_fog_volume_props(&mut self, id: EntityId, props: &FogVolumeProps) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_fog_volume(self.ptr, id.0, props) };
        self.check(status)
    }

    pub fn add_fog_volume(&mut self, name: &str, position: Vec3) -> Result<EntityId, EngineError> {
        let c_name = CString::new(name).map_err(|_| EngineError::InvalidString)?;
        let mut out_id: u64 = 0;
        let status = unsafe {
            sys::onora_engine_add_fog_volume(self.ptr, c_name.as_ptr(), position, &mut out_id)
        };
        self.check(status)?;
        Ok(EntityId(out_id))
    }

    pub fn camera_props(&self, id: EntityId) -> Result<CameraProps, EngineError> {
        let mut out = CameraProps::default();
        let status = unsafe { sys::onora_engine_get_camera(self.ptr, id.0, &mut out) };
        self.check(status)?;
        Ok(out)
    }

    pub fn set_camera_props(&mut self, id: EntityId, props: &CameraProps) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_set_camera(self.ptr, id.0, props) };
        self.check(status)
    }

    pub fn match_camera_to_preview(&mut self, id: EntityId) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_match_camera_to_preview(self.ptr, id.0) };
        self.check(status)
    }

    pub fn snap_preview_to_camera(&mut self, id: EntityId) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_snap_preview_to_camera(self.ptr, id.0) };
        self.check(status)
    }

    pub fn preview_camera_orbit(&mut self, dx_deg: f32, dy_deg: f32) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_preview_camera_orbit(self.ptr, dx_deg, dy_deg) };
        self.check(status)
    }

    pub fn preview_camera_pan(&mut self, dx: f32, dy: f32) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_preview_camera_pan(self.ptr, dx, dy) };
        self.check(status)
    }

    pub fn preview_camera_zoom(&mut self, delta: f32) -> Result<(), EngineError> {
        let status = unsafe { sys::onora_engine_preview_camera_zoom(self.ptr, delta) };
        self.check(status)
    }

    pub fn preview_camera_forward(&self, distance: f32) -> Result<Vec3, EngineError> {
        let mut out = Vec3::default();
        let status = unsafe { sys::onora_engine_preview_camera_forward(self.ptr, distance, &mut out) };
        self.check(status)?;
        Ok(out)
    }

    pub fn spawn_preset(&mut self, preset_kind: u32, position: Vec3) -> Result<EntityId, EngineError> {
        let mut out_id: u64 = 0;
        let status = unsafe { sys::onora_engine_spawn_preset(self.ptr, preset_kind, position, &mut out_id) };
        self.check(status)?;
        Ok(EntityId(out_id))
    }
}

#[cfg(feature = "linked")]
impl Drop for Engine {
    fn drop(&mut self) {
        if !self.ptr.is_null() {
            unsafe {
                sys::onora_engine_destroy(self.ptr);
            }
            self.ptr = ptr::null_mut();
        }
    }
}

#[cfg(not(feature = "linked"))]
impl Engine {
    pub fn new(_config: &EngineConfig) -> Result<Self, EngineError> {
        Err(EngineError::NotLinked)
    }
}
