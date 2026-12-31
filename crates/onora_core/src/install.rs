use crate::assets::{self, AssetMeta, AssetType};
use crate::errors::{OnoraError, Result};
use crate::project;
use crate::registry::AssetRegistry;
use crate::settings::write_json_atomic;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::collections::BTreeSet;
use std::fs;
use std::path::{Path, PathBuf};
use walkdir::WalkDir;

#[derive(Debug, Clone, Default)]
pub struct InstallOptions {
    pub pack_name: Option<String>,
    pub collection: Option<String>,
    pub tags: Vec<String>,
    pub origin: Option<String>,
    pub license: Option<String>,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct TextureSet {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub albedo: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub normal: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub roughness: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub metallic: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub ao: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub displacement: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct InstallReport {
    pub project_root: String,
    pub pack_name: String,
    pub dest_dir: String,
    pub collection: String,
    pub tags: Vec<String>,
    pub installed_files: Vec<String>,
    pub generated_materials: Vec<String>,
    pub total_bytes: u64,
    pub origin: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub license: Option<String>,
    pub warnings: Vec<String>,
}

pub fn install_source(project_root: &Path, source: &Path, options: &InstallOptions) -> Result<InstallReport> {
    if !source.exists() {
        return Err(OnoraError::not_found("Install source", source.display().to_string())
            .with_path(source.to_path_buf()));
    }

    let manifest = project::load_manifest(project_root)?;
    let assets_dir = project::project_assets_dir(project_root, &manifest);

    let (source_dir, _temp_guard) = if source.is_file()
        && source
            .extension()
            .and_then(|e| e.to_str())
            .map(|s| s.eq_ignore_ascii_case("zip"))
            .unwrap_or(false)
    {
        let tmp = extract_zip_to_temp(source)?;
        let path = tmp.clone();
        (path, Some(TempDirCleanup(tmp)))
    } else if source.is_dir() {
        (source.to_path_buf(), None)
    } else {
        return Err(OnoraError::invalid_argument(
            "source",
            format!("Unsupported install source '{}'. Pass a folder or .zip archive.", source.display()),
        )
        .with_path(source.to_path_buf()));
    };

    let raw_pack_name = options.pack_name.clone().unwrap_or_else(|| {
        source
            .file_stem()
            .map(|s| s.to_string_lossy().to_string())
            .unwrap_or_else(|| "imported_pack".to_string())
    });
    let pack_name = sanitize_name(&raw_pack_name);
    let dest_dir = assets_dir.join("packs").join(&pack_name);
    fs::create_dir_all(&dest_dir).map_err(|e| OnoraError::io(&dest_dir, e))?;

    let mut installed_files = Vec::new();
    let mut total_bytes = 0u64;
    let mut detected_license: Option<String> = options.license.clone();
    let mut tex_set = TextureSet::default();
    let mut warnings = Vec::new();

    for entry in WalkDir::new(&source_dir).into_iter().filter_map(|e| e.ok()) {
        if !entry.file_type().is_file() {
            continue;
        }
        let rel = entry.path().strip_prefix(&source_dir).unwrap_or(entry.path());
        let out_path = dest_dir.join(rel);
        if let Some(parent) = out_path.parent() {
            fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
        }
        let copied = fs::copy(entry.path(), &out_path).map_err(|e| OnoraError::io(&out_path, e))?;
        total_bytes += copied;

        let rel_to_project = out_path
            .strip_prefix(project_root)
            .unwrap_or(&out_path)
            .display()
            .to_string();
        installed_files.push(rel_to_project.clone());

        let lower_name = entry.file_name().to_string_lossy().to_lowercase();
        if detected_license.is_none() && (lower_name.contains("license") || lower_name.contains("licence")) {
            detected_license = Some(rel_to_project.clone());
        }

        if matches!(AssetType::infer(&out_path), Some(AssetType::Texture)) {
            classify_texture(&lower_name, &rel_to_project, &mut tex_set);
        }
    }

    installed_files.sort();

    let mut tag_set: BTreeSet<String> = BTreeSet::new();
    for t in &options.tags {
        tag_set.insert(t.to_lowercase());
    }
    let lower_pack = pack_name.to_lowercase();
    let mut detected_collection = options.collection.clone();
    let is_quixel = lower_pack.contains("quixel")
        || lower_pack.contains("megascan")
        || lower_pack.contains("fab")
        || tex_set.albedo.is_some() && tex_set.normal.is_some();
    if is_quixel {
        tag_set.insert("quixel".to_string());
    }
    for kw in [
        "concrete", "wood", "metal", "brick", "rock", "stone", "plaster", "foliage", "door",
        "floor", "wall", "tile", "moss", "rust", "prop",
    ] {
        if lower_pack.contains(kw) || installed_files.iter().any(|f| f.to_lowercase().contains(kw)) {
            tag_set.insert(kw.to_string());
            if detected_collection.is_none() {
                detected_collection = Some(kw.to_string());
            }
        }
    }
    let collection = detected_collection.unwrap_or_else(|| "packs".to_string());
    let tags: Vec<String> = tag_set.into_iter().collect();
    let origin = options
        .origin
        .clone()
        .unwrap_or_else(|| source.display().to_string());

    let mut generated_materials = Vec::new();
    if tex_set.albedo.is_some()
        || tex_set.normal.is_some()
        || tex_set.roughness.is_some()
        || tex_set.metallic.is_some()
        || tex_set.ao.is_some()
    {
        let mat_rel = format!("assets/materials/{pack_name}.material.json");
        let mat_path = project_root.join(&mat_rel);
        if let Some(parent) = mat_path.parent() {
            fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
        }
        let mat_doc = build_material_graph(&pack_name, &tex_set);
        write_json_atomic(&mat_path, &mat_doc)?;
        let mut meta = AssetMeta::new(AssetType::Material);
        meta.collection = collection.clone();
        meta.tags = tags.clone();
        meta.origin = Some(origin.clone());
        meta.license = detected_license.clone();
        assets::save_meta(&assets::meta_path_for(&mat_path), &meta)?;
        generated_materials.push(mat_rel);
    } else {
        warnings.push("No PBR texture set detected; skipped auto-material generation.".to_string());
    }

    for rel in &installed_files {
        let abs = project_root.join(rel);
        if let Some(asset_type) = AssetType::infer(&abs) {
            let (mut meta, _) = assets::ensure_meta(&abs, asset_type)?;
            meta.collection = collection.clone();
            for t in &tags {
                if !meta.tags.iter().any(|existing| existing == t) {
                    meta.tags.push(t.clone());
                }
            }
            meta.origin = Some(origin.clone());
            meta.license = detected_license.clone();
            assets::save_meta(&assets::meta_path_for(&abs), &meta)?;
        }
    }

    let reg = AssetRegistry::open(project_root)?;
    let scan = reg.scan_project(project_root)?;
    for d in scan.diagnostics {
        warnings.push(format!("{} ({}): {}", d.path, d.code, d.message));
    }
    let settings = crate::paths::XdgPaths::resolve()
        .and_then(|p| crate::settings::UserSettings::load(&p))
        .unwrap_or_default();
    if let Ok(thumb_report) = crate::thumbnails::bake_project_thumbnails(project_root, &settings, false) {
        for err in thumb_report.errors {
            warnings.push(format!("thumbnail: {err}"));
        }
    }

    Ok(InstallReport {
        project_root: project_root.display().to_string(),
        pack_name,
        dest_dir: dest_dir.display().to_string(),
        collection,
        tags,
        installed_files,
        generated_materials,
        total_bytes,
        origin,
        license: detected_license,
        warnings,
    })
}

fn classify_texture(lower_name: &str, rel_path: &str, set: &mut TextureSet) {
    if set.albedo.is_none()
        && (lower_name.contains("albedo")
            || lower_name.contains("basecolor")
            || lower_name.contains("base_color")
            || lower_name.contains("diffuse"))
    {
        set.albedo = Some(rel_path.to_string());
    } else if set.normal.is_none() && lower_name.contains("normal") {
        set.normal = Some(rel_path.to_string());
    } else if set.roughness.is_none() && lower_name.contains("rough") {
        set.roughness = Some(rel_path.to_string());
    } else if set.metallic.is_none() && lower_name.contains("metal") {
        set.metallic = Some(rel_path.to_string());
    } else if set.ao.is_none() && (lower_name.contains("_ao") || lower_name.contains("ambientocclusion") || lower_name.contains("occlusion")) {
        set.ao = Some(rel_path.to_string());
    } else if set.displacement.is_none() && (lower_name.contains("displacement") || lower_name.contains("height")) {
        set.displacement = Some(rel_path.to_string());
    }
}

fn sanitize_name(raw: &str) -> String {
    let mut out = String::with_capacity(raw.len());
    for c in raw.chars() {
        if c.is_ascii_alphanumeric() || c == '_' || c == '-' {
            out.push(c.to_ascii_lowercase());
        } else if c == ' ' || c == '.' {
            out.push('_');
        }
    }
    if out.is_empty() {
        "imported_pack".to_string()
    } else {
        out
    }
}

fn build_material_graph(name: &str, tex_set: &TextureSet) -> Value {
    let mut nodes: Vec<Value> = Vec::new();
    let mut edges: Vec<Value> = Vec::new();
    let mut next_guid: u64 = 1;
    let mut y: i32 = 40;

    if let Some(albedo) = &tex_set.albedo {
        let g = next_guid;
        next_guid += 1;
        nodes.push(json!({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "Base Color Map",
            "parameter": "base_color_map",
            "group": "Surface",
            "texture": albedo,
            "srgb": true,
            "x": 40,
            "y": y
        }));
        edges.push(json!({ "fromGuid": g, "fromPin": "RGB", "toGuid": 0, "toPin": "BaseColor" }));
        y += 180;
    }

    if let Some(roughness) = &tex_set.roughness {
        let g = next_guid;
        next_guid += 1;
        nodes.push(json!({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "Roughness Map",
            "parameter": "roughness_map",
            "group": "Surface",
            "texture": roughness,
            "srgb": false,
            "x": 40,
            "y": y
        }));
        edges.push(json!({ "fromGuid": g, "fromPin": "R", "toGuid": 0, "toPin": "Roughness" }));
        y += 180;
    }

    if let Some(metallic) = &tex_set.metallic {
        let g = next_guid;
        next_guid += 1;
        nodes.push(json!({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "Metallic Map",
            "parameter": "metallic_map",
            "group": "Surface",
            "texture": metallic,
            "srgb": false,
            "x": 40,
            "y": y
        }));
        edges.push(json!({ "fromGuid": g, "fromPin": "R", "toGuid": 0, "toPin": "Metallic" }));
        y += 180;
    }

    if let Some(ao) = &tex_set.ao {
        let g = next_guid;
        next_guid += 1;
        nodes.push(json!({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "AO Map",
            "parameter": "ao_map",
            "group": "Surface",
            "texture": ao,
            "srgb": false,
            "x": 40,
            "y": y
        }));
        edges.push(json!({ "fromGuid": g, "fromPin": "R", "toGuid": 0, "toPin": "AmbientOcclusion" }));
        y += 180;
    }

    if let Some(normal) = &tex_set.normal {
        let tex_g = next_guid;
        let two_g = next_guid + 1;
        let mul_g = next_guid + 2;
        let one_g = next_guid + 3;
        let sub_g = next_guid + 4;
        next_guid += 5;
        nodes.push(json!({
            "guid": tex_g,
            "type": "TextureSampleParameter2D",
            "name": "Normal Map",
            "parameter": "normal_map",
            "group": "Surface",
            "texture": normal,
            "srgb": false,
            "x": 40,
            "y": y
        }));
        nodes.push(json!({ "guid": two_g, "type": "Constant", "name": "Two", "x": 260, "y": y - 40, "values": [2.0] }));
        nodes.push(json!({ "guid": mul_g, "type": "Multiply", "name": "NormScale", "x": 380, "y": y }));
        nodes.push(json!({ "guid": one_g, "type": "Constant", "name": "One", "x": 460, "y": y - 40, "values": [1.0] }));
        nodes.push(json!({ "guid": sub_g, "type": "Subtract", "name": "NormUnpack", "x": 580, "y": y }));
        edges.push(json!({ "fromGuid": tex_g, "fromPin": "RGB", "toGuid": mul_g, "toPin": "A" }));
        edges.push(json!({ "fromGuid": two_g, "fromPin": "Value", "toGuid": mul_g, "toPin": "B" }));
        edges.push(json!({ "fromGuid": mul_g, "fromPin": "Out", "toGuid": sub_g, "toPin": "A" }));
        edges.push(json!({ "fromGuid": one_g, "fromPin": "Value", "toGuid": sub_g, "toPin": "B" }));
        edges.push(json!({ "fromGuid": sub_g, "fromPin": "Out", "toGuid": 0, "toPin": "Normal" }));
    }

    let _ = next_guid;
    json!({
        "name": name,
        "graph": {
            "version": 2,
            "props": {
                "blendMode": "opaque",
                "shadingModel": "default_lit",
                "twoSided": false
            },
            "nodes": nodes,
            "edges": edges
        }
    })
}

fn extract_zip_to_temp(archive: &Path) -> Result<PathBuf> {
    let listing = std::process::Command::new("unzip")
        .arg("-Z1")
        .arg(archive)
        .output()
        .map_err(|e| {
            OnoraError::new(
                "unzip_unavailable",
                format!("Failed to invoke 'unzip' for {}: {e}", archive.display()),
            )
            .with_hint("Install 'unzip' or extract the archive and pass the folder path.")
        })?;
    if !listing.status.success() {
        return Err(OnoraError::new(
            "unzip_failed",
            format!("Failed to inspect archive '{}'", archive.display()),
        )
        .with_path(archive.to_path_buf()));
    }
    let listing_text = String::from_utf8_lossy(&listing.stdout);
    for entry in listing_text.lines() {
        let p = Path::new(entry);
        if p.is_absolute()
            || entry.starts_with('/')
            || entry.starts_with('\\')
            || entry.contains("..\\")
            || p.components().any(|c| matches!(c, std::path::Component::ParentDir))
        {
            return Err(OnoraError::new(
                "unsafe_archive_entry",
                format!("Refusing to extract unsafe archive path '{entry}' from '{}'", archive.display()),
            )
            .with_path(archive.to_path_buf()));
        }
    }

    let unique = uuid::Uuid::new_v4().to_string();
    let dir = std::env::temp_dir().join(format!("onora_install_{unique}"));
    fs::create_dir_all(&dir).map_err(|e| OnoraError::io(&dir, e))?;
    let status = std::process::Command::new("unzip")
        .arg("-q")
        .arg("-o")
        .arg(archive)
        .arg("-d")
        .arg(&dir)
        .status()
        .map_err(|e| {
            OnoraError::new(
                "unzip_unavailable",
                format!("Failed to invoke 'unzip' for {}: {e}", archive.display()),
            )
            .with_hint("Install 'unzip' or extract the archive and pass the folder path.")
        })?;
    if !status.success() {
        let _ = fs::remove_dir_all(&dir);
        return Err(OnoraError::new(
            "unzip_failed",
            format!("Failed to extract archive '{}'", archive.display()),
        )
        .with_path(archive.to_path_buf()));
    }
    Ok(dir)
}

struct TempDirCleanup(PathBuf);

impl Drop for TempDirCleanup {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}
