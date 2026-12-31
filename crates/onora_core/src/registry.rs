use crate::assets::{
    self, AssetDiagnostic, AssetRecord, AssetStatus, AssetType, ScanReport, ValidationReport,
};
use crate::errors::{OnoraError, Result};
use crate::project;
use chrono::Utc;
use rusqlite::{params, Connection, OptionalExtension};
use std::collections::{HashMap, HashSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::time::UNIX_EPOCH;
use walkdir::WalkDir;

pub struct AssetRegistry {
    conn: Connection,
}

impl AssetRegistry {
    pub fn open(project_root: &Path) -> Result<Self> {
        let db_path = project::project_registry_path(project_root);
        if let Some(parent) = db_path.parent() {
            fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
        }
        let conn = Connection::open(&db_path).map_err(|e| {
            OnoraError::new(
                "registry_open_failed",
                format!("Failed to open registry {}: {e}", db_path.display()),
            )
            .with_path(db_path.clone())
        })?;
        let reg = Self { conn };
        reg.init_schema()?;
        Ok(reg)
    }

    fn init_schema(&self) -> Result<()> {
        self.conn
            .execute_batch(
                "
                PRAGMA journal_mode = WAL;
                PRAGMA foreign_keys = ON;
                CREATE TABLE IF NOT EXISTS assets (
                    guid TEXT PRIMARY KEY,
                    name TEXT NOT NULL,
                    path TEXT NOT NULL UNIQUE,
                    asset_type TEXT NOT NULL,
                    collection TEXT NOT NULL,
                    tags_json TEXT NOT NULL,
                    recipe TEXT NOT NULL,
                    recipe_version INTEGER NOT NULL,
                    status TEXT NOT NULL,
                    source_hash TEXT NOT NULL,
                    cache_key TEXT NOT NULL,
                    size_bytes INTEGER NOT NULL,
                    last_modified INTEGER NOT NULL,
                    last_imported INTEGER NOT NULL,
                    origin TEXT,
                    license TEXT
                );
                CREATE TABLE IF NOT EXISTS diagnostics (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    guid TEXT NOT NULL,
                    path TEXT NOT NULL,
                    severity TEXT NOT NULL,
                    code TEXT NOT NULL,
                    message TEXT NOT NULL,
                    hint TEXT
                );
                CREATE TABLE IF NOT EXISTS dependencies (
                    source_guid TEXT NOT NULL,
                    target_ref TEXT NOT NULL,
                    PRIMARY KEY (source_guid, target_ref)
                );
                CREATE INDEX IF NOT EXISTS idx_assets_type ON assets(asset_type);
                CREATE INDEX IF NOT EXISTS idx_assets_status ON assets(status);
                CREATE INDEX IF NOT EXISTS idx_assets_collection ON assets(collection);
                CREATE INDEX IF NOT EXISTS idx_diag_guid ON diagnostics(guid);
                ",
            )
            .map_err(sqlite_err("init_schema"))?;
        Ok(())
    }

    pub fn scan_project(&self, project_root: &Path) -> Result<ScanReport> {
        let manifest = project::load_manifest(project_root)?;
        let assets_dir = project::project_assets_dir(project_root, &manifest);
        if !assets_dir.exists() {
            fs::create_dir_all(&assets_dir).map_err(|e| OnoraError::io(&assets_dir, e))?;
        }

        let mut discovered_files: Vec<(PathBuf, String, AssetType)> = Vec::new();
        let mut orphaned_metas: Vec<PathBuf> = Vec::new();

        for entry in WalkDir::new(&assets_dir).into_iter().filter_map(|e| e.ok()) {
            if !entry.file_type().is_file() {
                continue;
            }
            let path = entry.path().to_path_buf();
            if path.extension().and_then(|e| e.to_str()) == Some("meta") {
                if let Some(source) = assets::asset_path_from_meta(&path)
                    && !source.exists()
                {
                    orphaned_metas.push(path);
                }
                continue;
            }
            if let Some(asset_type) = AssetType::infer(&path) {
                let rel = path
                    .strip_prefix(project_root)
                    .unwrap_or(&path)
                    .display()
                    .to_string();
                discovered_files.push((path, rel, asset_type));
            }
        }
        discovered_files.sort_by(|a, b| a.1.cmp(&b.1));

        let mut guid_to_paths: HashMap<String, Vec<String>> = HashMap::new();
        let mut loaded: Vec<(PathBuf, String, AssetType, assets::AssetMeta, bool)> = Vec::new();
        let mut created_metas = 0usize;
        let mut diagnostics: Vec<AssetDiagnostic> = Vec::new();

        for (abs_path, rel_path, asset_type) in discovered_files {
            match assets::ensure_meta(&abs_path, asset_type) {
                Ok((meta, created)) => {
                    if created {
                        created_metas += 1;
                    }
                    guid_to_paths
                        .entry(meta.guid.clone())
                        .or_default()
                        .push(rel_path.clone());
                    loaded.push((abs_path, rel_path, asset_type, meta, created));
                }
                Err(err) => {
                    diagnostics.push(AssetDiagnostic {
                        guid: String::new(),
                        path: rel_path,
                        severity: "error".to_string(),
                        code: err.code.to_string(),
                        message: err.message,
                        hint: err.hint,
                    });
                }
            }
        }

        let mut known_paths: HashSet<String> = HashSet::new();
        let mut known_guids: HashSet<String> = HashSet::new();
        let mut known_material_names: HashSet<String> = HashSet::new();
        for (abs_path, rel_path, asset_type, meta, _) in &loaded {
            known_paths.insert(rel_path.clone());
            known_guids.insert(meta.guid.clone());
            if *asset_type == AssetType::Material
                && let Some(file_name) = abs_path.file_name().and_then(|n| n.to_str())
                && let Some(stem) = file_name.strip_suffix(".material.json")
            {
                known_material_names.insert(stem.to_string());
            }
        }

        for orphan in orphaned_metas {
            let rel = orphan
                .strip_prefix(project_root)
                .unwrap_or(&orphan)
                .display()
                .to_string();
            let guid = assets::load_meta(&orphan).map(|m| m.guid).unwrap_or_default();
            diagnostics.push(AssetDiagnostic {
                guid,
                path: rel,
                severity: "warning".to_string(),
                code: "missing_source".to_string(),
                message: "Sidecar .meta file has no matching source asset file.".to_string(),
                hint: Some("Restore the source file or remove the orphaned .meta sidecar.".to_string()),
            });
        }

        let now = Utc::now().timestamp();
        let mut seen_guids = HashSet::new();
        let mut ready = 0usize;
        let mut warnings = 0usize;
        let mut errors = 0usize;

        let existing_paths = self.all_paths()?;
        let existing_hashes = self.cached_hashes()?;
        let removed_stale = existing_paths
            .iter()
            .filter(|p| !known_paths.contains(*p))
            .count();

        self.conn
            .execute_batch("BEGIN IMMEDIATE")
            .map_err(sqlite_err("begin_transaction"))?;
        let tx_result = (|| -> Result<()> {
            self.conn
                .execute("DELETE FROM diagnostics", [])
                .map_err(sqlite_err("clear_diagnostics"))?;
            self.conn
                .execute("DELETE FROM dependencies", [])
                .map_err(sqlite_err("clear_dependencies"))?;

            for path in existing_paths {
                if !known_paths.contains(&path) {
                    self.conn
                        .execute("DELETE FROM assets WHERE path = ?1", params![path])
                        .map_err(sqlite_err("delete_stale_asset"))?;
                }
            }

            for (abs_path, rel_path, asset_type, meta, _) in loaded {
                let mut asset_diags = Vec::new();
                let mut deps = Vec::new();

                if let Some(paths) = guid_to_paths.get(&meta.guid)
                    && paths.len() > 1
                {
                    asset_diags.push(AssetDiagnostic {
                        guid: meta.guid.clone(),
                        path: rel_path.clone(),
                        severity: "error".to_string(),
                        code: "duplicate_guid".to_string(),
                        message: format!(
                            "Duplicate GUID '{}' shared by: {}",
                            meta.guid,
                            paths.join(", ")
                        ),
                        hint: Some("Regenerate the GUID in one of the conflicting .meta files.".to_string()),
                    });
                }

                match assets::extract_json_references(&abs_path, asset_type) {
                    Ok(refs) => {
                        for r in refs {
                            deps.push(r.clone());
                            if assets::looks_like_file_ref(&r) {
                                let direct = project_root.join(&r);
                                let rel_to_asset = abs_path
                                    .parent()
                                    .map(|p| p.join(&r))
                                    .unwrap_or_else(|| PathBuf::from(&r));
                                let exists = direct.exists() || rel_to_asset.exists();
                                if !exists {
                                    asset_diags.push(AssetDiagnostic {
                                        guid: meta.guid.clone(),
                                        path: rel_path.clone(),
                                        severity: "error".to_string(),
                                        code: "missing_reference".to_string(),
                                        message: format!("Missing referenced asset '{r}' in {rel_path}"),
                                        hint: Some("Fix the path/key in the JSON file or restore the referenced asset.".to_string()),
                                    });
                                }
                            } else if !known_guids.contains(&r)
                                && !known_material_names.contains(&r)
                                && asset_type == AssetType::Scene
                            {
                                asset_diags.push(AssetDiagnostic {
                                    guid: meta.guid.clone(),
                                    path: rel_path.clone(),
                                    severity: "warning".to_string(),
                                    code: "unresolved_ref".to_string(),
                                    message: format!("Unresolved reference '{r}' in {rel_path}"),
                                    hint: Some("Verify the referenced material name or GUID exists in the project.".to_string()),
                                });
                            }
                        }
                    }
                    Err(err) => {
                        asset_diags.push(AssetDiagnostic {
                            guid: meta.guid.clone(),
                            path: rel_path.clone(),
                            severity: "error".to_string(),
                            code: err.code.to_string(),
                            message: err.message,
                            hint: err.hint,
                        });
                    }
                }

                let file_meta = fs::metadata(&abs_path).ok();
                let size_bytes = file_meta.as_ref().map(|m| m.len()).unwrap_or(0);
                let last_modified = file_meta
                    .and_then(|m| m.modified().ok())
                    .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
                    .map(|d| d.as_secs() as i64)
                    .unwrap_or(0);

                let source_hash = match existing_hashes.get(&rel_path) {
                    Some((prev_size, prev_mtime, prev_hash))
                        if *prev_size == size_bytes && *prev_mtime == last_modified && !prev_hash.is_empty() =>
                    {
                        prev_hash.clone()
                    }
                    _ => assets::hash_file_sha256(&abs_path).unwrap_or_default(),
                };
                let cache_key = assets::compute_cache_key(&source_hash, &meta);

                let has_error = asset_diags.iter().any(|d| d.severity == "error");
                let has_warn = asset_diags.iter().any(|d| d.severity == "warning");
                let status = if has_error {
                    errors += 1;
                    AssetStatus::Error
                } else if has_warn {
                    warnings += 1;
                    AssetStatus::Warning
                } else {
                    ready += 1;
                    AssetStatus::Ready
                };

                let name = abs_path
                    .file_stem()
                    .map(|s| s.to_string_lossy().to_string())
                    .unwrap_or_else(|| rel_path.clone());

                let tags_json = serde_json::to_string(&meta.tags).unwrap_or_else(|_| "[]".to_string());

                if seen_guids.insert(meta.guid.clone()) {
                    self.conn
                        .execute(
                            "DELETE FROM assets WHERE path = ?1 AND guid != ?2",
                            params![rel_path, meta.guid],
                        )
                        .map_err(sqlite_err("replace_asset_path"))?;
                    self.conn
                        .execute(
                            "
                            INSERT INTO assets (
                                guid, name, path, asset_type, collection, tags_json,
                                recipe, recipe_version, status, source_hash, cache_key,
                                size_bytes, last_modified, last_imported, origin, license
                            ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16)
                            ON CONFLICT(guid) DO UPDATE SET
                                name = excluded.name,
                                path = excluded.path,
                                asset_type = excluded.asset_type,
                                collection = excluded.collection,
                                tags_json = excluded.tags_json,
                                recipe = excluded.recipe,
                                recipe_version = excluded.recipe_version,
                                status = excluded.status,
                                source_hash = excluded.source_hash,
                                cache_key = excluded.cache_key,
                                size_bytes = excluded.size_bytes,
                                last_modified = excluded.last_modified,
                                last_imported = excluded.last_imported,
                                origin = excluded.origin,
                                license = excluded.license
                            ",
                            params![
                                meta.guid,
                                name,
                                rel_path,
                                asset_type.as_str(),
                                meta.collection,
                                tags_json,
                                meta.recipe,
                                meta.recipe_version,
                                status.as_str(),
                                source_hash,
                                cache_key,
                                size_bytes as i64,
                                last_modified,
                                now,
                                meta.origin,
                                meta.license
                            ],
                        )
                        .map_err(sqlite_err("upsert_asset"))?;

                    for dep in deps {
                        self.conn
                            .execute(
                                "INSERT OR IGNORE INTO dependencies (source_guid, target_ref) VALUES (?1, ?2)",
                                params![meta.guid, dep],
                            )
                            .map_err(sqlite_err("insert_dependency"))?;
                    }
                } else {
                    self.conn
                        .execute(
                            "DELETE FROM assets WHERE path = ?1",
                            params![rel_path],
                        )
                        .map_err(sqlite_err("remove_duplicate_path"))?;
                }

                for diag in asset_diags {
                    self.conn
                        .execute(
                            "INSERT INTO diagnostics (guid, path, severity, code, message, hint) VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
                            params![diag.guid, diag.path, diag.severity, diag.code, diag.message, diag.hint],
                        )
                        .map_err(sqlite_err("insert_diagnostic"))?;
                    diagnostics.push(diag);
                }
            }

            for diag in &diagnostics {
                if diag.code == "missing_source" || diag.guid.is_empty() {
                    self.conn
                        .execute(
                            "INSERT INTO diagnostics (guid, path, severity, code, message, hint) VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
                            params![diag.guid, diag.path, diag.severity, diag.code, diag.message, diag.hint],
                        )
                        .map_err(sqlite_err("insert_orphan_diagnostic"))?;
                }
            }
            Ok(())
        })();

        match tx_result {
            Ok(()) => {
                self.conn
                    .execute_batch("COMMIT")
                    .map_err(sqlite_err("commit_transaction"))?;
            }
            Err(err) => {
                let _ = self.conn.execute_batch("ROLLBACK");
                return Err(err);
            }
        }

        Ok(ScanReport {
            project_root: project_root.display().to_string(),
            scanned_files: seen_guids.len(),
            created_metas,
            ready,
            warnings,
            errors,
            removed_stale,
            diagnostics,
        })
    }

    pub fn update_paths(&self, project_root: &Path, changed_rel_paths: &[String]) -> Result<ScanReport> {
        let mut unique_paths: Vec<String> = Vec::new();
        for rel in changed_rel_paths {
            if !unique_paths.iter().any(|p| p == rel) {
                unique_paths.push(rel.clone());
            }
        }
        if unique_paths.is_empty() {
            return Ok(ScanReport {
                project_root: project_root.display().to_string(),
                scanned_files: 0,
                created_metas: 0,
                ready: 0,
                warnings: 0,
                errors: 0,
                removed_stale: 0,
                diagnostics: Vec::new(),
            });
        }

        let existing_hashes = self.cached_hashes()?;
        let known_guids: HashSet<String> = self.all_guids()?.into_iter().collect();
        let known_material_names: HashSet<String> = self.all_material_names()?.into_iter().collect();
        let now = Utc::now().timestamp();

        let mut created_metas = 0usize;
        let mut ready = 0usize;
        let mut warnings = 0usize;
        let mut errors = 0usize;
        let mut removed_stale = 0usize;
        let mut scanned_files = 0usize;
        let mut diagnostics: Vec<AssetDiagnostic> = Vec::new();

        self.conn
            .execute_batch("BEGIN IMMEDIATE")
            .map_err(sqlite_err("begin_incremental_tx"))?;

        let tx_result = (|| -> Result<()> {
            for rel_path in &unique_paths {
                let abs_path = project_root.join(rel_path);
                if !abs_path.exists() || !abs_path.is_file() {
                    if let Some(old_guid) = self.guid_for_path(rel_path)? {
                        self.conn
                            .execute("DELETE FROM diagnostics WHERE guid = ?1", params![old_guid])
                            .map_err(sqlite_err("delete_diag_for_removed"))?;
                        self.conn
                            .execute("DELETE FROM dependencies WHERE source_guid = ?1", params![old_guid])
                            .map_err(sqlite_err("delete_deps_for_removed"))?;
                        self.conn
                            .execute("DELETE FROM assets WHERE guid = ?1", params![old_guid])
                            .map_err(sqlite_err("delete_asset_removed"))?;
                        removed_stale += 1;
                    }
                    continue;
                }

                let Some(asset_type) = AssetType::infer(&abs_path) else {
                    continue;
                };
                scanned_files += 1;

                let (meta, created) = assets::ensure_meta(&abs_path, asset_type)?;
                if created {
                    created_metas += 1;
                }

                let mut asset_diags = Vec::new();
                let mut deps = Vec::new();

                if let Some(conflict_path) = self.path_for_guid(&meta.guid)?
                    && conflict_path != *rel_path
                {
                    asset_diags.push(AssetDiagnostic {
                        guid: meta.guid.clone(),
                        path: rel_path.clone(),
                        severity: "error".to_string(),
                        code: "duplicate_guid".to_string(),
                        message: format!(
                            "Duplicate GUID '{}' shared by: {}, {}",
                            meta.guid, conflict_path, rel_path
                        ),
                        hint: Some("Regenerate the GUID in one of the conflicting .meta files.".to_string()),
                    });
                }

                match assets::extract_json_references(&abs_path, asset_type) {
                    Ok(refs) => {
                        for r in refs {
                            deps.push(r.clone());
                            if assets::looks_like_file_ref(&r) {
                                let direct = project_root.join(&r);
                                let rel_to_asset = abs_path
                                    .parent()
                                    .map(|p| p.join(&r))
                                    .unwrap_or_else(|| PathBuf::from(&r));
                                if !direct.exists() && !rel_to_asset.exists() {
                                    asset_diags.push(AssetDiagnostic {
                                        guid: meta.guid.clone(),
                                        path: rel_path.clone(),
                                        severity: "error".to_string(),
                                        code: "missing_reference".to_string(),
                                        message: format!("Missing referenced asset '{r}' in {rel_path}"),
                                        hint: Some("Fix the path/key in the JSON file or restore the referenced asset.".to_string()),
                                    });
                                }
                            } else if !known_guids.contains(&r)
                                && !known_material_names.contains(&r)
                                && asset_type == AssetType::Scene
                            {
                                asset_diags.push(AssetDiagnostic {
                                    guid: meta.guid.clone(),
                                    path: rel_path.clone(),
                                    severity: "warning".to_string(),
                                    code: "unresolved_ref".to_string(),
                                    message: format!("Unresolved reference '{r}' in {rel_path}"),
                                    hint: Some("Verify the referenced material name or GUID exists in the project.".to_string()),
                                });
                            }
                        }
                    }
                    Err(err) => {
                        asset_diags.push(AssetDiagnostic {
                            guid: meta.guid.clone(),
                            path: rel_path.clone(),
                            severity: "error".to_string(),
                            code: err.code.to_string(),
                            message: err.message,
                            hint: err.hint,
                        });
                    }
                }

                let file_meta = fs::metadata(&abs_path).ok();
                let size_bytes = file_meta.as_ref().map(|m| m.len()).unwrap_or(0);
                let last_modified = file_meta
                    .and_then(|m| m.modified().ok())
                    .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
                    .map(|d| d.as_secs() as i64)
                    .unwrap_or(0);

                let source_hash = match existing_hashes.get(rel_path) {
                    Some((prev_size, prev_mtime, prev_hash))
                        if *prev_size == size_bytes && *prev_mtime == last_modified && !prev_hash.is_empty() =>
                    {
                        prev_hash.clone()
                    }
                    _ => assets::hash_file_sha256(&abs_path).unwrap_or_default(),
                };
                let cache_key = assets::compute_cache_key(&source_hash, &meta);

                let has_error = asset_diags.iter().any(|d| d.severity == "error");
                let has_warn = asset_diags.iter().any(|d| d.severity == "warning");
                let status = if has_error {
                    errors += 1;
                    AssetStatus::Error
                } else if has_warn {
                    warnings += 1;
                    AssetStatus::Warning
                } else {
                    ready += 1;
                    AssetStatus::Ready
                };

                let name = abs_path
                    .file_stem()
                    .map(|s| s.to_string_lossy().to_string())
                    .unwrap_or_else(|| rel_path.clone());
                let tags_json = serde_json::to_string(&meta.tags).unwrap_or_else(|_| "[]".to_string());

                self.conn
                    .execute("DELETE FROM diagnostics WHERE path = ?1 OR guid = ?2", params![rel_path, meta.guid])
                    .map_err(sqlite_err("clear_diag_for_path"))?;
                self.conn
                    .execute("DELETE FROM dependencies WHERE source_guid = ?1", params![meta.guid])
                    .map_err(sqlite_err("clear_deps_for_guid"))?;
                self.conn
                    .execute("DELETE FROM assets WHERE path = ?1 AND guid != ?2", params![rel_path, meta.guid])
                    .map_err(sqlite_err("replace_asset_path_inc"))?;
                self.conn
                    .execute(
                        "
                        INSERT INTO assets (
                            guid, name, path, asset_type, collection, tags_json,
                            recipe, recipe_version, status, source_hash, cache_key,
                            size_bytes, last_modified, last_imported, origin, license
                        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16)
                        ON CONFLICT(guid) DO UPDATE SET
                            name = excluded.name,
                            path = excluded.path,
                            asset_type = excluded.asset_type,
                            collection = excluded.collection,
                            tags_json = excluded.tags_json,
                            recipe = excluded.recipe,
                            recipe_version = excluded.recipe_version,
                            status = excluded.status,
                            source_hash = excluded.source_hash,
                            cache_key = excluded.cache_key,
                            size_bytes = excluded.size_bytes,
                            last_modified = excluded.last_modified,
                            last_imported = excluded.last_imported,
                            origin = excluded.origin,
                            license = excluded.license
                        ",
                        params![
                            meta.guid,
                            name,
                            rel_path,
                            asset_type.as_str(),
                            meta.collection,
                            tags_json,
                            meta.recipe,
                            meta.recipe_version,
                            status.as_str(),
                            source_hash,
                            cache_key,
                            size_bytes as i64,
                            last_modified,
                            now,
                            meta.origin,
                            meta.license
                        ],
                    )
                    .map_err(sqlite_err("upsert_asset_inc"))?;

                for dep in deps {
                    self.conn
                        .execute(
                            "INSERT OR IGNORE INTO dependencies (source_guid, target_ref) VALUES (?1, ?2)",
                            params![meta.guid, dep],
                        )
                        .map_err(sqlite_err("insert_dep_inc"))?;
                }
                for diag in asset_diags {
                    self.conn
                        .execute(
                            "INSERT INTO diagnostics (guid, path, severity, code, message, hint) VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
                            params![diag.guid, diag.path, diag.severity, diag.code, diag.message, diag.hint],
                        )
                        .map_err(sqlite_err("insert_diag_inc"))?;
                    diagnostics.push(diag);
                }
            }
            Ok(())
        })();

        match tx_result {
            Ok(()) => {
                self.conn
                    .execute_batch("COMMIT")
                    .map_err(sqlite_err("commit_incremental_tx"))?;
            }
            Err(err) => {
                let _ = self.conn.execute_batch("ROLLBACK");
                return Err(err);
            }
        }

        Ok(ScanReport {
            project_root: project_root.display().to_string(),
            scanned_files,
            created_metas,
            ready,
            warnings,
            errors,
            removed_stale,
            diagnostics,
        })
    }

    pub fn list(&self) -> Result<Vec<AssetRecord>> {
        self.query_records(None)
    }

    pub fn find(&self, query: &str) -> Result<Vec<AssetRecord>> {
        let mut type_filter: Option<String> = None;
        let mut tag_filter: Option<String> = None;
        let mut status_filter: Option<String> = None;
        let mut collection_filter: Option<String> = None;
        let mut terms: Vec<String> = Vec::new();

        for token in query.split_whitespace() {
            if let Some(v) = token.strip_prefix("type:") {
                type_filter = Some(v.to_lowercase());
            } else if let Some(v) = token.strip_prefix("tag:") {
                tag_filter = Some(v.to_lowercase());
            } else if let Some(v) = token.strip_prefix("status:") {
                status_filter = Some(v.to_lowercase());
            } else if let Some(v) = token.strip_prefix("collection:") {
                collection_filter = Some(v.to_lowercase());
            } else {
                terms.push(token.to_lowercase());
            }
        }

        let all = self.query_records(None)?;
        let filtered = all
            .into_iter()
            .filter(|a| {
                if let Some(t) = &type_filter
                    && a.asset_type.to_lowercase() != *t
                {
                    return false;
                }
                if let Some(s) = &status_filter
                    && a.status.to_lowercase() != *s
                {
                    return false;
                }
                if let Some(c) = &collection_filter
                    && a.collection.to_lowercase() != *c
                {
                    return false;
                }
                if let Some(tag) = &tag_filter
                    && !a.tags.iter().any(|t| t.to_lowercase() == *tag)
                {
                    return false;
                }
                for term in &terms {
                    let hay = format!(
                        "{} {} {} {} {}",
                        a.name,
                        a.path,
                        a.guid,
                        a.collection,
                        a.tags.join(" ")
                    )
                    .to_lowercase();
                    if !hay.contains(term) {
                        return false;
                    }
                }
                true
            })
            .collect();
        Ok(filtered)
    }

    pub fn info(&self, target: &str) -> Result<AssetRecord> {
        let maybe_guid: Option<String> = self
            .conn
            .query_row(
                "SELECT guid FROM assets WHERE guid = ?1 OR path = ?1 OR name = ?1 LIMIT 1",
                params![target],
                |row| row.get(0),
            )
            .optional()
            .map_err(sqlite_err("find_asset"))?;

        let guid = maybe_guid.ok_or_else(|| {
            OnoraError::not_found("Asset", target)
                .with_hint("Run 'onora assets scan' to refresh the asset registry.")
        })?;

        let mut records = self.query_records(Some(&guid))?;
        records
            .pop()
            .ok_or_else(|| OnoraError::not_found("Asset", target))
    }

    pub fn validate(&self, project_root: &Path) -> Result<ValidationReport> {
        let scan = self.scan_project(project_root)?;
        let diagnostics = self.all_diagnostics()?;
        let error_count = diagnostics.iter().filter(|d| d.severity == "error").count();
        let warning_count = diagnostics.iter().filter(|d| d.severity == "warning").count();
        Ok(ValidationReport {
            project_root: project_root.display().to_string(),
            ok: error_count == 0,
            asset_count: scan.scanned_files,
            error_count,
            warning_count,
            diagnostics,
        })
    }

    pub fn sort_asset(&self, project_root: &Path, target: &str, collection: &str, tags: &[String]) -> Result<AssetRecord> {
        let record = self.info(target)?;
        let abs = project_root.join(&record.path);
        let mp = assets::meta_path_for(&abs);
        let mut meta = assets::load_meta(&mp)?;
        meta.collection = collection.to_string();
        for tag in tags {
            if !meta.tags.iter().any(|t| t == tag) {
                meta.tags.push(tag.clone());
            }
        }
        assets::save_meta(&mp, &meta)?;
        self.scan_project(project_root)?;
        self.info(&record.guid)
    }

    pub fn all_diagnostics(&self) -> Result<Vec<AssetDiagnostic>> {
        let mut stmt = self
            .conn
            .prepare("SELECT guid, path, severity, code, message, hint FROM diagnostics ORDER BY id ASC")
            .map_err(sqlite_err("prepare_diagnostics"))?;
        let rows = stmt
            .query_map([], |row| {
                Ok(AssetDiagnostic {
                    guid: row.get(0)?,
                    path: row.get(1)?,
                    severity: row.get(2)?,
                    code: row.get(3)?,
                    message: row.get(4)?,
                    hint: row.get(5)?,
                })
            })
            .map_err(sqlite_err("query_diagnostics"))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r.map_err(sqlite_err("row_diagnostics"))?);
        }
        Ok(out)
    }

    fn all_paths(&self) -> Result<Vec<String>> {
        let mut stmt = self
            .conn
            .prepare("SELECT path FROM assets")
            .map_err(sqlite_err("prepare_paths"))?;
        let rows = stmt
            .query_map([], |row| row.get::<_, String>(0))
            .map_err(sqlite_err("query_paths"))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r.map_err(sqlite_err("row_path"))?);
        }
        Ok(out)
    }

    fn all_guids(&self) -> Result<Vec<String>> {
        let mut stmt = self
            .conn
            .prepare("SELECT guid FROM assets")
            .map_err(sqlite_err("prepare_guids"))?;
        let rows = stmt
            .query_map([], |row| row.get::<_, String>(0))
            .map_err(sqlite_err("query_guids"))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r.map_err(sqlite_err("row_guid"))?);
        }
        Ok(out)
    }

    fn all_material_names(&self) -> Result<Vec<String>> {
        let mut stmt = self
            .conn
            .prepare("SELECT path FROM assets WHERE asset_type = 'material'")
            .map_err(sqlite_err("prepare_mat_names"))?;
        let rows = stmt
            .query_map([], |row| row.get::<_, String>(0))
            .map_err(sqlite_err("query_mat_names"))?;
        let mut out = Vec::new();
        for r in rows {
            let p = r.map_err(sqlite_err("row_mat_name"))?;
            if let Some(file_name) = Path::new(&p).file_name().and_then(|n| n.to_str())
                && let Some(stem) = file_name.strip_suffix(".material.json")
            {
                out.push(stem.to_string());
            }
        }
        Ok(out)
    }

    fn guid_for_path(&self, rel_path: &str) -> Result<Option<String>> {
        self.conn
            .query_row(
                "SELECT guid FROM assets WHERE path = ?1 LIMIT 1",
                params![rel_path],
                |row| row.get(0),
            )
            .optional()
            .map_err(sqlite_err("guid_for_path"))
    }

    fn path_for_guid(&self, guid: &str) -> Result<Option<String>> {
        self.conn
            .query_row(
                "SELECT path FROM assets WHERE guid = ?1 LIMIT 1",
                params![guid],
                |row| row.get(0),
            )
            .optional()
            .map_err(sqlite_err("path_for_guid"))
    }

    fn used_by_for(&self, guid: &str, path: &str, asset_type: &str) -> Result<Vec<String>> {
        let mat_stem = if asset_type == "material" {
            Path::new(path)
                .file_name()
                .and_then(|n| n.to_str())
                .and_then(|f| f.strip_suffix(".material.json"))
                .unwrap_or("")
        } else {
            ""
        };
        let mut stmt = self
            .conn
            .prepare(
                "SELECT DISTINCT a.path FROM dependencies d JOIN assets a ON a.guid = d.source_guid
                 WHERE d.target_ref = ?1 OR d.target_ref = ?2 OR (?3 != '' AND d.target_ref = ?3)
                 ORDER BY a.path ASC",
            )
            .map_err(sqlite_err("prepare_used_by"))?;
        let rows = stmt
            .query_map(params![guid, path, mat_stem], |row| row.get::<_, String>(0))
            .map_err(sqlite_err("query_used_by"))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r.map_err(sqlite_err("row_used_by"))?);
        }
        Ok(out)
    }

    fn cached_hashes(&self) -> Result<HashMap<String, (u64, i64, String)>> {
        let mut stmt = self
            .conn
            .prepare("SELECT path, size_bytes, last_modified, source_hash FROM assets")
            .map_err(sqlite_err("prepare_hashes"))?;
        let rows = stmt
            .query_map([], |row| {
                let path: String = row.get(0)?;
                let size_i64: i64 = row.get(1)?;
                let mtime: i64 = row.get(2)?;
                let hash: String = row.get(3)?;
                Ok((path, (size_i64.max(0) as u64, mtime, hash)))
            })
            .map_err(sqlite_err("query_hashes"))?;
        let mut map = HashMap::new();
        for r in rows {
            let (p, entry) = r.map_err(sqlite_err("row_hash"))?;
            map.insert(p, entry);
        }
        Ok(map)
    }

    fn query_records(&self, guid_filter: Option<&str>) -> Result<Vec<AssetRecord>> {
        let sql = if guid_filter.is_some() {
            "SELECT guid, name, path, asset_type, collection, tags_json, recipe, recipe_version, status, source_hash, cache_key, size_bytes, last_modified, last_imported, origin, license FROM assets WHERE guid = ?1 ORDER BY path ASC"
        } else {
            "SELECT guid, name, path, asset_type, collection, tags_json, recipe, recipe_version, status, source_hash, cache_key, size_bytes, last_modified, last_imported, origin, license FROM assets ORDER BY path ASC"
        };
        let mut stmt = self.conn.prepare(sql).map_err(sqlite_err("prepare_assets"))?;
        let mut rows = if let Some(g) = guid_filter {
            stmt.query(params![g])
        } else {
            stmt.query([])
        }
        .map_err(sqlite_err("query_assets"))?;

        let mut records = Vec::new();
        while let Some(row) = rows.next().map_err(sqlite_err("next_asset"))? {
            let guid: String = row.get(0).map_err(sqlite_err("col_guid"))?;
            let tags_json: String = row.get(5).map_err(sqlite_err("col_tags"))?;
            let tags: Vec<String> = serde_json::from_str(&tags_json).unwrap_or_default();
            let size_i64: i64 = row.get(11).map_err(sqlite_err("col_size"))?;
            records.push(AssetRecord {
                guid,
                name: row.get(1).map_err(sqlite_err("col_name"))?,
                path: row.get(2).map_err(sqlite_err("col_path"))?,
                asset_type: row.get(3).map_err(sqlite_err("col_type"))?,
                collection: row.get(4).map_err(sqlite_err("col_collection"))?,
                tags,
                recipe: row.get(6).map_err(sqlite_err("col_recipe"))?,
                recipe_version: row.get(7).map_err(sqlite_err("col_recipe_ver"))?,
                status: row.get(8).map_err(sqlite_err("col_status"))?,
                source_hash: row.get(9).map_err(sqlite_err("col_hash"))?,
                cache_key: row.get(10).map_err(sqlite_err("col_cache_key"))?,
                size_bytes: size_i64.max(0) as u64,
                last_modified: row.get(12).map_err(sqlite_err("col_mtime"))?,
                last_imported: row.get(13).map_err(sqlite_err("col_imported"))?,
                origin: row.get(14).map_err(sqlite_err("col_origin"))?,
                license: row.get(15).map_err(sqlite_err("col_license"))?,
                diagnostics: Vec::new(),
                dependencies: Vec::new(),
                used_by: Vec::new(),
                thumbnail_path: None,
            });
        }

        for rec in &mut records {
            rec.diagnostics = self.diagnostics_for(&rec.guid)?;
            rec.dependencies = self.dependencies_for(&rec.guid)?;
            rec.used_by = self.used_by_for(&rec.guid, &rec.path, &rec.asset_type)?;
            let thumb_rel = format!(".onora/thumbnails/{}.png", rec.guid);
            rec.thumbnail_path = if matches!(rec.asset_type.as_str(), "texture" | "material" | "mesh") {
                Some(thumb_rel)
            } else {
                None
            };
        }

        Ok(records)
    }

    fn diagnostics_for(&self, guid: &str) -> Result<Vec<AssetDiagnostic>> {
        let mut stmt = self
            .conn
            .prepare("SELECT guid, path, severity, code, message, hint FROM diagnostics WHERE guid = ?1 ORDER BY id ASC")
            .map_err(sqlite_err("prepare_diag_for"))?;
        let rows = stmt
            .query_map(params![guid], |row| {
                Ok(AssetDiagnostic {
                    guid: row.get(0)?,
                    path: row.get(1)?,
                    severity: row.get(2)?,
                    code: row.get(3)?,
                    message: row.get(4)?,
                    hint: row.get(5)?,
                })
            })
            .map_err(sqlite_err("query_diag_for"))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r.map_err(sqlite_err("row_diag_for"))?);
        }
        Ok(out)
    }

    fn dependencies_for(&self, guid: &str) -> Result<Vec<String>> {
        let mut stmt = self
            .conn
            .prepare("SELECT target_ref FROM dependencies WHERE source_guid = ?1 ORDER BY target_ref ASC")
            .map_err(sqlite_err("prepare_deps_for"))?;
        let rows = stmt
            .query_map(params![guid], |row| row.get::<_, String>(0))
            .map_err(sqlite_err("query_deps_for"))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r.map_err(sqlite_err("row_deps_for"))?);
        }
        Ok(out)
    }
}

fn sqlite_err(op: &'static str) -> impl FnOnce(rusqlite::Error) -> OnoraError {
    move |e| OnoraError::new("registry_error", format!("SQLite error during {op}: {e}"))
}
