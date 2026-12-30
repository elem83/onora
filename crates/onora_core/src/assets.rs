use crate::errors::{OnoraError, Result};
use crate::settings::write_json_atomic;
use crate::{ENGINE_VERSION, SCHEMA_VERSION};
use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use sha2::{Digest, Sha256};
use std::collections::BTreeSet;
use std::fs::{self, File};
use std::io::{BufReader, Read};
use std::path::{Path, PathBuf};
use uuid::Uuid;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AssetType {
    Mesh,
    Texture,
    Material,
    MaterialInstance,
    Scene,
    Prefab,
    LightingRig,
    InputConfig,
}

impl AssetType {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Mesh => "mesh",
            Self::Texture => "texture",
            Self::Material => "material",
            Self::MaterialInstance => "material_instance",
            Self::Scene => "scene",
            Self::Prefab => "prefab",
            Self::LightingRig => "lighting_rig",
            Self::InputConfig => "input_config",
        }
    }

    pub fn parse(s: &str) -> Option<Self> {
        match s {
            "mesh" => Some(Self::Mesh),
            "texture" => Some(Self::Texture),
            "material" => Some(Self::Material),
            "material_instance" => Some(Self::MaterialInstance),
            "scene" => Some(Self::Scene),
            "prefab" => Some(Self::Prefab),
            "lighting_rig" => Some(Self::LightingRig),
            "input_config" => Some(Self::InputConfig),
            _ => None,
        }
    }

    pub fn default_collection(self) -> &'static str {
        match self {
            Self::Mesh => "meshes",
            Self::Texture => "textures",
            Self::Material | Self::MaterialInstance => "materials",
            Self::Scene => "scenes",
            Self::Prefab => "prefabs",
            Self::LightingRig => "lighting",
            Self::InputConfig => "config",
        }
    }

    pub fn default_recipe(self) -> &'static str {
        match self {
            Self::Mesh => "mesh_default",
            Self::Texture => "texture_default",
            Self::Material => "material_default",
            Self::MaterialInstance => "material_instance_default",
            Self::Scene => "scene_default",
            Self::Prefab => "prefab_default",
            Self::LightingRig => "lighting_rig_default",
            Self::InputConfig => "input_config_default",
        }
    }

    pub fn infer(path: &Path) -> Option<Self> {
        let name = path.file_name()?.to_string_lossy().to_lowercase();
        if name.ends_with(".meta") {
            return None;
        }
        if name.ends_with(".scene.json") {
            return Some(Self::Scene);
        }
        if name.ends_with(".material_instance.json") {
            return Some(Self::MaterialInstance);
        }
        if name.ends_with(".material.json") || name.ends_with(".material_function.json") {
            return Some(Self::Material);
        }
        if name.ends_with(".prefab.json") {
            return Some(Self::Prefab);
        }
        if name.ends_with(".lighting.json") {
            return Some(Self::LightingRig);
        }
        if name == "input.json" || name.ends_with(".input.json") {
            return Some(Self::InputConfig);
        }
        match path.extension()?.to_string_lossy().to_lowercase().as_str() {
            "gltf" | "glb" | "fbx" => Some(Self::Mesh),
            "png" | "jpg" | "jpeg" | "tga" | "exr" | "hdr" | "ktx2" | "dds" => Some(Self::Texture),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AssetStatus {
    New,
    Queued,
    Importing,
    Ready,
    Warning,
    Error,
}

impl AssetStatus {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::New => "new",
            Self::Queued => "queued",
            Self::Importing => "importing",
            Self::Ready => "ready",
            Self::Warning => "warning",
            Self::Error => "error",
        }
    }

    pub fn parse(s: &str) -> Self {
        match s {
            "new" => Self::New,
            "queued" => Self::Queued,
            "importing" => Self::Importing,
            "ready" => Self::Ready,
            "warning" => Self::Warning,
            "error" => Self::Error,
            _ => Self::Warning,
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AssetMeta {
    pub version: u32,
    pub guid: String,
    pub asset_type: AssetType,
    pub recipe: String,
    pub recipe_version: u32,
    #[serde(default)]
    pub tags: Vec<String>,
    #[serde(default)]
    pub collection: String,
    #[serde(default)]
    pub settings: Map<String, Value>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub origin: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub license: Option<String>,
    #[serde(flatten)]
    pub extra: Map<String, Value>,
}

impl AssetMeta {
    pub fn new(asset_type: AssetType) -> Self {
        Self {
            version: SCHEMA_VERSION,
            guid: Uuid::new_v4().to_string(),
            asset_type,
            recipe: asset_type.default_recipe().to_string(),
            recipe_version: 1,
            tags: Vec::new(),
            collection: asset_type.default_collection().to_string(),
            settings: Map::new(),
            origin: None,
            license: None,
            extra: Map::new(),
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AssetDiagnostic {
    pub guid: String,
    pub path: String,
    pub severity: String,
    pub code: String,
    pub message: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub hint: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AssetRecord {
    pub guid: String,
    pub name: String,
    pub path: String,
    pub asset_type: String,
    pub collection: String,
    pub tags: Vec<String>,
    pub recipe: String,
    pub recipe_version: u32,
    pub status: String,
    pub source_hash: String,
    pub cache_key: String,
    pub size_bytes: u64,
    pub last_modified: i64,
    pub last_imported: i64,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub origin: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub license: Option<String>,
    #[serde(default)]
    pub diagnostics: Vec<AssetDiagnostic>,
    #[serde(default)]
    pub dependencies: Vec<String>,
    #[serde(default)]
    pub used_by: Vec<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub thumbnail_path: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ScanReport {
    pub project_root: String,
    pub scanned_files: usize,
    pub created_metas: usize,
    pub ready: usize,
    pub warnings: usize,
    pub errors: usize,
    pub removed_stale: usize,
    pub diagnostics: Vec<AssetDiagnostic>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ValidationReport {
    pub project_root: String,
    pub ok: bool,
    pub asset_count: usize,
    pub error_count: usize,
    pub warning_count: usize,
    pub diagnostics: Vec<AssetDiagnostic>,
}

pub fn meta_path_for(asset_path: &Path) -> PathBuf {
    let mut name = asset_path.as_os_str().to_os_string();
    name.push(".meta");
    PathBuf::from(name)
}

pub fn asset_path_from_meta(meta_path: &Path) -> Option<PathBuf> {
    let s = meta_path.to_str()?;
    s.strip_suffix(".meta").map(PathBuf::from)
}

pub fn load_meta(meta_path: &Path) -> Result<AssetMeta> {
    let raw = fs::read_to_string(meta_path).map_err(|e| OnoraError::io(meta_path, e))?;
    serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(meta_path, e))
}

pub fn save_meta(meta_path: &Path, meta: &AssetMeta) -> Result<()> {
    write_json_atomic(meta_path, meta)
}

pub fn ensure_meta(asset_path: &Path, asset_type: AssetType) -> Result<(AssetMeta, bool)> {
    let mp = meta_path_for(asset_path);
    if mp.exists() {
        Ok((load_meta(&mp)?, false))
    } else {
        let meta = AssetMeta::new(asset_type);
        save_meta(&mp, &meta)?;
        Ok((meta, true))
    }
}

pub fn hash_file_sha256(path: &Path) -> Result<String> {
    let file = File::open(path).map_err(|e| OnoraError::io(path, e))?;
    let mut reader = BufReader::with_capacity(65_536, file);
    let mut hasher = Sha256::new();
    let mut buf = [0u8; 65_536];
    loop {
        let read = reader.read(&mut buf).map_err(|e| OnoraError::io(path, e))?;
        if read == 0 {
            break;
        }
        hasher.update(&buf[..read]);
    }
    Ok(to_hex(&hasher.finalize()))
}

pub fn compute_cache_key(source_hash: &str, meta: &AssetMeta) -> String {
    let mut hasher = Sha256::new();
    hasher.update(source_hash.as_bytes());
    hasher.update(b":");
    hasher.update(meta.recipe.as_bytes());
    hasher.update(b":");
    hasher.update(meta.recipe_version.to_string().as_bytes());
    hasher.update(b":");
    hasher.update(ENGINE_VERSION.as_bytes());
    hasher.update(b":");
    if let Ok(settings_json) = serde_json::to_string(&meta.settings) {
        hasher.update(settings_json.as_bytes());
    }
    to_hex(&hasher.finalize())
}

fn to_hex(bytes: &[u8]) -> String {
    let mut s = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        s.push_str(&format!("{b:02x}"));
    }
    s
}

pub fn extract_json_references(path: &Path, asset_type: AssetType) -> Result<Vec<String>> {
    if !matches!(
        asset_type,
        AssetType::Scene
            | AssetType::Material
            | AssetType::MaterialInstance
            | AssetType::Prefab
            | AssetType::LightingRig
    ) {
        return Ok(Vec::new());
    }
    let raw = fs::read_to_string(path).map_err(|e| OnoraError::io(path, e))?;
    let value: Value = serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(path, e))?;
    let mut refs = BTreeSet::new();
    collect_refs(&value, &mut refs);
    Ok(refs.into_iter().collect())
}

fn collect_refs(value: &Value, out: &mut BTreeSet<String>) {
    match value {
        Value::Object(map) => {
            for (k, v) in map {
                if let Value::String(s) = v {
                    let key = k.as_str();
                    if matches!(
                        key,
                        "asset"
                            | "texture"
                            | "albedo"
                            | "normal"
                            | "roughness"
                            | "metallic"
                            | "ao"
                            | "displacement"
                            | "baseColorTexture"
                            | "normalTexture"
                            | "roughnessTexture"
                            | "materialAsset"
                            | "prefab"
                            | "guid"
                    ) && !s.trim().is_empty()
                    {
                        out.insert(s.clone());
                    }
                } else {
                    collect_refs(v, out);
                }
            }
        }
        Value::Array(items) => {
            for item in items {
                collect_refs(item, out);
            }
        }
        _ => {}
    }
}

pub fn looks_like_file_ref(s: &str) -> bool {
    s.contains('/')
        || s.ends_with(".gltf")
        || s.ends_with(".glb")
        || s.ends_with(".fbx")
        || s.ends_with(".png")
        || s.ends_with(".jpg")
        || s.ends_with(".jpeg")
        || s.ends_with(".tga")
        || s.ends_with(".exr")
        || s.ends_with(".hdr")
        || s.ends_with(".ktx2")
        || s.ends_with(".dds")
        || s.ends_with(".json")
}
