use gpui::{
    canvas, fill, hsla, point, px, rgb, Bounds, IntoElement, PathBuilder, Pixels, Point, Size,
    Styled, Window,
};
use onora_editor_core::{GizmoAxis, GizmoMode};
use onora_engine::{Engine, Vec2, Vec3};

pub const GIZMO_COLOR_X: u32 = 0xcc4448;
pub const GIZMO_COLOR_Y: u32 = 0x48ac5c;
pub const GIZMO_COLOR_Z: u32 = 0x4480d6;
pub const GIZMO_COLOR_ACTIVE: u32 = 0xfacc15;
pub const GIZMO_COLOR_CENTER: u32 = 0xf2f3f5;

#[derive(Clone, Debug, Default)]
pub struct GizmoOverlayGeometry {
    pub origin: Vec2,
    pub x_tip: Vec2,
    pub y_tip: Vec2,
    pub z_tip: Vec2,
    pub world_len: f32,
    pub ring_x: Vec<Vec2>,
    pub ring_y: Vec<Vec2>,
    pub ring_z: Vec<Vec2>,
}

pub fn vec3_dot(a: Vec3, b: Vec3) -> f32 {
    a.x * b.x + a.y * b.y + a.z * b.z
}

pub fn vec3_sub(a: Vec3, b: Vec3) -> Vec3 {
    Vec3 {
        x: a.x - b.x,
        y: a.y - b.y,
        z: a.z - b.z,
    }
}

pub fn vec3_add(a: Vec3, b: Vec3) -> Vec3 {
    Vec3 {
        x: a.x + b.x,
        y: a.y + b.y,
        z: a.z + b.z,
    }
}

pub fn vec3_scale(v: Vec3, s: f32) -> Vec3 {
    Vec3 {
        x: v.x * s,
        y: v.y * s,
        z: v.z * s,
    }
}

pub fn vec3_cross(a: Vec3, b: Vec3) -> Vec3 {
    Vec3 {
        x: a.y * b.z - a.z * b.y,
        y: a.z * b.x - a.x * b.z,
        z: a.x * b.y - a.y * b.x,
    }
}

pub fn vec3_normalize(v: Vec3) -> Vec3 {
    let len = (v.x * v.x + v.y * v.y + v.z * v.z).sqrt();
    if len <= 1e-6 {
        Vec3 { x: 0.0, y: 0.0, z: 0.0 }
    } else {
        vec3_scale(v, 1.0 / len)
    }
}

pub fn build_translation_plane_normal(axis: Vec3, origin: Vec3, ray_origin: Vec3) -> Vec3 {
    let cam_to_model = vec3_normalize(vec3_sub(origin, ray_origin));
    let ortho = vec3_cross(axis, cam_to_model);
    let normal = vec3_cross(axis, ortho);
    let len = (normal.x * normal.x + normal.y * normal.y + normal.z * normal.z).sqrt();
    if len <= 1e-5 {
        cam_to_model
    } else {
        vec3_scale(normal, 1.0 / len)
    }
}

pub fn intersect_ray_plane(
    ray_origin: Vec3,
    ray_dir: Vec3,
    plane_point: Vec3,
    plane_normal: Vec3,
) -> Option<Vec3> {
    let denom = vec3_dot(ray_dir, plane_normal);
    if denom.abs() < 1e-4 {
        return None;
    }
    let t = vec3_dot(vec3_sub(plane_point, ray_origin), plane_normal) / denom;
    if !t.is_finite() || t < 0.0 {
        return None;
    }
    Some(vec3_add(ray_origin, vec3_scale(ray_dir, t)))
}

pub fn signed_angle_on_plane(from: Vec3, to: Vec3, normal: Vec3) -> f32 {
    let f = vec3_normalize(from);
    let t = vec3_normalize(to);
    let c = vec3_cross(f, t);
    let y = vec3_dot(c, normal);
    let x = vec3_dot(f, t);
    y.atan2(x)
}

pub fn mat3_from_euler_yxz(deg: Vec3) -> [[f32; 3]; 3] {
    let rx = deg.x.to_radians();
    let ry = deg.y.to_radians();
    let rz = deg.z.to_radians();
    let (sx, cx) = rx.sin_cos();
    let (sy, cy) = ry.sin_cos();
    let (sz, cz) = rz.sin_cos();
    [
        [cy * cz + sy * sx * sz, -cy * sz + sy * sx * cz, sy * cx],
        [cx * sz, cx * cz, -sx],
        [-sy * cz + cy * sx * sz, sy * sz + cy * sx * cz, cy * cx],
    ]
}

pub fn mat3_axis_angle(axis: Vec3, angle_rad: f32) -> [[f32; 3]; 3] {
    let a = vec3_normalize(axis);
    let (s, c) = angle_rad.sin_cos();
    let t = 1.0 - c;
    [
        [
            t * a.x * a.x + c,
            t * a.x * a.y - s * a.z,
            t * a.x * a.z + s * a.y,
        ],
        [
            t * a.x * a.y + s * a.z,
            t * a.y * a.y + c,
            t * a.y * a.z - s * a.x,
        ],
        [
            t * a.x * a.z - s * a.y,
            t * a.y * a.z + s * a.x,
            t * a.z * a.z + c,
        ],
    ]
}

pub fn mat3_mul(a: [[f32; 3]; 3], b: [[f32; 3]; 3]) -> [[f32; 3]; 3] {
    let mut out = [[0.0f32; 3]; 3];
    for r in 0..3 {
        for c in 0..3 {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
        }
    }
    out
}

pub fn euler_yxz_from_mat3(m: [[f32; 3]; 3]) -> Vec3 {
    let sx = (-m[1][2]).clamp(-1.0, 1.0);
    let rx = sx.asin();
    let cx = rx.cos();
    let (ry, rz) = if cx.abs() > 1e-4 {
        (m[0][2].atan2(m[2][2]), m[1][0].atan2(m[1][1]))
    } else {
        ((-m[2][0]).atan2(m[0][0]), 0.0)
    };
    Vec3 {
        x: rx.to_degrees(),
        y: ry.to_degrees(),
        z: rz.to_degrees(),
    }
}

pub fn apply_axis_angle_rotation(start_deg: Vec3, axis: Vec3, angle_rad: f32) -> Vec3 {
    let r_start = mat3_from_euler_yxz(start_deg);
    let r_delta = mat3_axis_angle(axis, angle_rad);
    euler_yxz_from_mat3(mat3_mul(r_delta, r_start))
}

fn rotate_euler_yxz(v: Vec3, deg: Vec3) -> Vec3 {
    let rx = deg.x.to_radians();
    let ry = deg.y.to_radians();
    let rz = deg.z.to_radians();
    let (sz, cz) = rz.sin_cos();
    let (sx, cx) = rx.sin_cos();
    let (sy, cy) = ry.sin_cos();
    let z1 = Vec3 {
        x: v.x * cz - v.y * sz,
        y: v.x * sz + v.y * cz,
        z: v.z,
    };
    let x1 = Vec3 {
        x: z1.x,
        y: z1.y * cx - z1.z * sx,
        z: z1.y * sx + z1.z * cx,
    };
    Vec3 {
        x: x1.x * cy + x1.z * sy,
        y: x1.y,
        z: -x1.x * sy + x1.z * cy,
    }
}

pub fn gizmo_axes_world(local: bool, rot_deg: Vec3) -> (Vec3, Vec3, Vec3) {
    let x = Vec3 { x: 1.0, y: 0.0, z: 0.0 };
    let y = Vec3 { x: 0.0, y: 1.0, z: 0.0 };
    let z = Vec3 { x: 0.0, y: 0.0, z: 1.0 };
    if local {
        (
            rotate_euler_yxz(x, rot_deg),
            rotate_euler_yxz(y, rot_deg),
            rotate_euler_yxz(z, rot_deg),
        )
    } else {
        (x, y, z)
    }
}

fn add_scaled(a: Vec3, b: Vec3, s: f32) -> Vec3 {
    Vec3 {
        x: a.x + b.x * s,
        y: a.y + b.y * s,
        z: a.z + b.z * s,
    }
}

pub fn intersect_ray_sphere(origin: Vec3, dir: Vec3, center: Vec3, radius: f32) -> Option<f32> {
    let oc = vec3_sub(origin, center);
    let b = vec3_dot(oc, dir);
    let c = vec3_dot(oc, oc) - radius * radius;
    let disc = b * b - c;
    if disc < 0.0 {
        return None;
    }
    let sqrt_disc = disc.sqrt();
    let mut t = -b - sqrt_disc;
    if t < 0.0 {
        t = -b + sqrt_disc;
    }
    if t < 0.0 {
        None
    } else {
        Some(t)
    }
}

pub fn intersect_ray_aabb(
    ro: Vec3,
    rd: Vec3,
    box_min: Vec3,
    box_max: Vec3,
) -> Option<f32> {
    let mut t_min = 0.0f32;
    let mut t_max = f32::MAX;
    let ro_a = [ro.x, ro.y, ro.z];
    let rd_a = [rd.x, rd.y, rd.z];
    let min_a = [box_min.x, box_min.y, box_min.z];
    let max_a = [box_max.x, box_max.y, box_max.z];
    for axis in 0..3 {
        if rd_a[axis].abs() < 1e-7 {
            if ro_a[axis] < min_a[axis] || ro_a[axis] > max_a[axis] {
                return None;
            }
            continue;
        }
        let inv_d = 1.0 / rd_a[axis];
        let mut t0 = (min_a[axis] - ro_a[axis]) * inv_d;
        let mut t1 = (max_a[axis] - ro_a[axis]) * inv_d;
        if t0 > t1 {
            std::mem::swap(&mut t0, &mut t1);
        }
        t_min = t_min.max(t0);
        t_max = t_max.min(t1);
        if t_max < t_min {
            return None;
        }
    }
    Some(t_min)
}

pub fn mat3_transpose(m: [[f32; 3]; 3]) -> [[f32; 3]; 3] {
    [
        [m[0][0], m[1][0], m[2][0]],
        [m[0][1], m[1][1], m[2][1]],
        [m[0][2], m[1][2], m[2][2]],
    ]
}

pub fn mat3_mul_vec3(m: [[f32; 3]; 3], v: Vec3) -> Vec3 {
    Vec3 {
        x: m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
        y: m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
        z: m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z,
    }
}

pub fn pick_entity_obb_distance(
    ray_origin: Vec3,
    ray_dir: Vec3,
    pos: Vec3,
    rot_deg: Vec3,
    scale: Vec3,
) -> Option<f32> {
    let r = mat3_from_euler_yxz(rot_deg);
    let r_inv = mat3_transpose(r);
    let d_ro = vec3_sub(ray_origin, pos);
    let rot_ro = mat3_mul_vec3(r_inv, d_ro);
    let rot_rd = mat3_mul_vec3(r_inv, ray_dir);
    let sx = if scale.x.abs() > 1e-5 { scale.x } else { 1e-5 };
    let sy = if scale.y.abs() > 1e-5 { scale.y } else { 1e-5 };
    let sz = if scale.z.abs() > 1e-5 { scale.z } else { 1e-5 };
    let local_ro = Vec3 {
        x: rot_ro.x / sx,
        y: rot_ro.y / sy,
        z: rot_ro.z / sz,
    };
    let local_rd = Vec3 {
        x: rot_rd.x / sx,
        y: rot_rd.y / sy,
        z: rot_rd.z / sz,
    };
    let half = Vec3 {
        x: 0.5,
        y: 0.5,
        z: 0.5,
    };
    let local_t = intersect_ray_aabb(
        local_ro,
        local_rd,
        Vec3 {
            x: -half.x,
            y: -half.y,
            z: -half.z,
        },
        half,
    )?;
    let local_hit = vec3_add(local_ro, vec3_scale(local_rd, local_t));
    let scaled_hit = Vec3 {
        x: local_hit.x * sx,
        y: local_hit.y * sy,
        z: local_hit.z * sz,
    };
    let world_hit = vec3_add(pos, mat3_mul_vec3(r, scaled_hit));
    let diff = vec3_sub(world_hit, ray_origin);
    Some((diff.x * diff.x + diff.y * diff.y + diff.z * diff.z).sqrt())
}

fn project_to_uv(
    engine: &Engine,
    world_pos: Vec3,
    engine_w: f32,
    engine_h: f32,
) -> Option<Vec2> {
    if engine_w <= 1.0 || engine_h <= 1.0 {
        return None;
    }
    let px = engine.world_to_screen(world_pos).ok()?;
    if !px.x.is_finite() || !px.y.is_finite() {
        return None;
    }
    Some(Vec2 {
        x: px.x / engine_w,
        y: px.y / engine_h,
    })
}

pub fn build_gizmo_geometry(
    engine: &Engine,
    world_origin: Vec3,
    rot_deg: Vec3,
    mode: GizmoMode,
    local: bool,
    vp_w: f32,
    vp_h: f32,
    engine_w: f32,
    engine_h: f32,
) -> Option<GizmoOverlayGeometry> {
    if mode == GizmoMode::Select || vp_w < 32.0 || vp_h < 32.0 {
        return None;
    }
    let origin = project_to_uv(engine, world_origin, engine_w, engine_h)?;
    let (ax, ay, az) = gizmo_axes_world(local && mode != GizmoMode::Scale, rot_deg);

    let probe_len = 1.0f32;
    let uv_x = project_to_uv(engine, add_scaled(world_origin, ax, probe_len), engine_w, engine_h);
    let uv_y = project_to_uv(engine, add_scaled(world_origin, ay, probe_len), engine_w, engine_h);
    let uv_z = project_to_uv(engine, add_scaled(world_origin, az, probe_len), engine_w, engine_h);

    let mut avg_px = 0.0f32;
    let mut n = 0.0f32;
    for tip in [uv_x, uv_y, uv_z].into_iter().flatten() {
        let dx = (tip.x - origin.x) * vp_w;
        let dy = (tip.y - origin.y) * vp_h;
        let d = (dx * dx + dy * dy).sqrt();
        if d > 1.0 {
            avg_px += d;
            n += 1.0;
        }
    }
    let world_len = if n > 0.0 {
        (86.0 / (avg_px / n)).clamp(0.15, 25.0)
    } else {
        1.2
    };

    let x_tip = project_to_uv(engine, add_scaled(world_origin, ax, world_len), engine_w, engine_h)
        .unwrap_or(origin);
    let y_tip = project_to_uv(engine, add_scaled(world_origin, ay, world_len), engine_w, engine_h)
        .unwrap_or(origin);
    let z_tip = project_to_uv(engine, add_scaled(world_origin, az, world_len), engine_w, engine_h)
        .unwrap_or(origin);

    let mut ring_x = Vec::new();
    let mut ring_y = Vec::new();
    let mut ring_z = Vec::new();

    if mode == GizmoMode::Rotate {
        let segs = 36usize;
        let r = world_len * 0.92;
        ring_x.reserve(segs + 1);
        ring_y.reserve(segs + 1);
        ring_z.reserve(segs + 1);
        for i in 0..=segs {
            let a = (i as f32 / segs as f32) * std::f32::consts::TAU;
            let (s, c) = a.sin_cos();
            let wx = add_scaled(add_scaled(world_origin, ay, c * r), az, s * r);
            let wy = add_scaled(add_scaled(world_origin, ax, c * r), az, s * r);
            let wz = add_scaled(add_scaled(world_origin, ax, c * r), ay, s * r);
            if let Some(p) = project_to_uv(engine, wx, engine_w, engine_h) {
                ring_x.push(p);
            }
            if let Some(p) = project_to_uv(engine, wy, engine_w, engine_h) {
                ring_y.push(p);
            }
            if let Some(p) = project_to_uv(engine, wz, engine_w, engine_h) {
                ring_z.push(p);
            }
        }
    }

    Some(GizmoOverlayGeometry {
        origin,
        x_tip,
        y_tip,
        z_tip,
        world_len,
        ring_x,
        ring_y,
        ring_z,
    })
}

fn draw_line(window: &mut Window, a: Point<Pixels>, b: Point<Pixels>, color: u32, width: f32) {
    let mut builder = PathBuilder::stroke(px(width));
    builder.move_to(a);
    builder.line_to(b);
    if let Ok(path) = builder.build() {
        window.paint_path(path, rgb(color));
    }
}

fn draw_arrow_head(window: &mut Window, origin: Point<Pixels>, tip: Point<Pixels>, color: u32) {
    let dx = (tip.x - origin.x).as_f32();
    let dy = (tip.y - origin.y).as_f32();
    let len = (dx * dx + dy * dy).sqrt();
    if len < 4.0 {
        return;
    }
    let ux = dx / len;
    let uy = dy / len;
    let nx = -uy;
    let ny = ux;
    let head_len = 13.0f32;
    let half_w = 5.5f32;
    let base = point(px(tip.x.as_f32() - ux * head_len), px(tip.y.as_f32() - uy * head_len));
    let left = point(px(base.x.as_f32() + nx * half_w), px(base.y.as_f32() + ny * half_w));
    let right = point(px(base.x.as_f32() - nx * half_w), px(base.y.as_f32() - ny * half_w));
    let mut builder = PathBuilder::fill();
    builder.move_to(tip);
    builder.line_to(left);
    builder.line_to(right);
    builder.close();
    if let Ok(path) = builder.build() {
        window.paint_path(path, rgb(color));
    }
}

fn draw_cube_tip(window: &mut Window, tip: Point<Pixels>, color: u32) {
    let s = 9.0f32;
    let bounds = Bounds::new(
        point(px(tip.x.as_f32() - s * 0.5), px(tip.y.as_f32() - s * 0.5)),
        Size::new(px(s), px(s)),
    );
    window.paint_quad(fill(bounds, rgb(color)));
}

fn draw_polyline(window: &mut Window, pts: &[Vec2], ox: f32, oy: f32, bw: f32, bh: f32, color: u32, width: f32) {
    if pts.len() < 2 {
        return;
    }
    let mut builder = PathBuilder::stroke(px(width));
    builder.move_to(point(px(ox + pts[0].x * bw), px(oy + pts[0].y * bh)));
    for p in &pts[1..] {
        builder.line_to(point(px(ox + p.x * bw), px(oy + p.y * bh)));
    }
    if let Ok(path) = builder.build() {
        window.paint_path(path, rgb(color));
    }
}

pub fn render_gizmo_canvas(
    geom: Option<GizmoOverlayGeometry>,
    mode: GizmoMode,
    hovered_axis: GizmoAxis,
    active_axis: GizmoAxis,
) -> impl IntoElement {
    canvas(
        |_bounds, _window, _cx| (),
        move |bounds, (), window, _cx| {
            let Some(g) = geom.as_ref() else {
                return;
            };
            let ox = bounds.origin.x.as_f32();
            let oy = bounds.origin.y.as_f32();
            let bw = bounds.size.width.as_f32();
            let bh = bounds.size.height.as_f32();
            if bw <= 1.0 || bh <= 1.0 {
                return;
            }
            let origin = point(px(ox + g.origin.x * bw), px(oy + g.origin.y * bh));
            let x_tip = point(px(ox + g.x_tip.x * bw), px(oy + g.x_tip.y * bh));
            let y_tip = point(px(ox + g.y_tip.x * bw), px(oy + g.y_tip.y * bh));
            let z_tip = point(px(ox + g.z_tip.x * bw), px(oy + g.z_tip.y * bh));

            let axis_color = |axis: GizmoAxis, base: u32| -> (u32, f32) {
                if active_axis == axis || hovered_axis == axis {
                    (GIZMO_COLOR_ACTIVE, 3.6)
                } else {
                    (base, 2.4)
                }
            };

            match mode {
                GizmoMode::Select => {}
                GizmoMode::Move => {
                    for (axis, tip, base) in [
                        (GizmoAxis::X, x_tip, GIZMO_COLOR_X),
                        (GizmoAxis::Y, y_tip, GIZMO_COLOR_Y),
                        (GizmoAxis::Z, z_tip, GIZMO_COLOR_Z),
                    ] {
                        let (col, w) = axis_color(axis, base);
                        draw_line(window, origin, tip, col, w);
                        draw_arrow_head(window, origin, tip, col);
                    }
                    let cs = 7.0f32;
                    let cbounds = Bounds::new(
                        point(px(origin.x.as_f32() - cs * 0.5), px(origin.y.as_f32() - cs * 0.5)),
                        Size::new(px(cs), px(cs)),
                    );
                    window.paint_quad(fill(cbounds, rgb(GIZMO_COLOR_CENTER)));
                }
                GizmoMode::Scale => {
                    for (axis, tip, base) in [
                        (GizmoAxis::X, x_tip, GIZMO_COLOR_X),
                        (GizmoAxis::Y, y_tip, GIZMO_COLOR_Y),
                        (GizmoAxis::Z, z_tip, GIZMO_COLOR_Z),
                    ] {
                        let (col, w) = axis_color(axis, base);
                        draw_line(window, origin, tip, col, w);
                        draw_cube_tip(window, tip, col);
                    }
                    let cs = 8.0f32;
                    let cbounds = Bounds::new(
                        point(px(origin.x.as_f32() - cs * 0.5), px(origin.y.as_f32() - cs * 0.5)),
                        Size::new(px(cs), px(cs)),
                    );
                    window.paint_quad(fill(cbounds, rgb(GIZMO_COLOR_CENTER)));
                }
                GizmoMode::Rotate => {
                    let (cx, wx) = axis_color(GizmoAxis::X, GIZMO_COLOR_X);
                    let (cy, wy) = axis_color(GizmoAxis::Y, GIZMO_COLOR_Y);
                    let (cz, wz) = axis_color(GizmoAxis::Z, GIZMO_COLOR_Z);
                    draw_polyline(window, &g.ring_x, ox, oy, bw, bh, cx, wx);
                    draw_polyline(window, &g.ring_y, ox, oy, bw, bh, cy, wy);
                    draw_polyline(window, &g.ring_z, ox, oy, bw, bh, cz, wz);
                }
            }
        },
    )
    .size_full()
}

pub fn hit_test_rotate_rings(
    cursor: Vec2,
    geom: &GizmoOverlayGeometry,
    threshold_px: f32,
) -> GizmoAxis {
    let mut best_axis = GizmoAxis::None;
    let mut best_dist = threshold_px;
    for (axis, pts) in [
        (GizmoAxis::X, &geom.ring_x),
        (GizmoAxis::Y, &geom.ring_y),
        (GizmoAxis::Z, &geom.ring_z),
    ] {
        for pair in pts.windows(2) {
            let d = onora_editor_core::gizmo::point_to_segment_distance_2d(cursor, pair[0], pair[1]);
            if d < best_dist {
                best_dist = d;
                best_axis = axis;
            }
        }
    }
    best_axis
}

pub fn render_profiler_graph(samples: Vec<f32>, head: usize, max_ms: f32) -> impl IntoElement {
    canvas(
        |_bounds, _window, _cx| (),
        move |bounds, (), window, _cx| {
            window.paint_quad(fill(bounds, rgb(0x080809)));
            let w = bounds.size.width.as_f32();
            let h = bounds.size.height.as_f32();
            if w <= 4.0 || h <= 4.0 || samples.is_empty() {
                return;
            }
            let ox = bounds.origin.x.as_f32();
            let oy = bounds.origin.y.as_f32();

            let target_y = oy + h - (16.67 / max_ms).clamp(0.0, 1.0) * h;
            let mut ref_line = PathBuilder::stroke(px(1.0));
            ref_line.move_to(point(px(ox), px(target_y)));
            ref_line.line_to(point(px(ox + w), px(target_y)));
            if let Ok(path) = ref_line.build() {
                window.paint_path(path, hsla(0.0, 0.0, 0.5, 0.28));
            }

            let n = samples.len();
            let mut builder = PathBuilder::stroke(px(1.5));
            for i in 0..n {
                let idx = (head + i) % n;
                let v = samples[idx].clamp(0.0, max_ms);
                let x = ox + (i as f32 / (n.saturating_sub(1).max(1)) as f32) * w;
                let y = oy + h - 2.0 - (v / max_ms) * (h - 4.0);
                if i == 0 {
                    builder.move_to(point(px(x), px(y)));
                } else {
                    builder.line_to(point(px(x), px(y)));
                }
            }
            if let Ok(path) = builder.build() {
                window.paint_path(path, rgb(0xf2f3f5));
            }
        },
    )
    .w_full()
    .h(px(64.0))
    .border_1()
    .border_color(rgb(0x1a1a1d))
}
