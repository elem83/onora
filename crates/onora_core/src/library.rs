use crate::assets::{self, AssetMeta, AssetRecord, AssetType};
use crate::errors::{OnoraError, Result};
use crate::paths::XdgPaths;
use crate::project;
use crate::registry::AssetRegistry;
use crate::settings::UserSettings;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use sha2::{Digest, Sha256};
use std::collections::BTreeSet;
use std::fs;
use std::path::{Component, Path, PathBuf};
use walkdir::WalkDir;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct LibraryAsset {
    pub name: String,
    pub path: String,
    pub asset_type: String,
    pub root: String,
    pub size_bytes: u64,
    #[serde(default)]
    pub metadata: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub thumbnail_path: Option<String>,
}

#[derive(Debug, Clone, Default)]
pub struct LibraryFilter {
    pub query: Option<String>,
    pub asset_type: Option<String>,
    pub root: Option<String>,
}

#[derive(Debug, Clone, Default)]
pub struct LibraryImportOptions {
    pub name: Option<String>,
    pub collection: Option<String>,
    pub tags: Vec<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct LibraryImportReport {
    pub source: String,
    pub destination: String,
    pub asset: AssetRecord,
    pub copied_files: Vec<String>,
    pub collection: String,
    pub tags: Vec<String>,
}

pub fn effective_library_roots(paths: &XdgPaths, settings: &UserSettings) -> Vec<PathBuf> {
    let mut roots = Vec::new();
    let default_root = paths.library_dir();
    roots.push(default_root);
    for raw in &settings.library_dirs {
        let path = PathBuf::from(raw);
        if !roots.iter().any(|p| p == &path) {
            roots.push(path);
        }
    }
    roots
}

pub fn scan_library_assets(paths: &XdgPaths, settings: &UserSettings) -> Result<Vec<LibraryAsset>> {
    let roots = effective_library_roots(paths, settings);
    let mut assets = Vec::new();
    for root in roots {
        if !root.exists() {
            continue;
        }
        let root_label = root.display().to_string();
        for entry in WalkDir::new(&root).into_iter().filter_map(|e| e.ok()) {
            if !entry.file_type().is_file() {
                continue;
            }
            let path = entry.path();
            let Some(asset_type) = AssetType::infer(path) else {
                continue;
            };
            let name = path
                .file_stem()
                .map(|s| s.to_string_lossy().to_string())
                .unwrap_or_else(|| path.display().to_string());
            let meta = entry.metadata().ok();
            let size_bytes = meta.as_ref().map(|m| m.len()).unwrap_or(0);
            let metadata = asset_metadata_summary(path, asset_type);
            let thumbnail_path = if asset_type == AssetType::Texture {
                texture_thumbnail(paths, path, meta.as_ref().and_then(|m| m.modified().ok()))
            } else {
                None
            };
            assets.push(LibraryAsset {
                name,
                path: path.display().to_string(),
                asset_type: asset_type.as_str().to_string(),
                root: root_label.clone(),
                size_bytes,
                metadata,
                thumbnail_path,
            });
        }
    }
    assets.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()).then(a.path.cmp(&b.path)));
    Ok(assets)
}

pub fn filter_library_assets(assets: Vec<LibraryAsset>, filter: &LibraryFilter) -> Vec<LibraryAsset> {
    let terms: Vec<String> = filter
        .query
        .as_deref()
        .unwrap_or("")
        .split_whitespace()
        .map(|term| term.to_lowercase())
        .collect();
    let type_filter = filter.asset_type.as_ref().map(|s| s.to_lowercase());
    let root_filter = filter.root.as_ref().map(|s| s.to_lowercase());
    assets
        .into_iter()
        .filter(|asset| {
            if let Some(kind) = &type_filter
                && asset.asset_type.to_lowercase() != *kind
            {
                return false;
            }
            if let Some(root) = &root_filter
                && !asset.root.to_lowercase().contains(root)
            {
                return false;
            }
            for term in &terms {
                let hay = format!("{} {} {} {}", asset.name, asset.path, asset.asset_type, asset.root).to_lowercase();
                if !hay.contains(term) {
                    return false;
                }
            }
            true
        })
        .collect()
}

pub fn import_asset(
    project_root: &Path,
    asset: &LibraryAsset,
    options: &LibraryImportOptions,
) -> Result<LibraryImportReport> {
    let source = PathBuf::from(&asset.path);
    if !source.exists() {
        return Err(OnoraError::not_found("Library asset", asset.path.clone()).with_path(source));
    }
    let asset_type = AssetType::infer(&source)
        .ok_or_else(|| OnoraError::invalid_argument("asset", "Unsupported library asset type"))?;
    let manifest = project::load_manifest(project_root)?;
    let assets_dir = project::project_assets_dir(project_root, &manifest);
    let collection = options
        .collection
        .clone()
        .filter(|c| !c.trim().is_empty())
        .unwrap_or_else(|| asset_type.default_collection().to_string());
    let dest_dir = assets_dir.join(&collection);
    fs::create_dir_all(&dest_dir).map_err(|e| OnoraError::io(&dest_dir, e))?;

    let requested_name = options
        .name
        .clone()
        .filter(|n| !n.trim().is_empty())
        .unwrap_or_else(|| {
            source
                .file_name()
                .map(|n| n.to_string_lossy().to_string())
                .unwrap_or_else(|| asset.name.clone())
        });
    let dest = unique_destination(&dest_dir, &requested_name);
    if let Some(parent) = dest.parent() {
        fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
    }
    fs::copy(&source, &dest).map_err(|e| OnoraError::io(&dest, e))?;
    let mut copied_files = vec![rel_to(project_root, &dest)];

    if source
        .extension()
        .and_then(|e| e.to_str())
        .map(|e| e.eq_ignore_ascii_case("gltf"))
        .unwrap_or(false)
    {
        for rel in gltf_external_uris(&source)? {
            let src_uri = source.parent().unwrap_or_else(|| Path::new(".")).join(&rel);
            if !src_uri.is_file() {
                continue;
            }
            let dst_uri = dest.parent().unwrap_or_else(|| Path::new(".")).join(&rel);
            if let Some(parent) = dst_uri.parent() {
                fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
            }
            fs::copy(&src_uri, &dst_uri).map_err(|e| OnoraError::io(&dst_uri, e))?;
            copied_files.push(rel_to(project_root, &dst_uri));
        }
    }

    let mut tags: Vec<String> = BTreeSet::from_iter(
        options
            .tags
            .iter()
            .map(|t| t.trim().to_lowercase())
            .filter(|t| !t.is_empty()),
    )
    .into_iter()
    .collect();
    if tags.is_empty() {
        tags.push(collection.clone());
    }

    let mut meta = AssetMeta::new(asset_type);
    meta.collection = collection.clone();
    meta.tags = tags.clone();
    meta.origin = Some(format!("library:{}", asset.root));
    assets::save_meta(&assets::meta_path_for(&dest), &meta)?;

    let registry = AssetRegistry::open(project_root)?;
    let report = registry.scan_project(project_root)?;
    if report.errors > 0 {
        let rel = rel_to(project_root, &dest);
        for diag in &report.diagnostics {
            if diag.path == rel && diag.severity == "error" {
                return Err(OnoraError::new(
                    "library_import_failed",
                    format!("{}", diag.message),
                ));
            }
        }
    }
    let rel = rel_to(project_root, &dest);
    let record = registry.info(&rel)?;
    Ok(LibraryImportReport {
        source: asset.path.clone(),
        destination: rel,
        asset: record,
        copied_files,
        collection,
        tags,
    })
}


fn asset_metadata_summary(path: &Path, asset_type: AssetType) -> String {
    match asset_type {
        AssetType::Texture => match image::image_dimensions(path) {
            Ok((w, h)) => format!("{w}x{h}"),
            Err(_) => String::new(),
        },
        AssetType::Mesh => gltf_stats(path).unwrap_or_else(|| "mesh".to_string()),
        AssetType::Material | AssetType::MaterialInstance => "material".to_string(),
        AssetType::Scene => "scene".to_string(),
        AssetType::Prefab => "prefab".to_string(),
        AssetType::LightingRig => "lighting".to_string(),
        AssetType::InputConfig => "input".to_string(),
    }
}

fn gltf_stats(path: &Path) -> Option<String> {
    let ext = path.extension()?.to_string_lossy().to_lowercase();
    let json = if ext == "gltf" {
        fs::read_to_string(path).ok()?
    } else if ext == "glb" {
        let bytes = fs::read(path).ok()?;
        if bytes.len() < 20 || &bytes[0..4] != b"glTF" {
            return None;
        }
        let chunk_len = u32::from_le_bytes([bytes[12], bytes[13], bytes[14], bytes[15]]) as usize;
        let chunk_type = &bytes[16..20];
        if chunk_type != b"JSON" || 20 + chunk_len > bytes.len() {
            return None;
        }
        String::from_utf8_lossy(&bytes[20..20 + chunk_len]).to_string()
    } else {
        return None;
    };
    let doc: Value = serde_json::from_str(&json).ok()?;
    let mut triangles = 0u64;
    let mut vertices = 0u64;
    if let Some(meshes) = doc.get("meshes").and_then(|v| v.as_array()) {
        for mesh in meshes {
            if let Some(prims) = mesh.get("primitives").and_then(|v| v.as_array()) {
                for prim in prims {
                    if let Some(acc) = prim.get("indices").and_then(|v| v.as_u64()) {
                        if let Some(accessors) = doc.get("accessors").and_then(|v| v.as_array()) {
                            if let Some(count) = accessors.get(acc as usize).and_then(|a| a.get("count")).and_then(|v| v.as_u64()) {
                                triangles += count / 3;
                            }
                        }
                    }
                    if let Some(acc) = prim.get("attributes").and_then(|a| a.get("POSITION")).and_then(|v| v.as_u64()) {
                        if let Some(accessors) = doc.get("accessors").and_then(|v| v.as_array()) {
                            if let Some(count) = accessors.get(acc as usize).and_then(|a| a.get("count")).and_then(|v| v.as_u64()) {
                                vertices += count;
                            }
                        }
                    }
                }
            }
        }
    }
    if triangles > 0 {
        Some(format!("{triangles} tris, {vertices} verts"))
    } else if vertices > 0 {
        Some(format!("{vertices} verts"))
    } else {
        Some("mesh".to_string())
    }
}

fn texture_thumbnail(paths: &XdgPaths, path: &Path, modified: Option<std::time::SystemTime>) -> Option<String> {
    let mut hasher = Sha256::new();
    hasher.update(path.to_string_lossy().as_bytes());
    if let Some(time) = modified {
        hasher.update(time.duration_since(std::time::UNIX_EPOCH).ok()?.as_nanos().to_le_bytes());
    }
    let digest = hasher.finalize();
    let mut hex = String::with_capacity(16);
    for b in &digest[..8] {
        hex.push_str(&format!("{b:02x}"));
    }
    let dir = paths.cache_dir.join("library_thumbs");
    fs::create_dir_all(&dir).ok()?;
    let out = dir.join(format!("{hex}.png"));
    if !out.exists() {
        let img = image::open(path).ok()?;
        let thumb = img.thumbnail(128, 128);
        thumb.save(&out).ok()?;
    }
    Some(out.display().to_string())
}

fn unique_destination(dir: &Path, file_name: &str) -> PathBuf {
    let requested = Path::new(file_name);
    let stem = requested
        .file_stem()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| file_name.to_string());
    let ext = requested.extension().map(|e| e.to_string_lossy().to_string());
    let mut candidate = dir.join(file_name);
    let mut index = 1usize;
    while candidate.exists() {
        let next_name = match &ext {
            Some(ext) => format!("{stem}_{index}.{ext}"),
            None => format!("{stem}_{index}"),
        };
        candidate = dir.join(next_name);
        index += 1;
    }
    candidate
}

fn rel_to(root: &Path, path: &Path) -> String {
    path.strip_prefix(root)
        .unwrap_or(path)
        .display()
        .to_string()
}

fn gltf_external_uris(path: &Path) -> Result<Vec<PathBuf>> {
    let raw = fs::read_to_string(path).map_err(|e| OnoraError::io(path, e))?;
    let doc: Value = serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(path, e))?;
    let mut out = Vec::new();
    for key in ["buffers", "images"] {
        if let Some(items) = doc.get(key).and_then(|v| v.as_array()) {
            for item in items {
                let Some(uri) = item.get("uri").and_then(|v| v.as_str()) else {
                    continue;
                };
                if uri.starts_with("data:") || uri.starts_with("http://") || uri.starts_with("https://") {
                    continue;
                }
                let decoded = decode_percent(uri);
                let rel = PathBuf::from(decoded);
                if rel.is_absolute() || rel.components().any(|c| matches!(c, Component::ParentDir)) {
                    continue;
                }
                if !out.contains(&rel) {
                    out.push(rel);
                }
            }
        }
    }
    Ok(out)
}

fn decode_percent(input: &str) -> String {
    let bytes = input.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0usize;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            let hex = std::str::from_utf8(&bytes[i + 1..i + 3]).unwrap_or("");
            if let Ok(value) = u8::from_str_radix(hex, 16) {
                out.push(value);
                i += 3;
                continue;
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).to_string()
}
