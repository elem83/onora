// very experimental. a lot of stuff doesnt work.

mod builtin_tools;
mod gizmo_view;

use gizmo_view::{
    apply_axis_angle_rotation, build_gizmo_geometry, build_translation_plane_normal,
    gizmo_axes_world, hit_test_rotate_rings, intersect_ray_plane, intersect_ray_sphere,
    pick_entity_obb_distance, render_gizmo_canvas, render_profiler_graph, signed_angle_on_plane,
    vec3_add, vec3_dot, vec3_normalize, vec3_scale, vec3_sub, GizmoOverlayGeometry,
};
use gpui::{
    canvas, div, img, prelude::*, px, rgb, size, App, AppContext, Bounds, Context, FocusHandle,
    Focusable, FontWeight, ImageSource, KeyDownEvent, KeyUpEvent, MouseButton, MouseDownEvent,
    MouseMoveEvent, ObjectFit, Pixels, Point, Render, RenderImage, ScrollEvent, SharedString,
    Window, WindowBounds, WindowOptions,
};
use gpui_renderer_wgpu::{
    register_foreign_texture, unregister_foreign_texture, ForeignSurfaceKind,
    ForeignTextureDescriptor,
};
use image::{Frame, RgbaImage};
use onora_editor_core::gizmo::hit_test_axes_2d;
use onora_editor_core::{
    DockZone, GizmoAxis, GizmoMode, PanelDescriptor, PanelStatus, StateClock, ThemeTokens,
    ToolRegistry,
};
use onora_engine::{
    AnimationProps, CameraProps, Engine, EngineConfig, EntityId, Environment, FogVolumeProps,
    FrameStats, LightProps, MeshProps, PhysicsProps, Ray, SurfaceKind, Transform, Vec2, Vec3,
};
use std::cell::Cell;
use std::collections::HashSet;
use std::path::Path;
use std::rc::Rc;
use std::sync::Arc;
use std::time::Instant;

const FRAME_HISTORY_LEN: usize = 120;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum SelectionKind {
    None,
    Entity,
    Light,
    Camera,
    SunLight,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum AssetKind {
    Scene,
    Mesh,
    Material,
    MaterialInstance,
    Texture,
    Prefab,
}

#[derive(Clone, Debug)]
struct AssetEntry {
    name: String,
    path: String,
    kind: AssetKind,
}

#[derive(Clone, Debug)]
struct CachedEntity {
    id: EntityId,
    name: String,
    mesh_asset: String,
    transform: Transform,
    visible: bool,
    cast_shadows: bool,
    has_mesh: bool,
    has_light: bool,
    has_camera: bool,
    has_fog_volume: bool,
    has_animation: bool,
    has_rigid_body: bool,
}

#[derive(Clone, Debug)]
struct TransformEdit {
    label: String,
    entity_id: EntityId,
    before: Transform,
    after: Transform,
}

#[derive(Clone, Copy, Debug)]
enum CameraDragMode {
    Orbit,
    Pan,
}

#[derive(Clone, Copy, Debug)]
struct ActiveGizmoDrag {
    entity_id: EntityId,
    axis: GizmoAxis,
    mode: GizmoMode,
    start_transform: Transform,
    latest_transform: Transform,
    axis_dir: Vec3,
    plane_normal: Vec3,
    start_hit: Vec3,
    start_rot_vec: Vec3,
    world_len: f32,
    snap_step: f32,
}

struct EditorApp {
    focus_handle: FocusHandle,
    pressed_keys: HashSet<String>,
    right_mouse_down: bool,
    preview_cam_speed: f32,
    theme: ThemeTokens,
    registry: ToolRegistry,
    clock: StateClock,
    undo_history: Vec<TransformEdit>,
    redo_history: Vec<TransformEdit>,
    engine: Option<Engine>,
    scene_name: String,
    entities: Vec<CachedEntity>,
    selection_kind: SelectionKind,
    selected_entity: Option<EntityId>,
    gizmo_mode: GizmoMode,
    gizmo_local: bool,
    snap_enabled: bool,
    active_left: &'static str,
    active_center: &'static str,
    active_right: &'static str,
    active_bottom: &'static str,
    palette_open: bool,
    add_menu_open: bool,
    playing: bool,
    preview_paused: bool,
    status_note: SharedString,
    engine_error: Option<String>,
    assets_list: Vec<AssetEntry>,
    asset_filter: usize,
    frame_stats: Option<FrameStats>,
    frame_history: Vec<f32>,
    frame_history_index: usize,
    smoothed_frame_ms: f32,
    environment: Environment,
    selected_light: Option<LightProps>,
    selected_physics: Option<PhysicsProps>,
    selected_animation: Option<AnimationProps>,
    selected_fog: Option<FogVolumeProps>,
    selected_camera: Option<CameraProps>,
    viewport_image: Arc<RenderImage>,
    viewport_surface_generation: u64,
    viewport_surface_ready: bool,
    viewport_error: Option<String>,
    viewport_dirty: bool,
    viewport_bounds: Rc<Cell<Bounds<Pixels>>>,
    cached_gizmo_geom: Option<GizmoOverlayGeometry>,
    last_frame_instant: Instant,
    active_drag: Option<ActiveGizmoDrag>,
    camera_drag: Option<(CameraDragMode, Point<Pixels>)>,
    hovered_axis: GizmoAxis,
}

impl Drop for EditorApp {
    fn drop(&mut self) {
        unregister_foreign_texture(self.viewport_image.id);
    }
}

impl EditorApp {
    fn scan_assets_dir() -> Vec<AssetEntry> {
        let mut out = Vec::new();
        let mut stack = vec![std::path::PathBuf::from("assets")];
        while let Some(dir) = stack.pop() {
            let Ok(entries) = std::fs::read_dir(&dir) else {
                continue;
            };
            for entry in entries.flatten() {
                let path = entry.path();
                if path.is_dir() {
                    if stack.len() < 64 {
                        stack.push(path);
                    }
                    continue;
                }
                let Some(fname) = path.file_name().and_then(|s| s.to_str()) else {
                    continue;
                };
                if fname == "input.json" {
                    continue;
                }
                let ext = path
                    .extension()
                    .and_then(|s| s.to_str())
                    .unwrap_or("")
                    .to_ascii_lowercase();
                let kind = if fname.ends_with(".material_instance.json") {
                    AssetKind::MaterialInstance
                } else if fname.ends_with(".material.json") {
                    AssetKind::Material
                } else if fname.ends_with(".scene.json") {
                    AssetKind::Scene
                } else if fname.ends_with(".prefab.json") {
                    AssetKind::Prefab
                } else if ext == "gltf" || ext == "glb" {
                    AssetKind::Mesh
                } else if matches!(
                    ext.as_str(),
                    "png" | "jpg" | "jpeg" | "tga" | "bmp" | "webp"
                ) {
                    AssetKind::Texture
                } else {
                    continue;
                };
                out.push(AssetEntry {
                    name: fname.to_owned(),
                    path: path.display().to_string(),
                    kind,
                });
            }
        }
        out.sort_by(|a, b| {
            (a.kind as u8)
                .cmp(&(b.kind as u8))
                .then_with(|| a.name.cmp(&b.name))
        });
        out
    }

    fn make_viewport_image() -> Arc<RenderImage> {
        let backing = RgbaImage::from_pixel(1, 1, image::Rgba([0, 0, 0, 255]));
        Arc::new(RenderImage::new(vec![Frame::new(backing)]))
    }

    fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        let focus_handle = cx.focus_handle();
        window.focus(&focus_handle, cx);
        let theme = ThemeTokens::load_from_file(Path::new("assets/design-tokens.json"));
        let registry = builtin_tools::build_default_registry();
        let config = EngineConfig::default();
        let (engine, engine_error, status_note) = match Engine::new(&config) {
            Ok(eng) => (
                Some(eng),
                None,
                SharedString::from("Connected to onora_capi with adopted Vulkan context"),
            ),
            Err(err) => {
                let msg = err.to_string();
                (
                    None,
                    Some(msg.clone()),
                    SharedString::from(format!("Engine offline: {msg}")),
                )
            }
        };

        let mut app = Self {
            focus_handle,
            pressed_keys: HashSet::new(),
            right_mouse_down: false,
            preview_cam_speed: 5.0,
            theme,
            registry,
            clock: StateClock::default(),
            undo_history: Vec::new(),
            redo_history: Vec::new(),
            engine,
            scene_name: String::from("Scene"),
            entities: Vec::new(),
            selection_kind: SelectionKind::None,
            selected_entity: None,
            gizmo_mode: GizmoMode::Move,
            gizmo_local: false,
            snap_enabled: false,
            active_left: "core.hierarchy",
            active_center: "core.viewport",
            active_right: "core.inspector",
            active_bottom: "core.assets",
            palette_open: false,
            add_menu_open: false,
            playing: false,
            preview_paused: false,
            status_note,
            engine_error,
            assets_list: Self::scan_assets_dir(),
            asset_filter: 0,
            frame_stats: None,
            frame_history: vec![0.0; FRAME_HISTORY_LEN],
            frame_history_index: 0,
            smoothed_frame_ms: 0.0,
            environment: Environment::default(),
            selected_light: None,
            selected_physics: None,
            selected_animation: None,
            selected_fog: None,
            selected_camera: None,
            viewport_image: Self::make_viewport_image(),
            viewport_surface_generation: 0,
            viewport_surface_ready: false,
            viewport_error: None,
            viewport_dirty: true,
            viewport_bounds: Rc::new(Cell::new(Bounds::default())),
            cached_gizmo_geom: None,
            last_frame_instant: Instant::now(),
            active_drag: None,
            camera_drag: None,
            hovered_axis: GizmoAxis::None,
        };
        app.sync_from_engine(true);
        app.sync_selected_inspector_props();
        app.sync_viewport_surface();
        app.start_frame_loop(cx);
        app
    }

    fn start_frame_loop(&mut self, cx: &mut Context<Self>) {
        cx.spawn(async move |this, cx| {
            loop {
                let interval = match this.read_with(cx, |app, _| {
                    if app.playing
                        || app.viewport_dirty
                        || app.active_drag.is_some()
                        || app.camera_drag.is_some()
                    {
                        std::time::Duration::from_millis(1)
                    } else if app.active_bottom == "core.profiler" {
                        std::time::Duration::from_millis(16)
                    } else {
                        app.clock.poll_interval()
                    }
                }) {
                    Ok(d) => d,
                    Err(_) => break,
                };
                cx.background_executor().timer(interval).await;
                let alive = this.update(cx, |app, cx| {
                    if app.tick_frame() {
                        cx.notify();
                    }
                });
                if alive.is_err() {
                    break;
                }
            }
        })
        .detach();
    }

    fn record_frame_time(&mut self, ms: f32) {
        let clamped = ms.clamp(0.0, 200.0);
        if self.smoothed_frame_ms <= 0.001 {
            self.smoothed_frame_ms = clamped;
        } else {
            self.smoothed_frame_ms = self.smoothed_frame_ms * 0.85 + clamped * 0.15;
        }
        if !self.frame_history.is_empty() {
            let idx = self.frame_history_index % self.frame_history.len();
            self.frame_history[idx] = self.smoothed_frame_ms;
            self.frame_history_index = (idx + 1) % self.frame_history.len();
        }
    }

    fn sync_engine_viewport_size(&mut self) -> bool {
        let b = self.viewport_bounds.get();
        let w = b.size.width.as_f32().round().max(0.0) as u32;
        let h = b.size.height.as_f32().round().max(0.0) as u32;
        if w < 64 || h < 64 {
            return false;
        }
        let (ew, eh) = self.engine_extent();
        if ew as u32 == w && eh as u32 == h {
            return false;
        }
        let Some(engine) = self.engine.as_mut() else {
            return false;
        };
        if engine.resize(w, h).is_ok() {
            self.refresh_frame_stats();
            self.viewport_dirty = true;
            return true;
        }
        false
    }

    fn tick_frame(&mut self) -> bool {
        let now = Instant::now();
        let raw_dt = (now - self.last_frame_instant).as_secs_f32();
        let dt = raw_dt.clamp(0.0, 0.1);
        self.last_frame_instant = now;

        let mut changed = false;
        let profiler_visible = self.active_bottom == "core.profiler";

        if self.sync_engine_viewport_size() {
            changed = true;
        }

        if self.playing {
            if let Some(engine) = self.engine.as_mut() {
                if let Err(err) = engine.step(dt, true) {
                    self.status_note = SharedString::from(format!("Step error: {err}"));
                    self.playing = false;
                    changed = true;
                } else {
                    self.viewport_dirty = true;
                    changed = true;
                }
            }
        } else if self.right_mouse_down && !self.pressed_keys.is_empty() {
            let boost = if self.pressed_keys.contains("shift") {
                2.5
            } else {
                1.0
            };
            let speed = self.preview_cam_speed * boost * dt;
            let mut fwd = 0.0f32;
            let mut strafe = 0.0f32;
            let mut up = 0.0f32;
            if self.pressed_keys.contains("w") {
                fwd += speed;
            }
            if self.pressed_keys.contains("s") {
                fwd -= speed;
            }
            if self.pressed_keys.contains("d") {
                strafe += speed;
            }
            if self.pressed_keys.contains("a") {
                strafe -= speed;
            }
            if self.pressed_keys.contains("e") {
                up += speed;
            }
            if self.pressed_keys.contains("q") {
                up -= speed;
            }
            if fwd != 0.0 || strafe != 0.0 || up != 0.0 {
                if let Some(engine) = self.engine.as_mut() {
                    if fwd != 0.0 {
                        let _ = engine.preview_camera_zoom(fwd);
                    }
                    if strafe != 0.0 || up != 0.0 {
                        let _ = engine.preview_camera_pan(-strafe, up);
                    }
                }
                self.viewport_dirty = true;
                changed = true;
            }
        }

        if self.sync_from_engine(false) {
            self.viewport_dirty = true;
            changed = true;
        }

        if !self.preview_paused
            && (self.viewport_dirty
                || self.playing
                || self.active_drag.is_some()
                || self.camera_drag.is_some())
        {
            let render_start = Instant::now();
            if self.render_viewport_frame(dt) {
                let render_ms = render_start.elapsed().as_secs_f32() * 1000.0;
                self.record_frame_time(render_ms);
                self.refresh_frame_stats();
                self.cached_gizmo_geom = self.current_gizmo_geometry();
                changed = true;
            }
            self.viewport_dirty = false;
        } else if profiler_visible {
            self.record_frame_time(raw_dt * 1000.0);
            changed = true;
        }

        changed
    }

    fn refresh_frame_stats(&mut self) {
        if let Some(engine) = self.engine.as_ref() {
            self.frame_stats = engine.frame_stats().ok();
        }
    }

    fn render_viewport_frame(&mut self, dt: f32) -> bool {
        let Some(engine) = self.engine.as_mut() else {
            return false;
        };
        if let Err(err) = engine.render_frame(dt) {
            self.viewport_surface_ready = false;
            self.viewport_error = Some(err.to_string());
            return true;
        }
        self.sync_viewport_surface();
        true
    }

    fn engine_extent(&self) -> (f32, f32) {
        if let Some(s) = self.frame_stats {
            if s.viewport_width > 0 && s.viewport_height > 0 {
                return (s.viewport_width as f32, s.viewport_height as f32);
            }
        }
        (1280.0, 720.0)
    }

    fn window_pos_to_vp_local(&self, pos: Point<Pixels>) -> Option<Vec2> {
        let b = self.viewport_bounds.get();
        let w = b.size.width.as_f32();
        let h = b.size.height.as_f32();
        if w <= 4.0 || h <= 4.0 {
            return None;
        }
        Some(Vec2 {
            x: pos.x.as_f32() - b.origin.x.as_f32(),
            y: pos.y.as_f32() - b.origin.y.as_f32(),
        })
    }

    fn vp_local_to_engine_px(&self, local: Vec2) -> Option<Vec2> {
        let b = self.viewport_bounds.get();
        let w = b.size.width.as_f32();
        let h = b.size.height.as_f32();
        if w <= 4.0 || h <= 4.0 {
            return None;
        }
        let (ew, eh) = self.engine_extent();
        Some(Vec2 {
            x: local.x * ew / w,
            y: local.y * eh / h,
        })
    }

    fn current_gizmo_geometry(&self) -> Option<GizmoOverlayGeometry> {
        if self.playing || self.gizmo_mode == GizmoMode::Select {
            return None;
        }
        let engine = self.engine.as_ref()?;
        let sel = self.selected()?;
        if !matches!(self.selection_kind, SelectionKind::Entity | SelectionKind::Light) {
            return None;
        }
        let b = self.viewport_bounds.get();
        let vp_w = b.size.width.as_f32();
        let vp_h = b.size.height.as_f32();
        let (ew, eh) = self.engine_extent();
        let effective_mode = if self.selection_kind == SelectionKind::Light {
            GizmoMode::Move
        } else {
            self.gizmo_mode
        };
        build_gizmo_geometry(
            engine,
            sel.transform.position,
            sel.transform.rotation_deg,
            effective_mode,
            self.gizmo_local,
            vp_w,
            vp_h,
            ew,
            eh,
        )
    }

    fn pick_entity_by_ray(&self, ray: Ray) -> Option<(SelectionKind, EntityId)> {
        let mut best: Option<(f32, SelectionKind, EntityId)> = None;
        for entity in &self.entities {
            if entity.has_camera && !entity.has_mesh {
                continue;
            }
            if entity.has_light && !entity.has_mesh {
                if let Some(t) = intersect_ray_sphere(
                    ray.origin,
                    ray.direction,
                    entity.transform.position,
                    0.35,
                ) {
                    if best.is_none_or(|(bt, _, _)| t < bt) {
                        best = Some((t, SelectionKind::Light, entity.id));
                    }
                }
                continue;
            }
            if !entity.has_mesh && !entity.has_rigid_body {
                if let Some(t) = intersect_ray_sphere(
                    ray.origin,
                    ray.direction,
                    entity.transform.position,
                    0.35,
                ) {
                    if best.is_none_or(|(bt, _, _)| t < bt) {
                        best = Some((t, SelectionKind::Entity, entity.id));
                    }
                }
                continue;
            }
            if let Some(dist) = pick_entity_obb_distance(
                ray.origin,
                ray.direction,
                entity.transform.position,
                entity.transform.rotation_deg,
                entity.transform.scale,
            ) {
                if best.is_none_or(|(bt, _, _)| dist < bt) {
                    best = Some((dist, SelectionKind::Entity, entity.id));
                }
            }
        }
        best.map(|(_, k, id)| (k, id))
    }

    fn hit_test_gizmo(&self, local: Vec2) -> Option<(GizmoAxis, GizmoOverlayGeometry)> {
        let geom = self.current_gizmo_geometry()?;
        let b = self.viewport_bounds.get();
        let bw = b.size.width.as_f32();
        let bh = b.size.height.as_f32();
        if bw <= 1.0 || bh <= 1.0 {
            return None;
        }
        let to_px = |u: Vec2| Vec2 { x: u.x * bw, y: u.y * bh };
        let px_geom = GizmoOverlayGeometry {
            origin: to_px(geom.origin),
            x_tip: to_px(geom.x_tip),
            y_tip: to_px(geom.y_tip),
            z_tip: to_px(geom.z_tip),
            world_len: geom.world_len,
            ring_x: geom.ring_x.iter().copied().map(to_px).collect(),
            ring_y: geom.ring_y.iter().copied().map(to_px).collect(),
            ring_z: geom.ring_z.iter().copied().map(to_px).collect(),
        };
        let effective_mode = if self.selection_kind == SelectionKind::Light {
            GizmoMode::Move
        } else {
            self.gizmo_mode
        };
        let axis = match effective_mode {
            GizmoMode::Select => GizmoAxis::None,
            GizmoMode::Rotate => hit_test_rotate_rings(local, &px_geom, 14.0),
            GizmoMode::Move | GizmoMode::Scale => {
                hit_test_axes_2d(local, px_geom.origin, px_geom.x_tip, px_geom.y_tip, px_geom.z_tip, 14.0)
            }
        };
        if axis == GizmoAxis::None {
            None
        } else {
            Some((axis, geom))
        }
    }

    fn on_viewport_mouse_down(
        &mut self,
        event: &MouseDownEvent,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        window.focus(&self.focus_handle, cx);
        if event.button == MouseButton::Right {
            self.right_mouse_down = true;
            self.camera_drag = Some((CameraDragMode::Orbit, event.position));
            return;
        }
        if event.button == MouseButton::Middle {
            self.camera_drag = Some((CameraDragMode::Pan, event.position));
            return;
        }
        if event.button != MouseButton::Left {
            return;
        }
        let Some(local) = self.window_pos_to_vp_local(event.position) else {
            return;
        };
        let Some(engine_px) = self.vp_local_to_engine_px(local) else {
            return;
        };
        let Some(engine) = self.engine.as_ref() else {
            return;
        };
        let Ok(ray) = engine.screen_point_to_ray(engine_px) else {
            return;
        };
        if !self.playing && self.gizmo_mode != GizmoMode::Select {
            if let Some(sel) = self.selected().cloned() {
                if let Some((axis, geom)) = self.hit_test_gizmo(local) {
                    let effective_mode = if self.selection_kind == SelectionKind::Light {
                        GizmoMode::Move
                    } else {
                        self.gizmo_mode
                    };
                    let snap_step = if self.snap_enabled {
                        match effective_mode {
                            GizmoMode::Rotate => 15.0,
                            _ => 0.25,
                        }
                    } else {
                        0.0
                    };
                    let (ax, ay, az) = gizmo_axes_world(
                        self.gizmo_local && effective_mode != GizmoMode::Scale,
                        sel.transform.rotation_deg,
                    );
                    let axis_dir = match axis {
                        GizmoAxis::X => ax,
                        GizmoAxis::Y => ay,
                        GizmoAxis::Z => az,
                        GizmoAxis::None => return,
                    };
                    let plane_normal = if effective_mode == GizmoMode::Rotate {
                        axis_dir
                    } else {
                        build_translation_plane_normal(axis_dir, sel.transform.position, ray.origin)
                    };
                    let start_hit = intersect_ray_plane(
                        ray.origin,
                        ray.direction,
                        sel.transform.position,
                        plane_normal,
                    )
                    .unwrap_or(sel.transform.position);
                    let start_rot_vec =
                        vec3_normalize(vec3_sub(start_hit, sel.transform.position));
                    self.active_drag = Some(ActiveGizmoDrag {
                        entity_id: sel.id,
                        axis,
                        mode: effective_mode,
                        start_transform: sel.transform,
                        latest_transform: sel.transform,
                        axis_dir,
                        plane_normal,
                        start_hit,
                        start_rot_vec,
                        world_len: geom.world_len.max(0.25),
                        snap_step,
                    });
                    self.hovered_axis = axis;
                    cx.notify();
                    return;
                }
            }
        }
        if let Some((kind, picked)) = self.pick_entity_by_ray(ray) {
            self.select(kind, Some(picked));
            self.viewport_dirty = true;
            cx.notify();
        }
    }

    fn on_viewport_mouse_move(&mut self, event: &MouseMoveEvent, cx: &mut Context<Self>) {
        if let Some((mode, last_pos)) = self.camera_drag {
            let dx = event.position.x.as_f32() - last_pos.x.as_f32();
            let dy = event.position.y.as_f32() - last_pos.y.as_f32();
            if dx.abs() > 0.0 || dy.abs() > 0.0 {
                if let Some(engine) = self.engine.as_mut() {
                    match mode {
                        CameraDragMode::Orbit => {
                            let _ = engine.preview_camera_orbit(dx * 0.22, -dy * 0.22);
                        }
                        CameraDragMode::Pan => {
                            let _ = engine.preview_camera_pan(dx * 0.012, dy * 0.012);
                        }
                    }
                }
                self.camera_drag = Some((mode, event.position));
                self.viewport_dirty = true;
                if !self.preview_paused {
                    let render_start = Instant::now();
                    if self.render_viewport_frame(0.016) {
                        self.record_frame_time(render_start.elapsed().as_secs_f32() * 1000.0);
                        self.cached_gizmo_geom = self.current_gizmo_geometry();
                    }
                    self.viewport_dirty = false;
                    cx.notify();
                }
            }
            return;
        }
        let Some(local) = self.window_pos_to_vp_local(event.position) else {
            return;
        };
        if let Some(drag) = self.active_drag {
            let Some(engine_px) = self.vp_local_to_engine_px(local) else {
                return;
            };
            let Some(engine) = self.engine.as_ref() else {
                return;
            };
            let Ok(ray) = engine.screen_point_to_ray(engine_px) else {
                return;
            };
            let Some(hit) = intersect_ray_plane(
                ray.origin,
                ray.direction,
                drag.start_transform.position,
                drag.plane_normal,
            ) else {
                return;
            };
            let mut next = drag.start_transform;
            match drag.mode {
                GizmoMode::Move => {
                    let mut delta = vec3_dot(vec3_sub(hit, drag.start_hit), drag.axis_dir);
                    if drag.snap_step > 0.0 {
                        delta = (delta / drag.snap_step).round() * drag.snap_step;
                    }
                    next.position = vec3_add(drag.start_transform.position, vec3_scale(drag.axis_dir, delta));
                }
                GizmoMode::Scale => {
                    let mut delta =
                        vec3_dot(vec3_sub(hit, drag.start_hit), drag.axis_dir) / drag.world_len;
                    if drag.snap_step > 0.0 {
                        delta = (delta / drag.snap_step).round() * drag.snap_step;
                    }
                    let factor = (1.0 + delta).max(0.01);
                    match drag.axis {
                        GizmoAxis::X => next.scale.x = drag.start_transform.scale.x * factor,
                        GizmoAxis::Y => next.scale.y = drag.start_transform.scale.y * factor,
                        GizmoAxis::Z => next.scale.z = drag.start_transform.scale.z * factor,
                        GizmoAxis::None => {}
                    }
                }
                GizmoMode::Rotate => {
                    let cur_vec = vec3_sub(hit, drag.start_transform.position);
                    let mut deg =
                        signed_angle_on_plane(drag.start_rot_vec, cur_vec, drag.plane_normal)
                            .to_degrees();
                    if drag.snap_step > 0.0 {
                        deg = (deg / drag.snap_step).round() * drag.snap_step;
                    }
                    next.rotation_deg = apply_axis_angle_rotation(
                        drag.start_transform.rotation_deg,
                        drag.axis_dir,
                        deg.to_radians(),
                    );
                }
                GizmoMode::Select => {}
            }
            if let Some(engine) = self.engine.as_mut() {
                if engine.set_transform(drag.entity_id, &next).is_ok() {
                    if let Some(active) = self.active_drag.as_mut() {
                        active.latest_transform = next;
                    }
                    if let Some(ent) = self.entities.iter_mut().find(|e| e.id == drag.entity_id) {
                        ent.transform = next;
                    }
                    self.viewport_dirty = true;
                    if !self.preview_paused {
                        let render_start = Instant::now();
                        if self.render_viewport_frame(0.016) {
                            self.record_frame_time(render_start.elapsed().as_secs_f32() * 1000.0);
                            self.cached_gizmo_geom = self.current_gizmo_geometry();
                        }
                        self.viewport_dirty = false;
                    }
                    cx.notify();
                }
            }
            return;
        }
        if !self.playing && self.gizmo_mode != GizmoMode::Select {
            let new_hover = self
                .hit_test_gizmo(local)
                .map(|(a, _)| a)
                .unwrap_or(GizmoAxis::None);
            if new_hover != self.hovered_axis {
                self.hovered_axis = new_hover;
                cx.notify();
            }
        }
    }

    fn on_viewport_mouse_up(&mut self, button: MouseButton, cx: &mut Context<Self>) {
        if button == MouseButton::Right {
            self.right_mouse_down = false;
        }
        self.camera_drag = None;
        if let Some(drag) = self.active_drag.take() {
            if drag.latest_transform != drag.start_transform {
                self.redo_history.clear();
                let label = match drag.mode {
                    GizmoMode::Move => "Move Entity",
                    GizmoMode::Rotate => "Rotate Entity",
                    GizmoMode::Scale => "Scale Entity",
                    GizmoMode::Select => "Select Entity",
                };
                self.undo_history.push(TransformEdit {
                    label: label.to_owned(),
                    entity_id: drag.entity_id,
                    before: drag.start_transform,
                    after: drag.latest_transform,
                });
                self.status_note = SharedString::from(format!("Committed {label}"));
            }
            self.viewport_dirty = true;
            self.sync_from_engine(true);
            cx.notify();
        }
    }

    fn on_viewport_scroll(&mut self, event: &ScrollEvent, cx: &mut Context<Self>) {
        let delta_y = event.delta.pixel_delta(px(16.0)).y.as_f32();
        if delta_y.abs() < 0.01 {
            return;
        }
        if self.right_mouse_down {
            self.preview_cam_speed =
                (self.preview_cam_speed + delta_y.signum() * 0.6).clamp(0.5, 25.0);
            self.status_note =
                SharedString::from(format!("Camera speed: {:.1}", self.preview_cam_speed));
            cx.notify();
            return;
        }
        if let Some(engine) = self.engine.as_mut() {
            let _ = engine.preview_camera_zoom(delta_y * 0.025);
        }
        self.viewport_dirty = true;
        if !self.preview_paused {
            let render_start = Instant::now();
            if self.render_viewport_frame(0.016) {
                self.record_frame_time(render_start.elapsed().as_secs_f32() * 1000.0);
                self.cached_gizmo_geom = self.current_gizmo_geometry();
            }
            self.viewport_dirty = false;
            cx.notify();
        }
    }

    fn on_key_up(&mut self, event: &KeyUpEvent) {
        let key = event.keystroke.key.to_ascii_lowercase();
        self.pressed_keys.remove(&key);
    }

    fn rotate_selected_yaw(&mut self, step_deg: f32) {
        if self.selection_kind != SelectionKind::Entity {
            return;
        }
        let Some(sel) = self.selected().cloned() else {
            return;
        };
        let mut next = sel.transform;
        next.rotation_deg.y += step_deg;
        self.apply_transform_edit(sel.id, next, "Rotate Entity");
    }

    fn on_key_down(&mut self, event: &KeyDownEvent, cx: &mut Context<Self>) {
        let key = event.keystroke.key.to_ascii_lowercase();
        self.pressed_keys.insert(key.clone());
        let ctrl = event.keystroke.modifiers.control || event.keystroke.modifiers.platform;
        let shift = event.keystroke.modifiers.shift;
        if ctrl {
            match key.as_str() {
                "z" => {
                    if shift {
                        self.redo_last();
                    } else {
                        self.undo_last();
                    }
                    cx.notify();
                }
                "y" => {
                    self.redo_last();
                    cx.notify();
                }
                "s" => {
                    self.run_command("scene.save");
                    cx.notify();
                }
                "r" => {
                    self.run_command("scene.reload");
                    cx.notify();
                }
                "d" => {
                    self.duplicate_selected();
                    cx.notify();
                }
                "k" => {
                    self.palette_open = !self.palette_open;
                    cx.notify();
                }
                _ => {}
            }
            return;
        }
        if self.playing || self.right_mouse_down {
            return;
        }
        match key.as_str() {
            "q" => {
                self.gizmo_mode = GizmoMode::Select;
                self.cached_gizmo_geom = self.current_gizmo_geometry();
                cx.notify();
            }
            "w" => {
                self.gizmo_mode = GizmoMode::Move;
                self.cached_gizmo_geom = self.current_gizmo_geometry();
                cx.notify();
            }
            "e" => {
                self.gizmo_mode = GizmoMode::Rotate;
                self.cached_gizmo_geom = self.current_gizmo_geometry();
                cx.notify();
            }
            "r" => {
                self.gizmo_mode = GizmoMode::Scale;
                self.cached_gizmo_geom = self.current_gizmo_geometry();
                cx.notify();
            }
            "[" => {
                let step = if shift { 90.0 } else { 15.0 };
                self.rotate_selected_yaw(-step);
                cx.notify();
            }
            "]" => {
                let step = if shift { 90.0 } else { 15.0 };
                self.rotate_selected_yaw(step);
                cx.notify();
            }
            "f" => {
                self.run_command("scene.focus");
                cx.notify();
            }
            "delete" | "backspace" => {
                self.run_command("edit.delete");
                cx.notify();
            }
            "escape" => {
                self.palette_open = false;
                self.add_menu_open = false;
                cx.notify();
            }
            _ => {}
        }
    }

    fn sync_viewport_surface(&mut self) {
        let Some(engine) = self.engine.as_mut() else {
            self.viewport_surface_ready = false;
            return;
        };
        match engine.export_surface() {
            Ok(handle) => {
                let kind = match handle.kind {
                    k if k == SurfaceKind::LinuxDmaBuf as i32 => ForeignSurfaceKind::LinuxDmaBuf,
                    k if k == SurfaceKind::MacIosurface as i32 => ForeignSurfaceKind::MacIoSurface,
                    k if k == SurfaceKind::Win32Handle as i32 => ForeignSurfaceKind::Win32Handle,
                    _ => ForeignSurfaceKind::None,
                };
                if kind == ForeignSurfaceKind::None || handle.width == 0 || handle.height == 0 {
                    self.viewport_surface_ready = false;
                    self.viewport_error = Some(String::from("Exported surface handle is empty"));
                    return;
                }
                if self.viewport_surface_generation != handle.generation {
                    register_foreign_texture(
                        self.viewport_image.id,
                        ForeignTextureDescriptor {
                            kind,
                            width: handle.width,
                            height: handle.height,
                            format: handle.format,
                            stride: handle.stride,
                            offset: handle.offset,
                            modifier: handle.modifier,
                            native_handle: handle.native_handle,
                            sync_handle: handle.sync_handle,
                            generation: handle.generation,
                        },
                    );
                    self.viewport_surface_generation = handle.generation;
                }
                self.viewport_surface_ready = true;
                self.viewport_error = None;
            }
            Err(err) => {
                self.viewport_surface_ready = false;
                self.viewport_error = Some(err.to_string());
            }
        }
    }

    fn select(&mut self, kind: SelectionKind, id: Option<EntityId>) {
        self.selection_kind = kind;
        self.selected_entity = id;
        self.sync_selected_inspector_props();
        self.cached_gizmo_geom = self.current_gizmo_geometry();
    }

    fn sync_selected_inspector_props(&mut self) {
        self.selected_light = None;
        self.selected_physics = None;
        self.selected_animation = None;
        self.selected_fog = None;
        self.selected_camera = None;

        let Some(engine) = self.engine.as_ref() else {
            return;
        };
        if let Ok(env) = engine.environment() {
            self.environment = env;
        }
        match self.selection_kind {
            SelectionKind::Light => {
                if let Some(id) = self.selected_entity {
                    self.selected_light = engine.light_props(id).ok();
                }
            }
            SelectionKind::Entity => {
                if let Some(id) = self.selected_entity {
                    self.selected_physics = engine.physics_props(id).ok();
                    self.selected_animation = engine.animation_props(id).ok();
                    self.selected_fog = engine.fog_volume_props(id).ok();
                }
            }
            SelectionKind::Camera => {
                if let Some(cam) = self.entities.iter().find(|e| e.has_camera) {
                    self.selected_camera = engine.camera_props(cam.id).ok();
                }
            }
            SelectionKind::SunLight | SelectionKind::None => {}
        }
    }

    fn sync_from_engine(&mut self, force: bool) -> bool {
        let Some(engine) = self.engine.as_mut() else {
            return false;
        };
        let current_gen = engine.state_generation();
        if !force && !self.clock.observe(current_gen) {
            return false;
        }
        self.clock.observe(current_gen);
        if let Ok(name) = engine.scene_name() {
            self.scene_name = name;
        }
        if let Ok(env) = engine.environment() {
            self.environment = env;
        }
        match engine.entities_snapshot() {
            Ok(snapshot) => {
                self.entities.clear();
                self.entities.reserve(snapshot.len());
                for view in snapshot.iter() {
                    self.entities.push(CachedEntity {
                        id: view.id,
                        name: view.name.to_owned(),
                        mesh_asset: view.mesh_asset.to_owned(),
                        transform: view.transform,
                        visible: view.visible,
                        cast_shadows: view.cast_shadows,
                        has_mesh: view.has_mesh,
                        has_light: view.has_light,
                        has_camera: view.has_camera,
                        has_fog_volume: view.has_fog_volume,
                        has_animation: view.has_animation,
                        has_rigid_body: view.has_rigid_body,
                    });
                }
                if let Some(sel) = self.selected_entity {
                    if matches!(self.selection_kind, SelectionKind::Entity | SelectionKind::Light)
                        && !self.entities.iter().any(|e| e.id == sel)
                    {
                        self.selected_entity = self.entities.first().map(|e| e.id);
                        self.selection_kind = if self.selected_entity.is_some() {
                            SelectionKind::Entity
                        } else {
                            SelectionKind::None
                        };
                    }
                } else if self.selection_kind == SelectionKind::None {
                    if let Some(first) = self.entities.iter().find(|e| !e.has_camera && !e.has_light)
                    {
                        self.selected_entity = Some(first.id);
                        self.selection_kind = SelectionKind::Entity;
                    }
                }
                self.sync_selected_inspector_props();
                true
            }
            Err(err) => {
                self.status_note = SharedString::from(format!("Snapshot failed: {err}"));
                false
            }
        }
    }

    fn selected(&self) -> Option<&CachedEntity> {
        let id = self.selected_entity?;
        self.entities.iter().find(|e| e.id == id)
    }

    fn apply_transform_edit(&mut self, id: EntityId, after: Transform, label: &str) {
        let Some(before) = self.entities.iter().find(|e| e.id == id).map(|e| e.transform) else {
            return;
        };
        let Some(engine) = self.engine.as_mut() else {
            return;
        };
        if let Err(err) = engine.set_transform(id, &after) {
            self.status_note = SharedString::from(format!("Transform edit failed: {err}"));
            return;
        }
        self.redo_history.clear();
        self.undo_history.push(TransformEdit {
            label: label.to_owned(),
            entity_id: id,
            before,
            after,
        });
        self.viewport_dirty = true;
        self.sync_from_engine(true);
    }

    fn apply_environment(&mut self, next: Environment) {
        self.environment = next;
        if let Some(engine) = self.engine.as_mut() {
            if let Err(err) = engine.set_environment(&next) {
                self.status_note = SharedString::from(format!("Env error: {err}"));
                return;
            }
            self.viewport_dirty = true;
        }
    }

    fn apply_light_props(&mut self, id: EntityId, next: LightProps) {
        self.selected_light = Some(next);
        if let Some(engine) = self.engine.as_mut() {
            if let Err(err) = engine.set_light_props(id, &next) {
                self.status_note = SharedString::from(format!("Light error: {err}"));
                return;
            }
            self.viewport_dirty = true;
        }
    }

    fn apply_physics_props(&mut self, id: EntityId, next: PhysicsProps) {
        self.selected_physics = Some(next);
        if let Some(engine) = self.engine.as_mut() {
            if let Err(err) = engine.set_physics_props(id, &next) {
                self.status_note = SharedString::from(format!("Physics error: {err}"));
                return;
            }
            self.sync_from_engine(true);
        }
    }

    fn apply_animation_props(&mut self, id: EntityId, next: AnimationProps) {
        self.selected_animation = Some(next);
        if let Some(engine) = self.engine.as_mut() {
            if let Err(err) = engine.set_animation_props(id, &next) {
                self.status_note = SharedString::from(format!("Animation error: {err}"));
                return;
            }
            self.viewport_dirty = true;
            self.sync_from_engine(true);
        }
    }

    fn apply_fog_props(&mut self, id: EntityId, next: FogVolumeProps) {
        self.selected_fog = Some(next);
        if let Some(engine) = self.engine.as_mut() {
            if let Err(err) = engine.set_fog_volume_props(id, &next) {
                self.status_note = SharedString::from(format!("Fog error: {err}"));
                return;
            }
            self.viewport_dirty = true;
        }
    }

    fn apply_camera_props(&mut self, id: EntityId, next: CameraProps) {
        self.selected_camera = Some(next);
        if let Some(engine) = self.engine.as_mut() {
            if let Err(err) = engine.set_camera_props(id, &next) {
                self.status_note = SharedString::from(format!("Camera error: {err}"));
                return;
            }
            self.viewport_dirty = true;
        }
    }

    fn spawn_preset(&mut self, preset_kind: u32, label: &str) {
        let Some(engine) = self.engine.as_mut() else {
            return;
        };
        let pos = engine
            .preview_camera_forward(4.0)
            .unwrap_or(Vec3 { x: 0.0, y: 1.0, z: 0.0 });
        match engine.spawn_preset(preset_kind, pos) {
            Ok(id) => {
                self.viewport_dirty = true;
                self.add_menu_open = false;
                self.sync_from_engine(true);
                self.select(SelectionKind::Entity, Some(id));
                self.status_note = SharedString::from(format!("Added {label}"));
            }
            Err(err) => {
                self.status_note = SharedString::from(format!("Spawn failed: {err}"));
            }
        }
    }

    fn spawn_point_light(&mut self) {
        let Some(engine) = self.engine.as_mut() else {
            return;
        };
        let count = self.entities.iter().filter(|e| e.has_light).count() + 1;
        let name = format!("Point Light {count}");
        let pos = engine
            .preview_camera_forward(4.0)
            .unwrap_or(Vec3 { x: 0.0, y: 2.0, z: 0.0 });
        match engine.add_point_light(&name, pos) {
            Ok(id) => {
                self.viewport_dirty = true;
                self.add_menu_open = false;
                self.sync_from_engine(true);
                self.select(SelectionKind::Light, Some(id));
                self.status_note = SharedString::from(format!("Added {name}"));
            }
            Err(err) => {
                self.status_note = SharedString::from(format!("Add light failed: {err}"));
            }
        }
    }

    fn spawn_fog_volume(&mut self) {
        let Some(engine) = self.engine.as_mut() else {
            return;
        };
        let count = self.entities.iter().filter(|e| e.has_fog_volume).count() + 1;
        let name = format!("Fog Volume {count}");
        let pos = engine
            .preview_camera_forward(4.0)
            .unwrap_or(Vec3 { x: 0.0, y: 1.5, z: 0.0 });
        match engine.add_fog_volume(&name, pos) {
            Ok(id) => {
                self.viewport_dirty = true;
                self.add_menu_open = false;
                self.sync_from_engine(true);
                self.select(SelectionKind::Entity, Some(id));
                self.status_note = SharedString::from(format!("Added {name}"));
            }
            Err(err) => {
                self.status_note = SharedString::from(format!("Add fog failed: {err}"));
            }
        }
    }

    fn duplicate_selected(&mut self) {
        if self.selection_kind != SelectionKind::Entity {
            return;
        }
        let Some(id) = self.selected_entity else {
            return;
        };
        let Some(engine) = self.engine.as_mut() else {
            return;
        };
        match engine.duplicate_entity(id) {
            Ok(new_id) => {
                self.viewport_dirty = true;
                self.sync_from_engine(true);
                self.select(SelectionKind::Entity, Some(new_id));
                self.status_note = SharedString::from("Entity duplicated");
            }
            Err(err) => {
                self.status_note = SharedString::from(format!("Duplicate failed: {err}"));
            }
        }
    }

    fn undo_last(&mut self) {
        let Some(entry) = self.undo_history.pop() else {
            return;
        };
        let Some(engine) = self.engine.as_mut() else {
            self.undo_history.push(entry);
            return;
        };
        if let Err(err) = engine.set_transform(entry.entity_id, &entry.before) {
            self.status_note = SharedString::from(format!("Undo failed: {err}"));
            self.undo_history.push(entry);
            return;
        }
        self.status_note = SharedString::from(format!("Undo: {}", entry.label));
        self.redo_history.push(entry);
        self.viewport_dirty = true;
        self.sync_from_engine(true);
    }

    fn redo_last(&mut self) {
        let Some(entry) = self.redo_history.pop() else {
            return;
        };
        let Some(engine) = self.engine.as_mut() else {
            self.redo_history.push(entry);
            return;
        };
        if let Err(err) = engine.set_transform(entry.entity_id, &entry.after) {
            self.status_note = SharedString::from(format!("Redo failed: {err}"));
            self.redo_history.push(entry);
            return;
        }
        self.status_note = SharedString::from(format!("Redo: {}", entry.label));
        self.undo_history.push(entry);
        self.viewport_dirty = true;
        self.sync_from_engine(true);
    }

    fn run_command(&mut self, cmd_id: &'static str) {
        match cmd_id {
            "scene.save" => {
                if let Some(engine) = self.engine.as_mut() {
                    match engine.save_scene(None) {
                        Ok(()) => self.status_note = SharedString::from("Scene saved"),
                        Err(err) => {
                            self.status_note = SharedString::from(format!("Save failed: {err}"))
                        }
                    }
                }
            }
            "scene.reload" => {
                if let Some(engine) = self.engine.as_mut() {
                    match engine.load_scene("assets/scenes/sandbox.scene.json") {
                        Ok(()) => {
                            self.selection_kind = SelectionKind::None;
                            self.selected_entity = None;
                            self.undo_history.clear();
                            self.redo_history.clear();
                            self.viewport_dirty = true;
                            self.sync_from_engine(true);
                            self.status_note = SharedString::from("Scene reloaded");
                        }
                        Err(err) => {
                            self.status_note = SharedString::from(format!("Reload failed: {err}"))
                        }
                    }
                }
            }
            "scene.focus" => {
                if let Some(engine) = self.engine.as_mut() {
                    if let Err(err) = engine.focus_scene() {
                        self.status_note = SharedString::from(format!("Focus failed: {err}"));
                    } else {
                        self.viewport_dirty = true;
                        self.sync_from_engine(true);
                        self.status_note = SharedString::from("Focused scene camera");
                    }
                }
            }
            "edit.undo" => self.undo_last(),
            "edit.redo" => self.redo_last(),
            "edit.delete" => {
                if matches!(self.selection_kind, SelectionKind::Entity | SelectionKind::Light) {
                    if let Some(id) = self.selected_entity {
                        if let Some(engine) = self.engine.as_mut() {
                            match engine.remove_entity(id) {
                                Ok(()) => {
                                    self.selected_entity = None;
                                    self.selection_kind = SelectionKind::None;
                                    self.viewport_dirty = true;
                                    self.sync_from_engine(true);
                                    self.status_note = SharedString::from("Entity deleted");
                                }
                                Err(err) => {
                                    self.status_note =
                                        SharedString::from(format!("Delete failed: {err}"))
                                }
                            }
                        }
                    }
                }
            }
            _ => {
                self.status_note = SharedString::from(format!("Unknown command: {cmd_id}"));
            }
        }
    }

    fn set_active_panel(&mut self, zone: DockZone, id: &'static str) {
        match zone {
            DockZone::Left => self.active_left = id,
            DockZone::Center => self.active_center = id,
            DockZone::Right => self.active_right = id,
            DockZone::Bottom => self.active_bottom = id,
        }
    }

    fn active_panel_id(&self, zone: DockZone) -> &'static str {
        match zone {
            DockZone::Left => self.active_left,
            DockZone::Center => self.active_center,
            DockZone::Right => self.active_right,
            DockZone::Bottom => self.active_bottom,
        }
    }

    fn panel_by_id(&self, id: &str) -> Option<&PanelDescriptor> {
        self.registry.panels().iter().find(|p| p.id == id)
    }

    fn section_label(&self, title: &'static str) -> impl IntoElement {
        let t = self.theme;
        div()
            .pt(px(6.0))
            .pb(px(3.0))
            .border_b_1()
            .border_color(rgb(t.border))
            .text_size(px(10.0))
            .font_weight(FontWeight::SEMIBOLD)
            .text_color(rgb(t.text_secondary))
            .child(title)
    }

    fn stepper_row(
        &self,
        label: &'static str,
        value: f32,
        step: f32,
        unit: &'static str,
        on_change: impl Fn(&mut EditorApp, f32) + 'static,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let t = self.theme;
        let on_dec = Rc::new(on_change);
        let on_inc = Rc::clone(&on_dec);
        div()
            .flex()
            .items_center()
            .justify_between()
            .h(px(24.0))
            .gap(px(6.0))
            .child(
                div()
                    .w(px(96.0))
                    .text_size(px(11.0))
                    .text_color(rgb(t.text_secondary))
                    .child(label),
            )
            .child(
                div()
                    .flex_1()
                    .flex()
                    .items_center()
                    .justify_between()
                    .h(px(22.0))
                    .px(px(2.0))
                    .rounded(px(3.0))
                    .bg(rgb(t.bg_well))
                    .border_1()
                    .border_color(rgb(t.border))
                    .child(
                        div()
                            .w(px(20.0))
                            .h(px(18.0))
                            .flex()
                            .items_center()
                            .justify_center()
                            .cursor_pointer()
                            .rounded(px(2.0))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .text_size(px(11.0))
                            .text_color(rgb(t.text_secondary))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    on_dec(this, value - step);
                                    cx.notify();
                                }),
                            )
                            .child("-"),
                    )
                    .child(
                        div()
                            .text_size(px(11.0))
                            .text_color(rgb(t.text_primary))
                            .child(format!("{value:.2}{unit}")),
                    )
                    .child(
                        div()
                            .w(px(20.0))
                            .h(px(18.0))
                            .flex()
                            .items_center()
                            .justify_center()
                            .cursor_pointer()
                            .rounded(px(2.0))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .text_size(px(11.0))
                            .text_color(rgb(t.text_secondary))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    on_inc(this, value + step);
                                    cx.notify();
                                }),
                            )
                            .child("+"),
                    ),
            )
    }

    fn toggle_row(
        &self,
        label: &'static str,
        checked: bool,
        on_toggle: impl Fn(&mut EditorApp, bool) + 'static,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let t = self.theme;
        div()
            .flex()
            .items_center()
            .justify_between()
            .h(px(22.0))
            .cursor_pointer()
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(move |this, _, _, cx| {
                    on_toggle(this, !checked);
                    cx.notify();
                }),
            )
            .child(
                div()
                    .text_size(px(11.0))
                    .text_color(rgb(t.text_secondary))
                    .child(label),
            )
            .child(
                div()
                    .px(px(6.0))
                    .h(px(18.0))
                    .rounded(px(3.0))
                    .flex()
                    .items_center()
                    .text_size(px(10.0))
                    .bg(rgb(if checked { t.accent } else { t.bg_well }))
                    .text_color(rgb(if checked { t.bg_sidebar } else { t.text_muted }))
                    .border_1()
                    .border_color(rgb(if checked { t.accent } else { t.border }))
                    .child(if checked { "ON" } else { "OFF" }),
            )
    }

    fn vec3_control(
        &self,
        label: &'static str,
        val: Vec3,
        reset_val: f32,
        step: f32,
        on_change: impl Fn(&mut EditorApp, Vec3) + 'static,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let t = self.theme;
        let cb = Rc::new(on_change);
        let axes = [
            (0usize, val.x, 0xcc4448u32),
            (1usize, val.y, 0x48ac5cu32),
            (2usize, val.z, 0x4480d6u32),
        ];

        div()
            .flex()
            .items_center()
            .h(px(24.0))
            .gap(px(6.0))
            .child(
                div()
                    .w(px(62.0))
                    .text_size(px(11.0))
                    .text_color(rgb(t.text_secondary))
                    .child(label),
            )
            .child(
                div()
                    .flex_1()
                    .flex()
                    .gap(px(3.0))
                    .children(axes.into_iter().map(|(axis_idx, comp, bar_col)| {
                        let cb_reset = Rc::clone(&cb);
                        let cb_dec = Rc::clone(&cb);
                        let cb_inc = Rc::clone(&cb);
                        let set_comp = move |base: Vec3, nv: f32| -> Vec3 {
                            let mut v = base;
                            match axis_idx {
                                0 => v.x = nv,
                                1 => v.y = nv,
                                _ => v.z = nv,
                            }
                            v
                        };
                        div()
                            .flex_1()
                            .flex()
                            .items_center()
                            .h(px(22.0))
                            .rounded(px(2.0))
                            .bg(rgb(t.bg_well))
                            .border_1()
                            .border_color(rgb(t.border))
                            .overflow_hidden()
                            .child(
                                div()
                                    .w(px(4.0))
                                    .h_full()
                                    .bg(rgb(bar_col))
                                    .cursor_pointer()
                                    .on_mouse_down(
                                        MouseButton::Left,
                                        cx.listener(move |this, _, _, cx| {
                                            cb_reset(this, set_comp(val, reset_val));
                                            cx.notify();
                                        }),
                                    ),
                            )
                            .child(
                                div()
                                    .w(px(12.0))
                                    .h_full()
                                    .flex()
                                    .items_center()
                                    .justify_center()
                                    .cursor_pointer()
                                    .hover(|s| s.bg(rgb(t.bg_hover)))
                                    .text_size(px(10.0))
                                    .text_color(rgb(t.text_muted))
                                    .on_mouse_down(
                                        MouseButton::Left,
                                        cx.listener(move |this, _, _, cx| {
                                            cb_dec(this, set_comp(val, comp - step));
                                            cx.notify();
                                        }),
                                    )
                                    .child("-"),
                            )
                            .child(
                                div()
                                    .flex_1()
                                    .flex()
                                    .justify_center()
                                    .text_size(px(10.5))
                                    .text_color(rgb(t.text_primary))
                                    .child(format!("{comp:.2}")),
                            )
                            .child(
                                div()
                                    .w(px(12.0))
                                    .h_full()
                                    .flex()
                                    .items_center()
                                    .justify_center()
                                    .cursor_pointer()
                                    .hover(|s| s.bg(rgb(t.bg_hover)))
                                    .text_size(px(10.0))
                                    .text_color(rgb(t.text_muted))
                                    .on_mouse_down(
                                        MouseButton::Left,
                                        cx.listener(move |this, _, _, cx| {
                                            cb_inc(this, set_comp(val, comp + step));
                                            cx.notify();
                                        }),
                                    )
                                    .child("+"),
                            )
                    })),
            )
    }

    fn danger_button(
        &self,
        label: &'static str,
        on_click: impl Fn(&mut EditorApp) + 'static,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let t = self.theme;
        div()
            .w_full()
            .h(px(24.0))
            .rounded(px(3.0))
            .flex()
            .items_center()
            .justify_center()
            .cursor_pointer()
            .bg(rgb(t.bg_well))
            .border_1()
            .border_color(rgb(t.border))
            .hover(|s| s.bg(rgb(t.bg_hover)))
            .text_size(px(11.0))
            .text_color(rgb(t.danger))
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(move |this, _, _, cx| {
                    on_click(this);
                    cx.notify();
                }),
            )
            .child(label)
    }

    fn full_button(
        &self,
        label: &'static str,
        on_click: impl Fn(&mut EditorApp) + 'static,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let t = self.theme;
        div()
            .w_full()
            .h(px(24.0))
            .rounded(px(3.0))
            .flex()
            .items_center()
            .justify_center()
            .cursor_pointer()
            .bg(rgb(t.bg_well))
            .border_1()
            .border_color(rgb(t.border))
            .hover(|s| s.bg(rgb(t.bg_hover)))
            .text_size(px(11.0))
            .text_color(rgb(t.text_primary))
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(move |this, _, _, cx| {
                    on_click(this);
                    cx.notify();
                }),
            )
            .child(label)
    }

    fn render_top_bar(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;
        let modes = [
            (GizmoMode::Select, "Q", "Select"),
            (GizmoMode::Move, "W", "Move"),
            (GizmoMode::Rotate, "E", "Rotate"),
            (GizmoMode::Scale, "R", "Scale"),
        ];
        let fps = if self.smoothed_frame_ms > 0.01 {
            (1000.0 / self.smoothed_frame_ms).round() as i32
        } else {
            0
        };

        div()
            .h(px(38.0))
            .w_full()
            .px(px(10.0))
            .flex()
            .items_center()
            .justify_between()
            .bg(rgb(t.bg_sidebar))
            .border_b_1()
            .border_color(rgb(t.border))
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(4.0))
                    .child(
                        div()
                            .pr(px(6.0))
                            .text_size(px(12.0))
                            .font_weight(FontWeight::SEMIBOLD)
                            .text_color(rgb(t.text_primary))
                            .child("ONORA"),
                    )
                    .children(modes.into_iter().map(|(mode, key, _label)| {
                        let active = self.gizmo_mode == mode;
                        div()
                            .w(px(26.0))
                            .h(px(24.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .justify_center()
                            .cursor_pointer()
                            .text_size(px(11.0))
                            .font_weight(FontWeight::SEMIBOLD)
                            .bg(rgb(if active { t.accent } else { t.bg_well }))
                            .text_color(rgb(if active {
                                t.bg_sidebar
                            } else {
                                t.text_secondary
                            }))
                            .border_1()
                            .border_color(rgb(if active { t.accent } else { t.border }))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.gizmo_mode = mode;
                                    cx.notify();
                                }),
                            )
                            .child(key)
                    }))
                    .child(div().w(px(1.0)).h(px(16.0)).mx(px(4.0)).bg(rgb(t.border)))
                    .child(
                        div()
                            .px(px(8.0))
                            .h(px(24.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(11.0))
                            .bg(rgb(if self.gizmo_local { t.accent } else { t.bg_well }))
                            .text_color(rgb(if self.gizmo_local {
                                t.bg_sidebar
                            } else {
                                t.text_secondary
                            }))
                            .border_1()
                            .border_color(rgb(if self.gizmo_local { t.accent } else { t.border }))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.gizmo_local = !this.gizmo_local;
                                    cx.notify();
                                }),
                            )
                            .child(if self.gizmo_local { "Local" } else { "World" }),
                    )
                    .child(
                        div()
                            .px(px(8.0))
                            .h(px(24.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(11.0))
                            .bg(rgb(if self.snap_enabled { t.accent } else { t.bg_well }))
                            .text_color(rgb(if self.snap_enabled {
                                t.bg_sidebar
                            } else {
                                t.text_secondary
                            }))
                            .border_1()
                            .border_color(rgb(if self.snap_enabled { t.accent } else { t.border }))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.snap_enabled = !this.snap_enabled;
                                    cx.notify();
                                }),
                            )
                            .child("Snap"),
                    ),
            )
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(4.0))
                    .child(
                        div()
                            .px(px(12.0))
                            .h(px(24.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(11.0))
                            .font_weight(FontWeight::MEDIUM)
                            .bg(rgb(t.bg_well))
                            .text_color(rgb(if self.playing { 0xe05252 } else { 0x3ec486 }))
                            .border_1()
                            .border_color(rgb(t.border))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.playing = !this.playing;
                                    if this.playing {
                                        if let Some(engine) = this.engine.as_mut() {
                                            let _ = engine.step(1.0 / 60.0, true);
                                        }
                                        this.sync_from_engine(true);
                                    }
                                    cx.notify();
                                }),
                            )
                            .child(if self.playing { "Stop" } else { "Play" }),
                    )
                    .child(
                        div()
                            .px(px(10.0))
                            .h(px(24.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(11.0))
                            .bg(rgb(t.bg_well))
                            .text_color(rgb(if self.preview_paused {
                                0xe5ae3e
                            } else {
                                t.text_secondary
                            }))
                            .border_1()
                            .border_color(rgb(t.border))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.preview_paused = !this.preview_paused;
                                    cx.notify();
                                }),
                            )
                            .child(if self.preview_paused { "Paused" } else { "Pause" }),
                    ),
            )
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(4.0))
                    .child(self.toolbar_btn("Undo", self.undo_history.is_empty(), |t| t.undo_last(), cx))
                    .child(self.toolbar_btn("Redo", self.redo_history.is_empty(), |t| t.redo_last(), cx))
                    .child(self.toolbar_btn("Save", false, |t| t.run_command("scene.save"), cx))
                    .child(self.toolbar_btn("Reload", false, |t| t.run_command("scene.reload"), cx))
                    .child(self.toolbar_btn("Focus", false, |t| t.run_command("scene.focus"), cx))
                    .child(self.toolbar_btn("Cmd", false, |t| t.palette_open = !t.palette_open, cx))
                    .child(
                        div()
                            .w(px(62.0))
                            .flex()
                            .justify_end()
                            .font_family("JetBrains Mono")
                            .text_size(px(11.0))
                            .text_color(rgb(t.text_secondary))
                            .child(format!("{fps:>4} fps")),
                    ),
            )
    }

    fn toolbar_btn(
        &self,
        label: &'static str,
        muted: bool,
        on_click: impl Fn(&mut EditorApp) + 'static,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let t = self.theme;
        div()
            .px(px(7.0))
            .h(px(24.0))
            .rounded(px(3.0))
            .flex()
            .items_center()
            .cursor_pointer()
            .text_size(px(11.0))
            .bg(rgb(t.bg_well))
            .text_color(rgb(if muted { t.text_muted } else { t.text_secondary }))
            .border_1()
            .border_color(rgb(t.border))
            .hover(|s| s.bg(rgb(t.bg_hover)))
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(move |this, _, _, cx| {
                    on_click(this);
                    cx.notify();
                }),
            )
            .child(label)
    }

    fn render_hierarchy(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;
        let regular_entities: Vec<_> = self
            .entities
            .iter()
            .filter(|e| !(e.has_light && !e.has_mesh) && !(e.has_camera && !e.has_mesh))
            .collect();
        let light_entities: Vec<_> = self
            .entities
            .iter()
            .filter(|e| e.has_light && !e.has_mesh)
            .collect();

        div()
            .flex()
            .flex_col()
            .gap(px(6.0))
            .size_full()
            .when(!self.playing, |el| {
                el.child(
                    div()
                        .flex()
                        .gap(px(6.0))
                        .child(
                            div()
                                .flex_1()
                                .h(px(24.0))
                                .rounded(px(3.0))
                                .flex()
                                .items_center()
                                .justify_center()
                                .cursor_pointer()
                                .text_size(px(11.0))
                                .bg(rgb(if self.add_menu_open {
                                    t.bg_selected
                                } else {
                                    t.bg_well
                                }))
                                .border_1()
                                .border_color(rgb(t.border))
                                .hover(|s| s.bg(rgb(t.bg_hover)))
                                .on_mouse_down(
                                    MouseButton::Left,
                                    cx.listener(|this, _, _, cx| {
                                        this.add_menu_open = !this.add_menu_open;
                                        cx.notify();
                                    }),
                                )
                                .child("+ Add"),
                        )
                        .child(
                            div()
                                .flex_1()
                                .h(px(24.0))
                                .rounded(px(3.0))
                                .flex()
                                .items_center()
                                .justify_center()
                                .cursor_pointer()
                                .text_size(px(11.0))
                                .bg(rgb(t.bg_well))
                                .border_1()
                                .border_color(rgb(t.border))
                                .hover(|s| s.bg(rgb(t.bg_hover)))
                                .on_mouse_down(
                                    MouseButton::Left,
                                    cx.listener(|this, _, _, cx| {
                                        this.spawn_point_light();
                                        cx.notify();
                                    }),
                                )
                                .child("+ Light"),
                        ),
                )
            })
            .when(self.add_menu_open && !self.playing, |el| {
                el.child(
                    div()
                        .p(px(4.0))
                        .rounded(px(3.0))
                        .bg(rgb(t.bg_well))
                        .border_1()
                        .border_color(rgb(t.border_strong))
                        .flex()
                        .flex_col()
                        .gap(px(2.0))
                        .children(
                            [
                                (0u32, "Dynamic Cube"),
                                (1u32, "Static Box / Platform"),
                                (2u32, "Ramp"),
                                (3u32, "Trigger Volume"),
                                (4u32, "Dynamic Sphere"),
                                (5u32, "Dynamic Capsule"),
                                (6u32, "Empty Entity"),
                            ]
                            .into_iter()
                            .map(|(kind, label)| {
                                div()
                                    .px(px(6.0))
                                    .h(px(22.0))
                                    .rounded(px(2.0))
                                    .flex()
                                    .items_center()
                                    .cursor_pointer()
                                    .text_size(px(11.0))
                                    .text_color(rgb(t.text_primary))
                                    .hover(|s| s.bg(rgb(t.bg_hover)))
                                    .on_mouse_down(
                                        MouseButton::Left,
                                        cx.listener(move |this, _, _, cx| {
                                            this.spawn_preset(kind, label);
                                            cx.notify();
                                        }),
                                    )
                                    .child(label)
                            }),
                        )
                        .child(
                            div()
                                .px(px(6.0))
                                .h(px(22.0))
                                .rounded(px(2.0))
                                .flex()
                                .items_center()
                                .cursor_pointer()
                                .text_size(px(11.0))
                                .text_color(rgb(t.text_primary))
                                .hover(|s| s.bg(rgb(t.bg_hover)))
                                .on_mouse_down(
                                    MouseButton::Left,
                                    cx.listener(|this, _, _, cx| {
                                        this.spawn_fog_volume();
                                        cx.notify();
                                    }),
                                )
                                .child("Fog Volume"),
                        ),
                )
            })
            .child(
                div()
                    .text_size(px(11.0))
                    .font_weight(FontWeight::SEMIBOLD)
                    .text_color(rgb(t.text_secondary))
                    .child(self.scene_name.clone()),
            )
            .child(
                div()
                    .flex_1()
                    .flex()
                    .flex_col()
                    .gap(px(2.0))
                    .overflow_hidden()
                    .children(regular_entities.into_iter().map(|entity| {
                        let selected = self.selection_kind == SelectionKind::Entity
                            && self.selected_entity == Some(entity.id);
                        let entity_id = entity.id;
                        let tag = if entity.has_fog_volume {
                            "FOG"
                        } else if entity.has_mesh {
                            "MSH"
                        } else {
                            "ENT"
                        };
                        div()
                            .h(px(24.0))
                            .px(px(6.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .justify_between()
                            .cursor_pointer()
                            .bg(rgb(if selected { t.bg_selected } else { t.bg_app }))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.select(SelectionKind::Entity, Some(entity_id));
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .text_size(px(11.5))
                                    .text_color(rgb(if entity.visible {
                                        t.text_primary
                                    } else {
                                        t.text_muted
                                    }))
                                    .child(entity.name.clone()),
                            )
                            .child(
                                div()
                                    .text_size(px(9.5))
                                    .text_color(rgb(t.text_muted))
                                    .child(tag),
                            )
                    }))
                    .children(light_entities.into_iter().map(|entity| {
                        let selected = self.selection_kind == SelectionKind::Light
                            && self.selected_entity == Some(entity.id);
                        let entity_id = entity.id;
                        div()
                            .h(px(24.0))
                            .px(px(6.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .justify_between()
                            .cursor_pointer()
                            .bg(rgb(if selected { t.bg_selected } else { t.bg_app }))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.select(SelectionKind::Light, Some(entity_id));
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .text_size(px(11.5))
                                    .text_color(rgb(t.text_primary))
                                    .child(entity.name.clone()),
                            )
                            .child(
                                div()
                                    .text_size(px(9.5))
                                    .text_color(rgb(0xe5ae3e))
                                    .child("LGT"),
                            )
                    }))
                    .child(
                        div()
                            .h(px(24.0))
                            .px(px(6.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .justify_between()
                            .cursor_pointer()
                            .bg(rgb(if self.selection_kind == SelectionKind::SunLight {
                                t.bg_selected
                            } else {
                                t.bg_app
                            }))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.select(SelectionKind::SunLight, None);
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .text_size(px(11.5))
                                    .text_color(rgb(t.text_primary))
                                    .child("Directional Sun"),
                            )
                            .child(
                                div()
                                    .text_size(px(9.5))
                                    .text_color(rgb(0xe5ae3e))
                                    .child("SUN"),
                            ),
                    )
                    .child(
                        div()
                            .h(px(24.0))
                            .px(px(6.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .justify_between()
                            .cursor_pointer()
                            .bg(rgb(if self.selection_kind == SelectionKind::Camera {
                                t.bg_selected
                            } else {
                                t.bg_app
                            }))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.select(SelectionKind::Camera, None);
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .text_size(px(11.5))
                                    .text_color(rgb(t.text_primary))
                                    .child("Main Camera"),
                            )
                            .child(
                                div()
                                    .text_size(px(9.5))
                                    .text_color(rgb(t.text_muted))
                                    .child("CAM"),
                            ),
                    ),
            )
            .when(
                !self.playing
                    && matches!(self.selection_kind, SelectionKind::Entity | SelectionKind::Light)
                    && self.selected_entity.is_some(),
                |el| {
                    el.child(
                        div()
                            .flex()
                            .gap(px(6.0))
                            .when(self.selection_kind == SelectionKind::Entity, |row| {
                                row.child(self.full_button(
                                    "Duplicate",
                                    |this| this.duplicate_selected(),
                                    cx,
                                ))
                            })
                            .child(self.danger_button(
                                "Delete",
                                |this| this.run_command("edit.delete"),
                                cx,
                            )),
                    )
                },
            )
    }

    fn render_inspector(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;
        let mut col = div().flex().flex_col().gap(px(6.0)).size_full();

        match self.selection_kind {
            SelectionKind::Entity => {
                if let Some(entity) = self.selected().cloned() {
                    let id = entity.id;
                    let xf = entity.transform;

                    col = col
                        .child(
                            div()
                                .text_size(px(12.5))
                                .font_weight(FontWeight::SEMIBOLD)
                                .text_color(rgb(t.text_primary))
                                .child(entity.name.clone()),
                        )
                        .child(self.section_label("TRANSFORM"))
                        .child(self.vec3_control(
                            "Position",
                            xf.position,
                            0.0,
                            0.1,
                            move |this, p| {
                                let mut next = xf;
                                next.position = p;
                                this.apply_transform_edit(id, next, "Move Entity");
                            },
                            cx,
                        ))
                        .child(self.vec3_control(
                            "Rotation",
                            xf.rotation_deg,
                            0.0,
                            5.0,
                            move |this, r| {
                                let mut next = xf;
                                next.rotation_deg = r;
                                this.apply_transform_edit(id, next, "Rotate Entity");
                            },
                            cx,
                        ))
                        .child(self.vec3_control(
                            "Scale",
                            xf.scale,
                            1.0,
                            0.1,
                            move |this, s| {
                                let mut next = xf;
                                next.scale = s;
                                this.apply_transform_edit(id, next, "Scale Entity");
                            },
                            cx,
                        ))
                        .child(self.section_label("MESH"));

                    if entity.has_mesh {
                        let visible = entity.visible;
                        let cast = entity.cast_shadows;
                        col = col
                            .child(
                                div()
                                    .text_size(px(10.5))
                                    .text_color(rgb(t.text_muted))
                                    .child(entity.mesh_asset.clone()),
                            )
                            .child(self.toggle_row(
                                "Visible",
                                visible,
                                move |this, nv| {
                                    if let Some(eng) = this.engine.as_mut() {
                                        let _ = eng.set_mesh_props(
                                            id,
                                            &MeshProps {
                                                visible: u8::from(nv),
                                                cast_shadows: u8::from(cast),
                                                reserved: [0; 2],
                                            },
                                        );
                                        this.viewport_dirty = true;
                                        this.sync_from_engine(true);
                                    }
                                },
                                cx,
                            ))
                            .child(self.toggle_row(
                                "Cast Shadows",
                                cast,
                                move |this, nc| {
                                    if let Some(eng) = this.engine.as_mut() {
                                        let _ = eng.set_mesh_props(
                                            id,
                                            &MeshProps {
                                                visible: u8::from(visible),
                                                cast_shadows: u8::from(nc),
                                                reserved: [0; 2],
                                            },
                                        );
                                        this.viewport_dirty = true;
                                        this.sync_from_engine(true);
                                    }
                                },
                                cx,
                            ))
                            .when(!self.playing, |el| {
                                el.child(self.danger_button(
                                    "Remove Mesh",
                                    move |this| {
                                        if let Some(eng) = this.engine.as_mut() {
                                            let _ = eng.remove_mesh(id);
                                            this.viewport_dirty = true;
                                            this.sync_from_engine(true);
                                        }
                                    },
                                    cx,
                                ))
                            });

                        col = col.child(self.section_label("ANIMATION"));
                        if let Some(anim) = self.selected_animation {
                            let mode_names = ["Loop", "Once", "PingPong"];
                            let state_names = ["Playing", "Paused", "Stopped"];
                            let cur_mode = mode_names
                                .get(anim.mode as usize)
                                .copied()
                                .unwrap_or("Loop");
                            let cur_state = state_names
                                .get(anim.state as usize)
                                .copied()
                                .unwrap_or("Playing");
                            col = col
                                .child(
                                    div()
                                        .flex()
                                        .justify_between()
                                        .text_size(px(11.0))
                                        .text_color(rgb(t.text_secondary))
                                        .child("Mode")
                                        .child(
                                            div()
                                                .px(px(6.0))
                                                .rounded(px(2.0))
                                                .bg(rgb(t.bg_well))
                                                .border_1()
                                                .border_color(rgb(t.border))
                                                .cursor_pointer()
                                                .on_mouse_down(
                                                    MouseButton::Left,
                                                    cx.listener(move |this, _, _, cx| {
                                                        let mut n = anim;
                                                        n.mode = (n.mode + 1) % 3;
                                                        this.apply_animation_props(id, n);
                                                        cx.notify();
                                                    }),
                                                )
                                                .child(cur_mode),
                                        ),
                                )
                                .child(self.stepper_row(
                                    "Speed",
                                    anim.speed,
                                    0.1,
                                    "x",
                                    move |this, v| {
                                        let mut n = anim;
                                        n.speed = v.clamp(-4.0, 4.0);
                                        this.apply_animation_props(id, n);
                                    },
                                    cx,
                                ))
                                .child(self.stepper_row(
                                    "Blend Weight",
                                    anim.blend_weight,
                                    0.05,
                                    "",
                                    move |this, v| {
                                        let mut n = anim;
                                        n.blend_weight = v.clamp(0.0, 1.0);
                                        this.apply_animation_props(id, n);
                                    },
                                    cx,
                                ))
                                .child(self.stepper_row(
                                    "Root Motion",
                                    anim.root_motion,
                                    0.05,
                                    "",
                                    move |this, v| {
                                        let mut n = anim;
                                        n.root_motion = v.clamp(0.0, 1.0);
                                        this.apply_animation_props(id, n);
                                    },
                                    cx,
                                ))
                                .child(
                                    div()
                                        .flex()
                                        .justify_between()
                                        .text_size(px(11.0))
                                        .text_color(rgb(t.text_secondary))
                                        .child("State")
                                        .child(
                                            div()
                                                .px(px(6.0))
                                                .rounded(px(2.0))
                                                .bg(rgb(t.bg_well))
                                                .border_1()
                                                .border_color(rgb(t.border))
                                                .cursor_pointer()
                                                .on_mouse_down(
                                                    MouseButton::Left,
                                                    cx.listener(move |this, _, _, cx| {
                                                        let mut n = anim;
                                                        n.state = (n.state + 1) % 3;
                                                        this.apply_animation_props(id, n);
                                                        cx.notify();
                                                    }),
                                                )
                                                .child(cur_state),
                                        ),
                                )
                                .when(!self.playing, |el| {
                                    el.child(self.danger_button(
                                        "Remove Animation",
                                        move |this| {
                                            if let Some(eng) = this.engine.as_mut() {
                                                let _ = eng.remove_animation(id);
                                                this.sync_from_engine(true);
                                            }
                                        },
                                        cx,
                                    ))
                                });
                        } else if !self.playing {
                            col = col.child(self.full_button(
                                "+ Add Animation",
                                move |this| {
                                    this.apply_animation_props(id, AnimationProps::default());
                                },
                                cx,
                            ));
                        }
                    } else if !self.playing {
                        col = col.child(
                            div()
                                .text_size(px(11.0))
                                .text_color(rgb(t.text_muted))
                                .child("No mesh component"),
                        );
                    }

                    col = col.child(self.section_label("PHYSICS"));
                    if let Some(phys) = self.selected_physics {
                        let motion_names = ["None", "Static", "Dynamic", "Kinematic"];
                        let shape_names = ["Box", "Sphere", "Capsule", "Cylinder", "Mesh"];
                        col = col.child(
                            div()
                                .flex()
                                .items_center()
                                .justify_between()
                                .text_size(px(11.0))
                                .text_color(rgb(t.text_secondary))
                                .child("Motion")
                                .child(
                                    div()
                                        .flex()
                                        .gap(px(2.0))
                                        .children(motion_names.into_iter().enumerate().map(
                                            |(mi, mlabel)| {
                                                let active = phys.motion as usize == mi;
                                                div()
                                                    .px(px(5.0))
                                                    .h(px(20.0))
                                                    .rounded(px(2.0))
                                                    .flex()
                                                    .items_center()
                                                    .cursor_pointer()
                                                    .text_size(px(10.0))
                                                    .bg(rgb(if active {
                                                        t.accent
                                                    } else {
                                                        t.bg_well
                                                    }))
                                                    .text_color(rgb(if active {
                                                        t.bg_sidebar
                                                    } else {
                                                        t.text_secondary
                                                    }))
                                                    .border_1()
                                                    .border_color(rgb(t.border))
                                                    .on_mouse_down(
                                                        MouseButton::Left,
                                                        cx.listener(move |this, _, _, cx| {
                                                            let mut n = phys;
                                                            n.motion = mi as u8;
                                                            this.apply_physics_props(id, n);
                                                            cx.notify();
                                                        }),
                                                    )
                                                    .child(mlabel)
                                            },
                                        )),
                                ),
                        );

                        if phys.motion != 0 {
                            let cur_shape = shape_names
                                .get(phys.collider_shape as usize)
                                .copied()
                                .unwrap_or("Box");
                            col = col
                                .child(
                                    div()
                                        .flex()
                                        .justify_between()
                                        .text_size(px(11.0))
                                        .text_color(rgb(t.text_secondary))
                                        .child("Collider")
                                        .child(
                                            div()
                                                .px(px(6.0))
                                                .rounded(px(2.0))
                                                .bg(rgb(t.bg_well))
                                                .border_1()
                                                .border_color(rgb(t.border))
                                                .cursor_pointer()
                                                .on_mouse_down(
                                                    MouseButton::Left,
                                                    cx.listener(move |this, _, _, cx| {
                                                        let mut n = phys;
                                                        n.collider_shape =
                                                            (n.collider_shape + 1) % 5;
                                                        this.apply_physics_props(id, n);
                                                        cx.notify();
                                                    }),
                                                )
                                                .child(cur_shape),
                                        ),
                                )
                                .when(phys.collider_shape == 0, |el| {
                                    el.child(self.vec3_control(
                                        "HalfExt",
                                        phys.half_extents,
                                        0.5,
                                        0.05,
                                        move |this, v| {
                                            let mut n = phys;
                                            n.half_extents = v;
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                })
                                .when(
                                    matches!(phys.collider_shape, 1 | 2 | 3),
                                    |el| {
                                        el.child(self.stepper_row(
                                            "Radius",
                                            phys.radius,
                                            0.05,
                                            "",
                                            move |this, v| {
                                                let mut n = phys;
                                                n.radius = v.max(0.01);
                                                this.apply_physics_props(id, n);
                                            },
                                            cx,
                                        ))
                                    },
                                )
                                .when(matches!(phys.collider_shape, 2 | 3), |el| {
                                    el.child(self.stepper_row(
                                        "Half Height",
                                        phys.half_height,
                                        0.05,
                                        "",
                                        move |this, v| {
                                            let mut n = phys;
                                            n.half_height = v.max(0.01);
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                })
                                .when(phys.collider_shape != 4, |el| {
                                    el.child(self.vec3_control(
                                        "Offset",
                                        phys.offset,
                                        0.0,
                                        0.05,
                                        move |this, v| {
                                            let mut n = phys;
                                            n.offset = v;
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                })
                                .child(self.toggle_row(
                                    "Is Trigger",
                                    phys.is_trigger != 0,
                                    move |this, v| {
                                        let mut n = phys;
                                        n.is_trigger = u8::from(v);
                                        this.apply_physics_props(id, n);
                                    },
                                    cx,
                                ))
                                .when(phys.motion == 2, |el| {
                                    el.child(self.stepper_row(
                                        "Mass",
                                        phys.mass,
                                        0.25,
                                        "",
                                        move |this, v| {
                                            let mut n = phys;
                                            n.mass = v.max(0.01);
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                    .child(self.toggle_row(
                                        "Lock Rot X",
                                        phys.lock_rot_x != 0,
                                        move |this, v| {
                                            let mut n = phys;
                                            n.lock_rot_x = u8::from(v);
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                    .child(self.toggle_row(
                                        "Lock Rot Y",
                                        phys.lock_rot_y != 0,
                                        move |this, v| {
                                            let mut n = phys;
                                            n.lock_rot_y = u8::from(v);
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                    .child(self.toggle_row(
                                        "Lock Rot Z",
                                        phys.lock_rot_z != 0,
                                        move |this, v| {
                                            let mut n = phys;
                                            n.lock_rot_z = u8::from(v);
                                            this.apply_physics_props(id, n);
                                        },
                                        cx,
                                    ))
                                })
                                .child(self.stepper_row(
                                    "Restitution",
                                    phys.restitution,
                                    0.05,
                                    "",
                                    move |this, v| {
                                        let mut n = phys;
                                        n.restitution = v.clamp(0.0, 1.0);
                                        this.apply_physics_props(id, n);
                                    },
                                    cx,
                                ))
                                .child(self.stepper_row(
                                    "Friction",
                                    phys.friction,
                                    0.05,
                                    "",
                                    move |this, v| {
                                        let mut n = phys;
                                        n.friction = v.clamp(0.0, 2.0);
                                        this.apply_physics_props(id, n);
                                    },
                                    cx,
                                ));
                        }
                    }

                    if let Some(fv) = self.selected_fog {
                        let shapes = ["Box", "Sphere", "Cylinder"];
                        let cur_shape = shapes.get(fv.shape as usize).copied().unwrap_or("Box");
                        col = col
                            .child(self.section_label("FOG VOLUME"))
                            .child(
                                div()
                                    .flex()
                                    .justify_between()
                                    .text_size(px(11.0))
                                    .text_color(rgb(t.text_secondary))
                                    .child("Shape")
                                    .child(
                                        div()
                                            .px(px(6.0))
                                            .rounded(px(2.0))
                                            .bg(rgb(t.bg_well))
                                            .border_1()
                                            .border_color(rgb(t.border))
                                            .cursor_pointer()
                                            .on_mouse_down(
                                                MouseButton::Left,
                                                cx.listener(move |this, _, _, cx| {
                                                    let mut n = fv;
                                                    n.shape = (n.shape + 1) % 3;
                                                    this.apply_fog_props(id, n);
                                                    cx.notify();
                                                }),
                                            )
                                            .child(cur_shape),
                                    ),
                            )
                            .child(self.vec3_control(
                                "Color",
                                fv.color,
                                0.85,
                                0.05,
                                move |this, c| {
                                    let mut n = fv;
                                    n.color = Vec3 {
                                        x: c.x.clamp(0.0, 1.0),
                                        y: c.y.clamp(0.0, 1.0),
                                        z: c.z.clamp(0.0, 1.0),
                                    };
                                    this.apply_fog_props(id, n);
                                },
                                cx,
                            ))
                            .child(self.stepper_row(
                                "Density",
                                fv.density,
                                0.01,
                                "",
                                move |this, v| {
                                    let mut n = fv;
                                    n.density = v.clamp(0.0, 5.0);
                                    this.apply_fog_props(id, n);
                                },
                                cx,
                            ))
                            .child(self.stepper_row(
                                "Anisotropy",
                                fv.anisotropy,
                                0.05,
                                "",
                                move |this, v| {
                                    let mut n = fv;
                                    n.anisotropy = v.clamp(-0.95, 0.95);
                                    this.apply_fog_props(id, n);
                                },
                                cx,
                            ))
                            .child(self.toggle_row(
                                "Additive",
                                fv.additive != 0,
                                move |this, v| {
                                    let mut n = fv;
                                    n.additive = u8::from(v);
                                    this.apply_fog_props(id, n);
                                },
                                cx,
                            ));
                    }
                }
            }
            SelectionKind::Light => {
                if let Some(entity) = self.selected().cloned() {
                    let id = entity.id;
                    let xf = entity.transform;
                    let light = self.selected_light.unwrap_or_default();
                    col = col
                        .child(
                            div()
                                .text_size(px(12.5))
                                .font_weight(FontWeight::SEMIBOLD)
                                .text_color(rgb(t.text_primary))
                                .child(entity.name.clone()),
                        )
                        .child(self.section_label("LIGHT"))
                        .child(self.vec3_control(
                            "Position",
                            xf.position,
                            0.0,
                            0.1,
                            move |this, p| {
                                let mut next = xf;
                                next.position = p;
                                this.apply_transform_edit(id, next, "Move Light");
                            },
                            cx,
                        ))
                        .child(self.vec3_control(
                            "Color",
                            light.color,
                            1.0,
                            0.05,
                            move |this, c| {
                                let mut n = light;
                                n.color = Vec3 {
                                    x: c.x.clamp(0.0, 1.0),
                                    y: c.y.clamp(0.0, 1.0),
                                    z: c.z.clamp(0.0, 1.0),
                                };
                                this.apply_light_props(id, n);
                            },
                            cx,
                        ))
                        .child(self.stepper_row(
                            "Intensity",
                            light.intensity,
                            1.0,
                            "",
                            move |this, v| {
                                let mut n = light;
                                n.intensity = v.max(0.0);
                                this.apply_light_props(id, n);
                            },
                            cx,
                        ))
                        .child(self.stepper_row(
                            "Radius",
                            light.radius,
                            0.5,
                            "",
                            move |this, v| {
                                let mut n = light;
                                n.radius = v.max(0.1);
                                this.apply_light_props(id, n);
                            },
                            cx,
                        ));
                }
            }
            SelectionKind::Camera => {
                col = col
                    .child(
                        div()
                            .text_size(px(12.5))
                            .font_weight(FontWeight::SEMIBOLD)
                            .text_color(rgb(t.text_primary))
                            .child("Main Camera"),
                    )
                    .child(self.section_label("GAME SPAWN CAMERA"));
                if let Some(cam_ent) = self.entities.iter().find(|e| e.has_camera).cloned() {
                    let id = cam_ent.id;
                    let cam = self.selected_camera.unwrap_or_default();
                    col = col
                        .child(self.vec3_control(
                            "Position",
                            cam.position,
                            0.0,
                            0.1,
                            move |this, p| {
                                let mut n = cam;
                                n.position = p;
                                this.apply_camera_props(id, n);
                            },
                            cx,
                        ))
                        .child(self.vec3_control(
                            "Rotation",
                            cam.rotation_deg,
                            0.0,
                            2.0,
                            move |this, r| {
                                let mut n = cam;
                                n.rotation_deg = r;
                                this.apply_camera_props(id, n);
                            },
                            cx,
                        ))
                        .child(self.stepper_row(
                            "FOV",
                            cam.fov_deg,
                            2.0,
                            " deg",
                            move |this, v| {
                                let mut n = cam;
                                n.fov_deg = v.clamp(25.0, 110.0);
                                this.apply_camera_props(id, n);
                            },
                            cx,
                        ))
                        .when(!self.playing, |el| {
                            el.child(self.full_button(
                                "Match Preview",
                                move |this| {
                                    if let Some(eng) = this.engine.as_mut() {
                                        let _ = eng.match_camera_to_preview(id);
                                        this.sync_selected_inspector_props();
                                    }
                                },
                                cx,
                            ))
                            .child(self.full_button(
                                "Snap Preview",
                                move |this| {
                                    if let Some(eng) = this.engine.as_mut() {
                                        let _ = eng.snap_preview_to_camera(id);
                                        this.viewport_dirty = true;
                                    }
                                },
                                cx,
                            ))
                        });
                }
            }
            SelectionKind::SunLight | SelectionKind::None => {
                let env = self.environment;
                col = col
                    .child(
                        div()
                            .text_size(px(12.0))
                            .font_weight(FontWeight::SEMIBOLD)
                            .text_color(rgb(t.text_primary))
                            .child(format!("Scene: {}", self.scene_name)),
                    )
                    .child(self.section_label("ATMOSPHERE"))
                    .child(self.stepper_row(
                        "Elevation",
                        env.sun_elevation_deg,
                        2.0,
                        " deg",
                        move |this, v| {
                            let mut n = env;
                            n.sun_elevation_deg = v.clamp(-5.0, 89.0);
                            this.apply_environment(n);
                        },
                        cx,
                    ))
                    .child(self.stepper_row(
                        "Azimuth",
                        env.sun_azimuth_deg,
                        5.0,
                        " deg",
                        move |this, v| {
                            let mut n = env;
                            n.sun_azimuth_deg = v.clamp(-180.0, 180.0);
                            this.apply_environment(n);
                        },
                        cx,
                    ))
                    .child(self.stepper_row(
                        "Ambient",
                        env.ambient,
                        0.1,
                        "",
                        move |this, v| {
                            let mut n = env;
                            n.ambient = v.clamp(0.0, 4.0);
                            this.apply_environment(n);
                        },
                        cx,
                    ))
                    .child(self.stepper_row(
                        "Exposure EV",
                        env.exposure_ev,
                        0.25,
                        " EV",
                        move |this, v| {
                            let mut n = env;
                            n.exposure_ev = v.clamp(-4.0, 4.0);
                            this.apply_environment(n);
                        },
                        cx,
                    ));
            }
        }

        let env = self.environment;
        let debug_views = [
            "Lit (Final)",
            "Albedo",
            "Normals",
            "Roughness / Metal",
            "Depth",
            "VisBuffer",
            "HiZ Mip",
        ];
        let cur_dv = debug_views
            .get(env.debug_view.max(0) as usize)
            .copied()
            .unwrap_or("Lit (Final)");

        col.child(self.section_label("RENDERER"))
            .child(
                div()
                    .flex()
                    .items_center()
                    .justify_between()
                    .h(px(24.0))
                    .child(
                        div()
                            .text_size(px(11.0))
                            .text_color(rgb(t.text_secondary))
                            .child("Debug View"),
                    )
                    .child(
                        div()
                            .px(px(8.0))
                            .h(px(22.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(11.0))
                            .bg(rgb(t.bg_well))
                            .text_color(rgb(t.text_primary))
                            .border_1()
                            .border_color(rgb(t.border))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    let mut n = this.environment;
                                    n.debug_view = (n.debug_view + 1) % 7;
                                    this.apply_environment(n);
                                    cx.notify();
                                }),
                            )
                            .child(cur_dv),
                    ),
            )
            .child(self.stepper_row(
                "Bloom",
                env.bloom_strength,
                0.05,
                "",
                move |this, v| {
                    let mut n = env;
                    n.bloom_strength = v.clamp(0.0, 1.0);
                    this.apply_environment(n);
                },
                cx,
            ))
            .child(self.toggle_row(
                "TAA",
                env.taa_enabled != 0,
                move |this, v| {
                    let mut n = env;
                    n.taa_enabled = u8::from(v);
                    this.apply_environment(n);
                },
                cx,
            ))
    }

    fn render_viewport(&self, cx: &mut Context<Self>) -> impl IntoElement {
        if self.viewport_surface_ready {
            let bounds_cell = Rc::clone(&self.viewport_bounds);
            let geom = self
                .cached_gizmo_geom
                .clone()
                .or_else(|| self.current_gizmo_geometry());
            let active_axis = self
                .active_drag
                .as_ref()
                .map(|d| d.axis)
                .unwrap_or(GizmoAxis::None);
            let effective_mode = if self.selection_kind == SelectionKind::Light {
                GizmoMode::Move
            } else {
                self.gizmo_mode
            };

            return div()
                .relative()
                .size_full()
                .overflow_hidden()
                .on_mouse_down(
                    MouseButton::Left,
                    cx.listener(|this, event: &MouseDownEvent, window, cx| {
                        this.on_viewport_mouse_down(event, window, cx);
                    }),
                )
                .on_mouse_down(
                    MouseButton::Right,
                    cx.listener(|this, event: &MouseDownEvent, window, cx| {
                        this.on_viewport_mouse_down(event, window, cx);
                    }),
                )
                .on_mouse_down(
                    MouseButton::Middle,
                    cx.listener(|this, event: &MouseDownEvent, window, cx| {
                        this.on_viewport_mouse_down(event, window, cx);
                    }),
                )
                .on_mouse_move(cx.listener(|this, event: &MouseMoveEvent, _, cx| {
                    this.on_viewport_mouse_move(event, cx);
                }))
                .on_mouse_up(
                    MouseButton::Left,
                    cx.listener(|this, _, _, cx| {
                        this.on_viewport_mouse_up(MouseButton::Left, cx);
                    }),
                )
                .on_mouse_up(
                    MouseButton::Right,
                    cx.listener(|this, _, _, cx| {
                        this.on_viewport_mouse_up(MouseButton::Right, cx);
                    }),
                )
                .on_mouse_up(
                    MouseButton::Middle,
                    cx.listener(|this, _, _, cx| {
                        this.on_viewport_mouse_up(MouseButton::Middle, cx);
                    }),
                )
                .on_scroll(cx.listener(|this, event: &ScrollEvent, _, cx| {
                    this.on_viewport_scroll(event, cx);
                }))
                .child(
                    img(ImageSource::Render(self.viewport_image.clone()))
                        .size_full()
                        .object_fit(ObjectFit::Fill),
                )
                .child(
                    div()
                        .absolute()
                        .inset_0()
                        .child(
                            canvas(
                                move |bounds, _window, _cx| {
                                    bounds_cell.set(bounds);
                                },
                                |_bounds, (), _window, _cx| {},
                            )
                            .size_full(),
                        ),
                )
                .child(
                    div()
                        .absolute()
                        .inset_0()
                        .child(render_gizmo_canvas(
                            geom,
                            effective_mode,
                            self.hovered_axis,
                            active_axis,
                        )),
                )
                .into_any_element();
        }
        let t = self.theme;
        let state_text = if let Some(err) = &self.engine_error {
            format!("Engine error: {err}")
        } else if let Some(err) = &self.viewport_error {
            format!("Viewport surface error: {err}")
        } else {
            String::from("Zero-copy viewport surface not initialized.")
        };
        div()
            .flex()
            .flex_col()
            .size_full()
            .items_center()
            .justify_center()
            .gap(px(6.0))
            .child(
                div()
                    .text_size(px(13.0))
                    .font_weight(FontWeight::MEDIUM)
                    .text_color(rgb(t.text_primary))
                    .child("Onora Engine Viewport"),
            )
            .child(
                div()
                    .max_w(px(520.0))
                    .text_size(px(12.0))
                    .text_color(rgb(
                        if self.engine_error.is_some() || self.viewport_error.is_some() {
                            t.danger
                        } else {
                            t.text_secondary
                        },
                    ))
                    .child(state_text),
            )
            .into_any_element()
    }

    fn render_assets(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;
        let filters = ["All", "Scenes", "Meshes", "Materials", "Textures", "Prefabs"];
        let filtered: Vec<_> = self
            .assets_list
            .iter()
            .filter(|a| match self.asset_filter {
                1 => a.kind == AssetKind::Scene,
                2 => a.kind == AssetKind::Mesh,
                3 => matches!(a.kind, AssetKind::Material | AssetKind::MaterialInstance),
                4 => a.kind == AssetKind::Texture,
                5 => a.kind == AssetKind::Prefab,
                _ => true,
            })
            .collect();

        div()
            .flex()
            .flex_col()
            .gap(px(6.0))
            .size_full()
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(4.0))
                    .child(
                        div()
                            .px(px(8.0))
                            .h(px(22.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(10.5))
                            .bg(rgb(t.bg_well))
                            .border_1()
                            .border_color(rgb(t.border))
                            .text_color(rgb(t.text_secondary))
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, _, _, cx| {
                                    this.assets_list = Self::scan_assets_dir();
                                    this.status_note = SharedString::from("Assets refreshed");
                                    cx.notify();
                                }),
                            )
                            .child("Refresh"),
                    )
                    .children(filters.into_iter().enumerate().map(|(idx, label)| {
                        let active = self.asset_filter == idx;
                        div()
                            .px(px(7.0))
                            .h(px(22.0))
                            .rounded(px(3.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(10.5))
                            .bg(rgb(if active { 0x426bad } else { t.bg_well }))
                            .text_color(rgb(if active {
                                0xffffff
                            } else {
                                t.text_secondary
                            }))
                            .border_1()
                            .border_color(rgb(t.border))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.asset_filter = idx;
                                    cx.notify();
                                }),
                            )
                            .child(label)
                    }))
                    .child(
                        div()
                            .pl(px(6.0))
                            .text_size(px(10.5))
                            .text_color(rgb(t.text_muted))
                            .child(format!("{} items", filtered.len())),
                    ),
            )
            .child(
                div()
                    .flex_1()
                    .flex()
                    .flex_wrap()
                    .gap(px(6.0))
                    .overflow_hidden()
                    .children(filtered.into_iter().take(48).map(|entry| {
                        let (badge, badge_bg) = match entry.kind {
                            AssetKind::Scene => ("SCN", 0x2f3b4a),
                            AssetKind::Mesh => ("MSH", 0x252529),
                            AssetKind::Material => ("MAT", 0x2e6647),
                            AssetKind::MaterialInstance => ("MI", 0x33578a),
                            AssetKind::Texture => ("TEX", 0x75472e),
                            AssetKind::Prefab => ("PFB", 0x6b3d7a),
                        };
                        div()
                            .w(px(96.0))
                            .p(px(4.0))
                            .rounded(px(3.0))
                            .bg(rgb(t.bg_well))
                            .border_1()
                            .border_color(rgb(t.border))
                            .flex()
                            .flex_col()
                            .gap(px(3.0))
                            .child(
                                div()
                                    .h(px(34.0))
                                    .rounded(px(2.0))
                                    .bg(rgb(badge_bg))
                                    .flex()
                                    .items_center()
                                    .justify_center()
                                    .text_size(px(10.5))
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(rgb(0xf2f3f5))
                                    .child(badge),
                            )
                            .child(
                                div()
                                    .text_size(px(9.5))
                                    .text_color(rgb(t.text_secondary))
                                    .overflow_hidden()
                                    .child(entry.name.clone()),
                            )
                    })),
            )
    }

    fn render_profiler(&self) -> impl IntoElement {
        let t = self.theme;
        let ms = self.smoothed_frame_ms;
        let fps = if ms > 0.001 { 1000.0 / ms } else { 0.0 };
        let (w, h, ents, tris) = match self.frame_stats {
            Some(s) => (s.viewport_width, s.viewport_height, s.entity_count, s.triangle_count),
            None => (0, 0, self.entities.len() as u32, 0),
        };
        div()
            .flex()
            .flex_col()
            .gap(px(6.0))
            .size_full()
            .child(
                div()
                    .text_size(px(11.5))
                    .text_color(rgb(t.text_primary))
                    .child(format!(
                        "{ms:.2} ms | {fps:.1} fps | {w}x{h} | {ents} ent | {tris} tris"
                    )),
            )
            .child(render_profiler_graph(
                self.frame_history.clone(),
                self.frame_history_index,
                33.3,
            ))
    }

    fn render_dock(&self, zone: DockZone, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;
        let active_id = self.active_panel_id(zone);
        let tabs: Vec<_> = self.registry.panels_in_zone(zone).collect();
        let active_panel = self.panel_by_id(active_id);

        let body = match active_id {
            "core.hierarchy" => self.render_hierarchy(cx).into_any_element(),
            "core.inspector" => self.render_inspector(cx).into_any_element(),
            "core.viewport" => self.render_viewport(cx).into_any_element(),
            "core.assets" => self.render_assets(cx).into_any_element(),
            "core.profiler" => self.render_profiler().into_any_element(),
            _ => match active_panel {
                Some(panel) => div()
                    .text_size(px(12.0))
                    .text_color(rgb(t.text_secondary))
                    .child(panel.summary)
                    .into_any_element(),
                None => div()
                    .text_size(px(12.0))
                    .text_color(rgb(t.text_muted))
                    .child("No active panel")
                    .into_any_element(),
            },
        };

        let pad = if zone == DockZone::Center { 0.0 } else { 8.0 };

        div()
            .flex()
            .flex_col()
            .size_full()
            .bg(rgb(t.bg_panel))
            .border_1()
            .border_color(rgb(t.border))
            .child(
                div()
                    .h(px(28.0))
                    .px(px(6.0))
                    .flex()
                    .items_center()
                    .gap(px(4.0))
                    .bg(rgb(t.bg_sidebar))
                    .border_b_1()
                    .border_color(rgb(t.border))
                    .children(tabs.into_iter().map(|panel| {
                        let is_active = panel.id == active_id;
                        let panel_id = panel.id;
                        let title = if panel.status == PanelStatus::TodoUi {
                            panel.title.to_uppercase()
                        } else {
                            panel.title.to_uppercase()
                        };
                        div()
                            .px(px(8.0))
                            .h(px(20.0))
                            .rounded(px(2.0))
                            .flex()
                            .items_center()
                            .cursor_pointer()
                            .text_size(px(10.0))
                            .font_weight(FontWeight::SEMIBOLD)
                            .bg(rgb(if is_active { t.bg_selected } else { t.bg_sidebar }))
                            .text_color(rgb(if is_active {
                                t.text_primary
                            } else {
                                t.text_muted
                            }))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.set_active_panel(zone, panel_id);
                                    cx.notify();
                                }),
                            )
                            .child(title)
                    })),
            )
            .child(
                div()
                    .flex_1()
                    .min_h_0()
                    .p(px(pad))
                    .overflow_hidden()
                    .flex()
                    .flex_col()
                    .bg(rgb(if zone == DockZone::Center {
                        t.bg_well
                    } else {
                        t.bg_app
                    }))
                    .child(body),
            )
    }

    fn render_palette(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;
        let commands = self.registry.commands().to_vec();

        div()
            .absolute()
            .top(px(46.0))
            .left(px(0.0))
            .right(px(0.0))
            .flex()
            .justify_center()
            .child(
                div()
                    .w(px(440.0))
                    .p(px(10.0))
                    .rounded(px(6.0))
                    .bg(rgb(t.bg_panel))
                    .border_1()
                    .border_color(rgb(t.border_strong))
                    .flex()
                    .flex_col()
                    .gap(px(4.0))
                    .child(
                        div()
                            .pb(px(6.0))
                            .border_b_1()
                            .border_color(rgb(t.border))
                            .flex()
                            .justify_between()
                            .child(
                                div()
                                    .text_size(px(12.0))
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(rgb(t.text_primary))
                                    .child("Command Palette"),
                            )
                            .child(
                                div()
                                    .cursor_pointer()
                                    .text_size(px(11.0))
                                    .text_color(rgb(t.text_muted))
                                    .on_mouse_down(
                                        MouseButton::Left,
                                        cx.listener(|this, _, _, cx| {
                                            this.palette_open = false;
                                            cx.notify();
                                        }),
                                    )
                                    .child("Close"),
                            ),
                    )
                    .children(commands.into_iter().map(|cmd| {
                        let cmd_id = cmd.id;
                        let title = cmd.title;
                        let category = cmd.category;
                        let keybind = cmd.keybind.unwrap_or("");
                        div()
                            .px(px(8.0))
                            .h(px(26.0))
                            .rounded(px(4.0))
                            .flex()
                            .items_center()
                            .justify_between()
                            .cursor_pointer()
                            .hover(|s| s.bg(rgb(t.bg_hover)))
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.palette_open = false;
                                    this.run_command(cmd_id);
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .text_size(px(11.5))
                                    .text_color(rgb(t.text_primary))
                                    .child(format!("{category}: {title}")),
                            )
                            .child(
                                div()
                                    .text_size(px(10.5))
                                    .text_color(rgb(t.text_muted))
                                    .child(keybind),
                            )
                    })),
            )
    }

    fn render_status_bar(&self) -> impl IntoElement {
        let t = self.theme;
        div()
            .h(px(22.0))
            .w_full()
            .px(px(10.0))
            .flex()
            .items_center()
            .justify_between()
            .bg(rgb(t.bg_sidebar))
            .border_t_1()
            .border_color(rgb(t.border))
            .child(
                div()
                    .text_size(px(10.5))
                    .text_color(rgb(t.text_secondary))
                    .child(self.status_note.clone()),
            )
            .child(
                div()
                    .text_size(px(10.5))
                    .text_color(rgb(t.text_muted))
                    .child(format!(
                        "entities={} undo={} redo={}",
                        self.entities.len(),
                        self.undo_history.len(),
                        self.redo_history.len(),
                    )),
            )
    }
}

impl Focusable for EditorApp {
    fn focus_handle(&self, _cx: &App) -> FocusHandle {
        self.focus_handle.clone()
    }
}

impl Render for EditorApp {
    fn render(&mut self, _window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let t = self.theme;

        div()
            .relative()
            .size_full()
            .flex()
            .flex_col()
            .track_focus(&self.focus_handle)
            .bg(rgb(t.bg_app))
            .text_color(rgb(t.text_primary))
            .on_key_down(cx.listener(|this, event: &KeyDownEvent, _, cx| {
                this.on_key_down(event, cx);
            }))
            .on_key_up(cx.listener(|this, event: &KeyUpEvent, _, _cx| {
                this.on_key_up(event);
            }))
            .child(self.render_top_bar(cx))
            .child(
                div()
                    .flex_1()
                    .flex()
                    .flex_row()
                    .min_h_0()
                    .child(
                        div()
                            .w(px(250.0))
                            .h_full()
                            .child(self.render_dock(DockZone::Left, cx)),
                    )
                    .child(
                        div()
                            .flex_1()
                            .h_full()
                            .flex()
                            .flex_col()
                            .min_w_0()
                            .child(
                                div()
                                    .flex_1()
                                    .min_h_0()
                                    .child(self.render_dock(DockZone::Center, cx)),
                            )
                            .child(
                                div()
                                    .h(px(180.0))
                                    .child(self.render_dock(DockZone::Bottom, cx)),
                            ),
                    )
                    .child(
                        div()
                            .w(px(310.0))
                            .h_full()
                            .child(self.render_dock(DockZone::Right, cx)),
                    ),
            )
            .child(self.render_status_bar())
            .when(self.palette_open, |el| el.child(self.render_palette(cx)))
    }
}

fn main() {
    gpui_platform::application().run(|cx: &mut App| {
        cx.activate(true);
        let bounds = Bounds::centered(None, size(px(1440.0), px(900.0)), cx);
        let task = cx.open_window(
            WindowOptions {
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                titlebar: Some(gpui::TitlebarOptions {
                    title: Some(SharedString::from("Onora Editor")),
                    ..Default::default()
                }),
                ..Default::default()
            },
            |window, cx| cx.new(|cx| EditorApp::new(window, cx)),
        );
        cx.spawn(async move |cx| {
            if let Err(err) = task.await {
                eprintln!("onora_editor: failed to open window: {err:#}");
                let _ = cx.update(|cx| cx.quit());
            }
        })
        .detach();
    });
}
