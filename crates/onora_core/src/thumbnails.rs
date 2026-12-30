use crate::errors::{OnoraError, Result};
use crate::project;
use crate::registry::AssetRegistry;
use crate::settings::UserSettings;
use crate::toolchain;
use image::imageops::FilterType;
use serde::Serialize;
use serde_json::Value;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

pub const THUMBNAIL_SIZE: u32 = 128;

#[derive(Debug, Clone, Serialize)]
pub struct ThumbnailReport {
    pub project_root: String,
    pub baked: usize,
    pub skipped: usize,
    pub failed: usize,
    pub errors: Vec<String>,
}

pub fn thumbnail_file(project_root: &Path, guid: &str) -> PathBuf {
    project::project_thumbnails_dir(project_root).join(format!("{guid}.png"))
}

pub fn bake_project_thumbnails(
    project_root: &Path,
    settings: &UserSettings,
    force: bool,
) -> Result<ThumbnailReport> {
    let thumbs_dir = project::project_thumbnails_dir(project_root);
    fs::create_dir_all(&thumbs_dir).map_err(|e| OnoraError::io(&thumbs_dir, e))?;

    let reg = AssetRegistry::open(project_root)?;
    let assets = reg.list()?;
    let blender_cmd = toolchain::find_blender(settings)
        .path
        .map(|p| p.display().to_string());

    let mut baked = 0usize;
    let mut skipped = 0usize;
    let mut failed = 0usize;
    let mut errors = Vec::new();
    let mut mesh_jobs: Vec<(String, PathBuf, PathBuf)> = Vec::new();

    for asset in &assets {
        let out_path = thumbnail_file(project_root, &asset.guid);
        let source_path = project_root.join(&asset.path);
        match asset.asset_type.as_str() {
            "texture" => {
                if !force && is_fresh(&source_path, &out_path) {
                    skipped += 1;
                    continue;
                }
                match bake_image_thumb(&source_path, &out_path) {
                    Ok(()) => baked += 1,
                    Err(e) => {
                        failed += 1;
                        errors.push(format!("{}: {e}", asset.path));
                    }
                }
            }
            "material" => {
                let Some(tex_rel) = find_material_albedo_texture(&source_path) else {
                    skipped += 1;
                    continue;
                };
                let tex_path = project_root.join(&tex_rel);
                if !tex_path.exists() {
                    skipped += 1;
                    continue;
                }
                if !force && is_fresh(&source_path, &out_path) && is_fresh(&tex_path, &out_path) {
                    skipped += 1;
                    continue;
                }
                match bake_image_thumb(&tex_path, &out_path) {
                    Ok(()) => baked += 1,
                    Err(e) => {
                        failed += 1;
                        errors.push(format!("{} -> {tex_rel}: {e}", asset.path));
                    }
                }
            }
            "mesh" => {
                if !force && is_fresh(&source_path, &out_path) {
                    skipped += 1;
                    continue;
                }
                if blender_cmd.is_none() {
                    skipped += 1;
                    continue;
                }
                mesh_jobs.push((asset.path.clone(), source_path, out_path));
            }
            _ => {
                skipped += 1;
            }
        }
    }

    if let Some(cmd_str) = blender_cmd.as_deref() {
        let max_workers = std::thread::available_parallelism()
            .map(|n| n.get().clamp(1, 4))
            .unwrap_or(2);
        let chunk_size = (mesh_jobs.len() + max_workers - 1) / max_workers.max(1);
        if !mesh_jobs.is_empty() {
            let results: Vec<(usize, usize, Vec<String>)> = std::thread::scope(|scope| {
                let mut handles = Vec::new();
                for chunk in mesh_jobs.chunks(chunk_size.max(1)) {
                    handles.push(scope.spawn(move || {
                        let mut local_baked = 0usize;
                        let mut local_failed = 0usize;
                        let mut local_errors = Vec::new();
                        for (rel, src, out) in chunk {
                            match bake_mesh_thumb_blender(cmd_str, src, out) {
                                Ok(()) => local_baked += 1,
                                Err(e) => {
                                    local_failed += 1;
                                    local_errors.push(format!("{rel}: {e}"));
                                }
                            }
                        }
                        (local_baked, local_failed, local_errors)
                    }));
                }
                handles
                    .into_iter()
                    .filter_map(|h| h.join().ok())
                    .collect()
            });
            for (b, f, errs) in results {
                baked += b;
                failed += f;
                errors.extend(errs);
            }
        }
    }

    Ok(ThumbnailReport {
        project_root: project_root.display().to_string(),
        baked,
        skipped,
        failed,
        errors,
    })
}

fn is_fresh(source: &Path, thumb: &Path) -> bool {
    let Ok(src_meta) = fs::metadata(source) else {
        return false;
    };
    let Ok(dst_meta) = fs::metadata(thumb) else {
        return false;
    };
    let Ok(src_time) = src_meta.modified() else {
        return false;
    };
    let Ok(dst_time) = dst_meta.modified() else {
        return false;
    };
    dst_meta.len() > 0 && dst_time >= src_time
}

fn bake_image_thumb(source: &Path, out_path: &Path) -> std::result::Result<(), String> {
    let img = image::open(source).map_err(|e| format!("decode failed: {e}"))?;
    let resized = img.resize_to_fill(THUMBNAIL_SIZE, THUMBNAIL_SIZE, FilterType::Triangle);
    let tmp = out_path.with_extension("tmp.png");
    resized
        .save_with_format(&tmp, image::ImageFormat::Png)
        .map_err(|e| format!("encode failed: {e}"))?;
    fs::rename(&tmp, out_path).map_err(|e| format!("rename failed: {e}"))?;
    Ok(())
}

fn bake_mesh_thumb_blender(
    blender_cmd: &str,
    source: &Path,
    out_path: &Path,
) -> std::result::Result<(), String> {
    let parts: Vec<&str> = blender_cmd.split_whitespace().collect();
    let Some((prog, args)) = parts.split_first() else {
        return Err("empty blender command".to_string());
    };
    let tmp = out_path.with_extension("tmp.png");
    let src_escaped = source.display().to_string().replace('\\', "\\\\").replace('\'', "\\'");
    let tmp_escaped = tmp.display().to_string().replace('\\', "\\\\").replace('\'', "\\'");

    let import_op = match source
        .extension()
        .and_then(|e| e.to_str())
        .map(|e| e.to_ascii_lowercase())
        .as_deref()
    {
        Some("fbx") => format!("bpy.ops.import_scene.fbx(filepath='{src_escaped}')"),
        _ => format!("bpy.ops.import_scene.gltf(filepath='{src_escaped}')"),
    };

    let script = [
        "import bpy, mathutils".to_string(),
        "bpy.ops.wm.read_factory_settings(use_empty=True)".to_string(),
        import_op,
        "scene = bpy.context.scene".to_string(),
        "meshes = [o for o in scene.objects if o.type == 'MESH']".to_string(),
        "if not meshes: raise RuntimeError('no mesh objects found')".to_string(),
        "mn = mathutils.Vector((1e9, 1e9, 1e9))".to_string(),
        "mx = mathutils.Vector((-1e9, -1e9, -1e9))".to_string(),
        "for o in meshes:".to_string(),
        "    for corner in o.bound_box:".to_string(),
        "        wc = o.matrix_world @ mathutils.Vector(corner)".to_string(),
        "        mn.x, mn.y, mn.z = min(mn.x, wc.x), min(mn.y, wc.y), min(mn.z, wc.z)".to_string(),
        "        mx.x, mx.y, mx.z = max(mx.x, wc.x), max(mx.y, wc.y), max(mx.z, wc.z)".to_string(),
        "center = (mn + mx) * 0.5".to_string(),
        "diag = max((mx - mn).length, 0.25)".to_string(),
        "cam_data = bpy.data.cameras.new('Cam')".to_string(),
        "cam = bpy.data.objects.new('Cam', cam_data)".to_string(),
        "scene.collection.objects.link(cam)".to_string(),
        "scene.camera = cam".to_string(),
        "cam.location = center + mathutils.Vector((diag * 0.9, -diag * 1.1, diag * 0.75))".to_string(),
        "cam.rotation_euler = (center - cam.location).to_track_quat('-Z', 'Y').to_euler()".to_string(),
        "scene.render.engine = 'BLENDER_WORKBENCH'".to_string(),
        format!("scene.render.resolution_x = {THUMBNAIL_SIZE}"),
        format!("scene.render.resolution_y = {THUMBNAIL_SIZE}"),
        "scene.render.image_settings.file_format = 'PNG'".to_string(),
        format!("scene.render.filepath = '{tmp_escaped}'"),
        "bpy.ops.render.render(write_still=True)".to_string(),
    ]
    .join("\n");

    let output = Command::new(prog)
        .args(args)
        .arg("--background")
        .arg("--python-expr")
        .arg(&script)
        .stdout(Stdio::null())
        .stderr(Stdio::piped())
        .output()
        .map_err(|e| format!("failed to launch blender '{blender_cmd}': {e}"))?;
    if !output.status.success() {
        let stderr = String::from_utf8_lossy(&output.stderr);
        let tail = stderr.lines().rev().take(3).collect::<Vec<_>>().join(" | ");
        return Err(format!("blender render failed: {tail}"));
    }
    if !tmp.exists() {
        return Err("blender did not write thumbnail output".to_string());
    }
    fs::rename(&tmp, out_path).map_err(|e| format!("rename failed: {e}"))?;
    Ok(())
}

fn find_material_albedo_texture(mat_path: &Path) -> Option<String> {
    let raw = fs::read_to_string(mat_path).ok()?;
    let val: Value = serde_json::from_str(&raw).ok()?;
    let nodes = val.get("graph")?.get("nodes")?.as_array()?;
    let mut fallback: Option<String> = None;
    for node in nodes {
        let node_type = node.get("type").and_then(|v| v.as_str()).unwrap_or("");
        if node_type != "TextureSampleParameter2D" && node_type != "TextureSample" {
            continue;
        }
        let Some(tex) = node.get("texture").and_then(|v| v.as_str()) else {
            continue;
        };
        if tex.is_empty() {
            continue;
        }
        let srgb = node.get("srgb").and_then(|v| v.as_bool()).unwrap_or(false);
        let param = node
            .get("parameter")
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .to_lowercase();
        if srgb || param.contains("base_color") || param.contains("albedo") || param.contains("diffuse") {
            return Some(tex.to_string());
        }
        if fallback.is_none() {
            fallback = Some(tex.to_string());
        }
    }
    fallback
}
