use onora_engine::{Ray, Transform, Vec2, Vec3};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GizmoMode {
    Select,
    Move,
    Rotate,
    Scale,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GizmoAxis {
    None,
    X,
    Y,
    Z,
}

#[derive(Clone, Copy, Debug)]
pub struct GizmoDragState {
    pub axis: GizmoAxis,
    pub mode: GizmoMode,
    pub start_transform: Transform,
    pub start_hit: Vec3,
    pub snap_step: f32,
}

fn dot(a: Vec3, b: Vec3) -> f32 {
    a.x * b.x + a.y * b.y + a.z * b.z
}

fn sub(a: Vec3, b: Vec3) -> Vec3 {
    Vec3 {
        x: a.x - b.x,
        y: a.y - b.y,
        z: a.z - b.z,
    }
}

fn add(a: Vec3, b: Vec3) -> Vec3 {
    Vec3 {
        x: a.x + b.x,
        y: a.y + b.y,
        z: a.z + b.z,
    }
}

fn scale(v: Vec3, s: f32) -> Vec3 {
    Vec3 {
        x: v.x * s,
        y: v.y * s,
        z: v.z * s,
    }
}

fn dist2d(a: Vec2, b: Vec2) -> f32 {
    let dx = a.x - b.x;
    let dy = a.y - b.y;
    (dx * dx + dy * dy).sqrt()
}

pub fn axis_direction(axis: GizmoAxis) -> Vec3 {
    match axis {
        GizmoAxis::X => Vec3 {
            x: 1.0,
            y: 0.0,
            z: 0.0,
        },
        GizmoAxis::Y => Vec3 {
            x: 0.0,
            y: 1.0,
            z: 0.0,
        },
        GizmoAxis::Z => Vec3 {
            x: 0.0,
            y: 0.0,
            z: 1.0,
        },
        GizmoAxis::None => Vec3 {
            x: 0.0,
            y: 0.0,
            z: 0.0,
        },
    }
}

pub fn point_to_segment_distance_2d(p: Vec2, a: Vec2, b: Vec2) -> f32 {
    let abx = b.x - a.x;
    let aby = b.y - a.y;
    let len_sq = abx * abx + aby * aby;
    if len_sq <= 1e-6 {
        return dist2d(p, a);
    }
    let t = (((p.x - a.x) * abx + (p.y - a.y) * aby) / len_sq).clamp(0.0, 1.0);
    dist2d(
        p,
        Vec2 {
            x: a.x + abx * t,
            y: a.y + aby * t,
        },
    )
}

pub fn hit_test_axes_2d(
    cursor: Vec2,
    origin_screen: Vec2,
    x_tip: Vec2,
    y_tip: Vec2,
    z_tip: Vec2,
    threshold_px: f32,
) -> GizmoAxis {
    let dx = point_to_segment_distance_2d(cursor, origin_screen, x_tip);
    let dy = point_to_segment_distance_2d(cursor, origin_screen, y_tip);
    let dz = point_to_segment_distance_2d(cursor, origin_screen, z_tip);
    let mut best_axis = GizmoAxis::None;
    let mut best_dist = threshold_px;
    if dx < best_dist {
        best_dist = dx;
        best_axis = GizmoAxis::X;
    }
    if dy < best_dist {
        best_dist = dy;
        best_axis = GizmoAxis::Y;
    }
    if dz < best_dist {
        best_axis = GizmoAxis::Z;
    }
    best_axis
}

pub fn closest_point_on_axis(ray: Ray, origin: Vec3, axis: Vec3) -> Vec3 {
    let w0 = sub(origin, ray.origin);
    let a = dot(axis, axis);
    let b = dot(axis, ray.direction);
    let c = dot(ray.direction, ray.direction);
    let d = dot(axis, w0);
    let e = dot(ray.direction, w0);
    let denom = a * c - b * b;
    if denom.abs() < 1e-6 {
        return origin;
    }
    let t = (b * e - c * d) / denom;
    add(origin, scale(axis, t))
}

pub fn snap_value(value: f32, step: f32) -> f32 {
    if step <= 0.0 {
        return value;
    }
    (value / step).round() * step
}

pub fn compute_drag_transform(drag: &GizmoDragState, ray: Ray) -> Transform {
    let axis = axis_direction(drag.axis);
    let hit = closest_point_on_axis(ray, drag.start_transform.position, axis);
    let delta = dot(sub(hit, drag.start_hit), axis);
    let snapped = snap_value(delta, drag.snap_step);
    let mut out = drag.start_transform;
    match drag.mode {
        GizmoMode::Move => {
            out.position = add(drag.start_transform.position, scale(axis, snapped));
        }
        GizmoMode::Scale => {
            let factor = (1.0 + snapped).max(0.01);
            match drag.axis {
                GizmoAxis::X => out.scale.x = drag.start_transform.scale.x * factor,
                GizmoAxis::Y => out.scale.y = drag.start_transform.scale.y * factor,
                GizmoAxis::Z => out.scale.z = drag.start_transform.scale.z * factor,
                GizmoAxis::None => {}
            }
        }
        GizmoMode::Rotate => {
            let deg = snapped * 45.0;
            match drag.axis {
                GizmoAxis::X => out.rotation_deg.x = drag.start_transform.rotation_deg.x + deg,
                GizmoAxis::Y => out.rotation_deg.y = drag.start_transform.rotation_deg.y + deg,
                GizmoAxis::Z => out.rotation_deg.z = drag.start_transform.rotation_deg.z + deg,
                GizmoAxis::None => {}
            }
        }
        GizmoMode::Select => {}
    }
    out
}
