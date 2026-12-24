use crate::errors::{OnoraError, Result};
use crate::paths::XdgPaths;
use crate::settings::{write_json_atomic, UserSettings};
use crate::template::{self, TemplateKind, TemplateVars};
use crate::{ENGINE_VERSION, SCHEMA_VERSION};
use chrono::Utc;
use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use std::fs;
use std::path::{Path, PathBuf};
use uuid::Uuid;
use walkdir::WalkDir;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ProjectManifest {
    pub version: u32,
    pub id: String,
    pub name: String,
    pub template: String,
    pub engine_version: String,
    pub asset_root: String,
    pub created_at: String,
    #[serde(default)]
    pub modules: Vec<String>,
    #[serde(flatten)]
    pub extra: Map<String, Value>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ProjectIndexEntry {
    pub id: String,
    pub name: String,
    pub path: String,
    pub last_opened: String,
    #[serde(default)]
    pub archived: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ProjectIndex {
    pub version: u32,
    #[serde(default)]
    pub projects: Vec<ProjectIndexEntry>,
}

impl Default for ProjectIndex {
    fn default() -> Self {
        Self {
            version: SCHEMA_VERSION,
            projects: Vec::new(),
        }
    }
}

#[derive(Debug, Clone, Serialize)]
pub struct ProjectSummary {
    pub id: String,
    pub name: String,
    pub path: String,
    pub exists: bool,
    pub archived: bool,
    pub last_opened: String,
    pub scene_count: usize,
    pub asset_count: usize,
    pub source_bytes: u64,
    pub cache_bytes: u64,
    pub health: &'static str,
}

#[derive(Debug, Clone, Serialize)]
pub struct ProjectInfo {
    pub manifest: ProjectManifest,
    pub root: String,
    pub scene_count: usize,
    pub asset_count: usize,
    pub source_bytes: u64,
    pub cache_bytes: u64,
    pub thumbnails_bytes: u64,
    pub daemon_socket: String,
    pub scenes: Vec<String>,
    pub health: &'static str,
    pub issues: Vec<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct CreateProjectResult {
    pub manifest: ProjectManifest,
    pub root: String,
    pub created_files: Vec<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct RepairReport {
    pub root: String,
    pub actions: Vec<String>,
    pub ok: bool,
}

pub fn project_meta_dir(root: &Path) -> PathBuf {
    root.join(".onora")
}

pub fn project_manifest_path(root: &Path) -> PathBuf {
    project_meta_dir(root).join("project.json")
}

pub fn project_cache_dir(root: &Path) -> PathBuf {
    project_meta_dir(root).join("cache")
}

pub fn project_thumbnails_dir(root: &Path) -> PathBuf {
    project_meta_dir(root).join("thumbnails")
}

pub fn project_registry_path(root: &Path) -> PathBuf {
    project_meta_dir(root).join("registry.db")
}

pub fn project_assets_dir(root: &Path, manifest: &ProjectManifest) -> PathBuf {
    root.join(&manifest.asset_root)
}

impl ProjectIndex {
    pub fn load(paths: &XdgPaths) -> Result<Self> {
        let file = paths.projects_index_file();
        if !file.exists() {
            return Ok(Self::default());
        }
        let raw = fs::read_to_string(&file).map_err(|e| OnoraError::io(&file, e))?;
        serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(&file, e))
    }

    pub fn save(&self, paths: &XdgPaths) -> Result<()> {
        let file = paths.projects_index_file();
        if let Some(parent) = file.parent() {
            fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
        }
        write_json_atomic(&file, self)
    }

    pub fn upsert(&mut self, manifest: &ProjectManifest, root: &Path) {
        let now = Utc::now().to_rfc3339();
        let path_str = root.display().to_string();
        if let Some(existing) = self
            .projects
            .iter_mut()
            .find(|p| p.id == manifest.id || p.path == path_str)
        {
            existing.id = manifest.id.clone();
            existing.name = manifest.name.clone();
            existing.path = path_str;
            existing.last_opened = now;
            existing.archived = false;
        } else {
            self.projects.push(ProjectIndexEntry {
                id: manifest.id.clone(),
                name: manifest.name.clone(),
                path: path_str,
                last_opened: now,
                archived: false,
            });
        }
    }
}

pub fn validate_project_name(name: &str) -> Result<()> {
    let trimmed = name.trim();
    if trimmed.is_empty() {
        return Err(OnoraError::invalid_argument("name", "Project name cannot be empty."));
    }
    if trimmed.contains('/') || trimmed.contains('\\') || trimmed == "." || trimmed == ".." {
        return Err(OnoraError::invalid_argument(
            "name",
            format!("Project name '{trimmed}' cannot contain path separators."),
        ));
    }
    Ok(())
}

pub fn create_project(
    paths: &XdgPaths,
    name: &str,
    template_kind: TemplateKind,
    parent_dir: &Path,
) -> Result<CreateProjectResult> {
    validate_project_name(name)?;
    let root = parent_dir.join(name);
    if root.exists() {
        let is_empty = fs::read_dir(&root)
            .map_err(|e| OnoraError::io(&root, e))?
            .next()
            .is_none();
        if !is_empty {
            return Err(OnoraError::already_exists(
                &root,
                format!("Target directory '{}' already exists and is not empty", root.display()),
            )
            .with_hint("Choose a different project name or an empty directory."));
        }
    }
    fs::create_dir_all(&root).map_err(|e| OnoraError::io(&root, e))?;
    let canonical = fs::canonicalize(&root).unwrap_or(root);

    let id = Uuid::new_v4().to_string();
    let created_at = Utc::now().to_rfc3339();
    let manifest = ProjectManifest {
        version: SCHEMA_VERSION,
        id: id.clone(),
        name: name.to_string(),
        template: template_kind.as_str().to_string(),
        engine_version: ENGINE_VERSION.to_string(),
        asset_root: "assets".to_string(),
        created_at: created_at.clone(),
        modules: vec!["runtime".to_string(), "materials".to_string()],
        extra: Map::new(),
    };

    let vars = TemplateVars {
        name,
        id: &id,
        created_at: &created_at,
        engine_version: ENGINE_VERSION,
    };
    let mut summary = template::instantiate(&canonical, template_kind, &vars)?;

    let manifest_path = project_manifest_path(&canonical);
    write_json_atomic(&manifest_path, &manifest)?;
    summary.created_files.push(".onora/project.json".to_string());

    paths.ensure_all()?;
    let mut index = ProjectIndex::load(paths)?;
    index.upsert(&manifest, &canonical);
    index.save(paths)?;

    let mut settings = UserSettings::load(paths)?;
    settings.active_project = Some(canonical.display().to_string());
    settings.save(paths)?;

    Ok(CreateProjectResult {
        manifest,
        root: canonical.display().to_string(),
        created_files: summary.created_files,
    })
}

pub fn load_manifest(root: &Path) -> Result<ProjectManifest> {
    let manifest_path = project_manifest_path(root);
    if !manifest_path.exists() {
        return Err(OnoraError::not_found(
            "Onora project manifest",
            manifest_path.display().to_string(),
        )
        .with_hint("Run 'onora new <name>' to create a project or pass a directory containing '.onora/project.json'."));
    }
    let raw = fs::read_to_string(&manifest_path).map_err(|e| OnoraError::io(&manifest_path, e))?;
    serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(&manifest_path, e))
}

pub fn resolve_project_root(paths: &XdgPaths, target: Option<&str>) -> Result<PathBuf> {
    if let Some(spec) = target {
        let candidate = PathBuf::from(spec);
        if project_manifest_path(&candidate).exists() {
            return Ok(fs::canonicalize(&candidate).unwrap_or(candidate));
        }

        let index = ProjectIndex::load(paths)?;
        if let Some(entry) = index
            .projects
            .iter()
            .find(|p| p.name == spec || p.id == spec || p.path == spec)
        {
            let p = PathBuf::from(&entry.path);
            if p.exists() {
                return Ok(p);
            }
            return Err(OnoraError::not_found("Project directory", &entry.path)
                .with_path(p)
                .with_hint("The project is indexed but its directory was moved or removed."));
        }

        return Err(OnoraError::not_found("Project", spec)
            .with_hint("Pass a valid project path or name from 'onora projects list'."));
    }

    if let Ok(cwd) = std::env::current_dir()
        && let Some(found) = find_project_upwards(&cwd)
    {
        return Ok(found);
    }

    let settings = UserSettings::load(paths)?;
    if let Some(active) = settings.active_project {
        let p = PathBuf::from(active);
        if project_manifest_path(&p).exists() {
            return Ok(p);
        }
    }

    Err(OnoraError::new(
        "no_active_project",
        "No Onora project found in the current directory or settings.",
    )
    .with_hint("Pass --project <path> or run 'onora new <name>'."))
}

pub fn find_project_upwards(start: &Path) -> Option<PathBuf> {
    let mut current = Some(start);
    while let Some(dir) = current {
        if project_manifest_path(dir).exists() {
            return Some(dir.to_path_buf());
        }
        current = dir.parent();
    }
    None
}

pub fn list_projects(paths: &XdgPaths) -> Result<Vec<ProjectSummary>> {
    let index = ProjectIndex::load(paths)?;
    let mut out = Vec::with_capacity(index.projects.len());
    for entry in &index.projects {
        let root = PathBuf::from(&entry.path);
        if !root.exists() {
            out.push(ProjectSummary {
                id: entry.id.clone(),
                name: entry.name.clone(),
                path: entry.path.clone(),
                exists: false,
                archived: entry.archived,
                last_opened: entry.last_opened.clone(),
                scene_count: 0,
                asset_count: 0,
                source_bytes: 0,
                cache_bytes: 0,
                health: "missing",
            });
            continue;
        }
        let Ok(manifest) = load_manifest(&root) else {
            out.push(ProjectSummary {
                id: entry.id.clone(),
                name: entry.name.clone(),
                path: entry.path.clone(),
                exists: true,
                archived: entry.archived,
                last_opened: entry.last_opened.clone(),
                scene_count: 0,
                asset_count: 0,
                source_bytes: 0,
                cache_bytes: 0,
                health: "error",
            });
            continue;
        };
        let assets_dir = project_assets_dir(&root, &manifest);
        let scenes = list_scenes(&assets_dir);
        let (source_bytes, asset_count) = dir_size_and_count(&assets_dir);
        let (cache_bytes, _) = dir_size_and_count(&project_cache_dir(&root));
        let health = if assets_dir.exists() && project_cache_dir(&root).exists() {
            "ok"
        } else {
            "warn"
        };
        out.push(ProjectSummary {
            id: manifest.id,
            name: manifest.name,
            path: entry.path.clone(),
            exists: true,
            archived: entry.archived,
            last_opened: entry.last_opened.clone(),
            scene_count: scenes.len(),
            asset_count: asset_count as usize,
            source_bytes,
            cache_bytes,
            health,
        });
    }
    Ok(out)
}

pub fn project_info(paths: &XdgPaths, root: &Path) -> Result<ProjectInfo> {
    let manifest = load_manifest(root)?;
    let assets_dir = project_assets_dir(root, &manifest);
    let scenes = list_scenes(&assets_dir);
    let (source_bytes, asset_count) = dir_size_and_count(&assets_dir);
    let (cache_bytes, _) = dir_size_and_count(&project_cache_dir(root));
    let (thumbnails_bytes, _) = dir_size_and_count(&project_thumbnails_dir(root));

    let mut issues = Vec::new();
    if !assets_dir.exists() {
        issues.push(format!("Missing asset root directory: {}", assets_dir.display()));
    }
    for sub in ["cache", "recipes", "thumbnails", "local"] {
        let dir = project_meta_dir(root).join(sub);
        if !dir.exists() {
            issues.push(format!("Missing metadata subdirectory: {}", dir.display()));
        }
    }
    if !project_meta_dir(root).join("collections.json").exists() {
        issues.push("Missing .onora/collections.json".to_string());
    }

    let health = if issues.is_empty() { "ok" } else { "warn" };

    Ok(ProjectInfo {
        manifest,
        root: root.display().to_string(),
        scene_count: scenes.len(),
        asset_count: asset_count as usize,
        source_bytes,
        cache_bytes,
        thumbnails_bytes,
        daemon_socket: paths.daemon_socket(root).display().to_string(),
        scenes,
        health,
        issues,
    })
}

pub fn mark_opened(paths: &XdgPaths, root: &Path) -> Result<ProjectManifest> {
    let manifest = load_manifest(root)?;
    let mut index = ProjectIndex::load(paths)?;
    index.upsert(&manifest, root);
    index.save(paths)?;
    let mut settings = UserSettings::load(paths)?;
    settings.active_project = Some(root.display().to_string());
    settings.save(paths)?;
    Ok(manifest)
}

pub fn duplicate_project(paths: &XdgPaths, source_root: &Path, new_name: &str) -> Result<CreateProjectResult> {
    validate_project_name(new_name)?;
    let parent = source_root.parent().ok_or_else(|| {
        OnoraError::new("invalid_path", "Cannot determine parent directory of source project.")
            .with_path(source_root.to_path_buf())
    })?;
    let dest = parent.join(new_name);
    if dest.exists() {
        return Err(OnoraError::already_exists(
            &dest,
            format!("Destination '{}' already exists", dest.display()),
        ));
    }
    copy_dir_recursive(source_root, &dest)?;
    let canonical = fs::canonicalize(&dest).unwrap_or(dest);

    let mut manifest = load_manifest(&canonical)?;
    manifest.id = Uuid::new_v4().to_string();
    manifest.name = new_name.to_string();
    manifest.created_at = Utc::now().to_rfc3339();
    write_json_atomic(&project_manifest_path(&canonical), &manifest)?;

    let mut index = ProjectIndex::load(paths)?;
    index.upsert(&manifest, &canonical);
    index.save(paths)?;

    Ok(CreateProjectResult {
        manifest,
        root: canonical.display().to_string(),
        created_files: vec![".onora/project.json".to_string()],
    })
}

pub fn archive_project(paths: &XdgPaths, target: &str) -> Result<ProjectIndexEntry> {
    let root = resolve_project_root(paths, Some(target))?;
    let root_str = root.display().to_string();
    let mut index = ProjectIndex::load(paths)?;
    let entry = index
        .projects
        .iter_mut()
        .find(|p| p.path == root_str || p.name == target || p.id == target)
        .ok_or_else(|| {
            OnoraError::not_found("Indexed project", target)
                .with_hint("Run 'onora open <path>' first to register the project.")
        })?;
    entry.archived = true;
    let cloned = entry.clone();
    index.save(paths)?;
    Ok(cloned)
}

pub fn remove_project(paths: &XdgPaths, target: &str) -> Result<ProjectIndexEntry> {
    let root = resolve_project_root(paths, Some(target))?;
    let root_str = root.display().to_string();
    let mut index = ProjectIndex::load(paths)?;
    let pos = index
        .projects
        .iter()
        .position(|p| p.path == root_str || p.name == target || p.id == target)
        .ok_or_else(|| {
            OnoraError::not_found("Indexed project", target)
                .with_hint("Run 'onora open <path>' first to register the project.")
        })?;
    let entry = index.projects.remove(pos);
    index.save(paths)?;
    let mut settings = UserSettings::load(paths)?;
    if settings.active_project.as_deref() == Some(entry.path.as_str()) {
        settings.active_project = None;
        settings.save(paths)?;
    }
    Ok(entry)
}

pub fn repair_project(paths: &XdgPaths, root: &Path) -> Result<RepairReport> {
    let manifest = load_manifest(root)?;
    let mut actions = Vec::new();

    for rel in [
        ".onora/cache",
        ".onora/recipes",
        ".onora/thumbnails",
        ".onora/local",
    ] {
        let dir = root.join(rel);
        if !dir.exists() {
            fs::create_dir_all(&dir).map_err(|e| OnoraError::io(&dir, e))?;
            actions.push(format!("Created missing directory {rel}"));
        }
    }

    let assets_dir = project_assets_dir(root, &manifest);
    for sub in ["models", "textures", "materials", "scenes", "prefabs", "packs"] {
        let dir = assets_dir.join(sub);
        if !dir.exists() {
            fs::create_dir_all(&dir).map_err(|e| OnoraError::io(&dir, e))?;
            actions.push(format!("Created missing directory {}/{sub}", manifest.asset_root));
        }
    }

    let collections = project_meta_dir(root).join("collections.json");
    if !collections.exists() {
        let default_collections = serde_json::json!({
            "version": SCHEMA_VERSION,
            "collections": [
                { "id": "all", "name": "All Assets", "query": "" },
                { "id": "scenes", "name": "Scenes", "query": "type:scene" },
                { "id": "materials", "name": "Materials", "query": "type:material" },
                { "id": "meshes", "name": "Meshes", "query": "type:mesh" },
                { "id": "textures", "name": "Textures", "query": "type:texture" }
            ]
        });
        write_json_atomic(&collections, &default_collections)?;
        actions.push("Restored default .onora/collections.json".to_string());
    }

    let mut index = ProjectIndex::load(paths)?;
    index.upsert(&manifest, root);
    index.save(paths)?;
    actions.push("Updated project index entry".to_string());

    Ok(RepairReport {
        root: root.display().to_string(),
        actions,
        ok: true,
    })
}

pub fn list_scenes(assets_dir: &Path) -> Vec<String> {
    let scenes_dir = assets_dir.join("scenes");
    if !scenes_dir.exists() {
        return Vec::new();
    }
    let mut scenes = Vec::new();
    for entry in WalkDir::new(&scenes_dir).into_iter().filter_map(|e| e.ok()) {
        if !entry.file_type().is_file() {
            continue;
        }
        let name = entry.file_name().to_string_lossy();
        if name.ends_with(".scene.json") {
            let rel = entry
                .path()
                .strip_prefix(assets_dir)
                .unwrap_or(entry.path())
                .display()
                .to_string();
            scenes.push(rel);
        }
    }
    scenes.sort();
    scenes
}

pub fn dir_size_and_count(dir: &Path) -> (u64, u64) {
    if !dir.exists() {
        return (0, 0);
    }
    let mut total_bytes = 0u64;
    let mut file_count = 0u64;
    for entry in WalkDir::new(dir).into_iter().filter_map(|e| e.ok()) {
        if entry.file_type().is_file()
            && let Ok(meta) = entry.metadata()
        {
            total_bytes += meta.len();
            file_count += 1;
        }
    }
    (total_bytes, file_count)
}

fn copy_dir_recursive(src: &Path, dst: &Path) -> Result<()> {
    fs::create_dir_all(dst).map_err(|e| OnoraError::io(dst, e))?;
    for entry in WalkDir::new(src).into_iter() {
        let entry = entry.map_err(|e| {
            OnoraError::new("walk_error", format!("Failed to traverse {}: {}", src.display(), e))
                .with_path(src.to_path_buf())
        })?;
        let rel = entry.path().strip_prefix(src).unwrap_or(entry.path());
        if rel.as_os_str().is_empty() {
            continue;
        }
        if rel.starts_with(".onora/cache") || rel.starts_with(".onora/local") {
            continue;
        }
        let out_path = dst.join(rel);
        if entry.file_type().is_dir() {
            fs::create_dir_all(&out_path).map_err(|e| OnoraError::io(&out_path, e))?;
        } else if entry.file_type().is_file() {
            if let Some(parent) = out_path.parent() {
                fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
            }
            fs::copy(entry.path(), &out_path).map_err(|e| OnoraError::io(&out_path, e))?;
        }
    }
    Ok(())
}
