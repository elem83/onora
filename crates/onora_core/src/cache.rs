use crate::errors::{OnoraError, Result};
use crate::project::{dir_size_and_count, project_cache_dir, project_thumbnails_dir};
use serde::Serialize;
use std::fs;
use std::path::Path;
use std::time::{Duration, SystemTime};
use walkdir::WalkDir;

#[derive(Debug, Clone, Serialize)]
pub struct CacheInfo {
    pub project_root: String,
    pub cache_dir: String,
    pub cache_bytes: u64,
    pub cache_files: u64,
    pub thumbnails_bytes: u64,
    pub thumbnails_files: u64,
}

#[derive(Debug, Clone, Serialize)]
pub struct CacheVerifyReport {
    pub project_root: String,
    pub cache_exists: bool,
    pub files_checked: u64,
    pub empty_files: Vec<String>,
    pub ok: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct CacheGcReport {
    pub project_root: String,
    pub max_age_days: i32,
    pub dry_run: bool,
    pub removed_files: u64,
    pub reclaimed_bytes: u64,
}

pub fn info(project_root: &Path) -> CacheInfo {
    let cache_dir = project_cache_dir(project_root);
    let thumbs_dir = project_thumbnails_dir(project_root);
    let (cache_bytes, cache_files) = dir_size_and_count(&cache_dir);
    let (thumbnails_bytes, thumbnails_files) = dir_size_and_count(&thumbs_dir);
    CacheInfo {
        project_root: project_root.display().to_string(),
        cache_dir: cache_dir.display().to_string(),
        cache_bytes,
        cache_files,
        thumbnails_bytes,
        thumbnails_files,
    }
}

pub fn verify(project_root: &Path) -> CacheVerifyReport {
    let cache_dir = project_cache_dir(project_root);
    if !cache_dir.exists() {
        return CacheVerifyReport {
            project_root: project_root.display().to_string(),
            cache_exists: false,
            files_checked: 0,
            empty_files: Vec::new(),
            ok: true,
        };
    }

    let mut files_checked = 0u64;
    let mut empty_files = Vec::new();

    for entry in WalkDir::new(&cache_dir).into_iter().filter_map(|e| e.ok()) {
        if !entry.file_type().is_file() {
            continue;
        }
        files_checked += 1;
        if let Ok(meta) = entry.metadata()
            && meta.len() == 0
        {
            empty_files.push(entry.path().display().to_string());
        }
    }

    let ok = empty_files.is_empty();
    CacheVerifyReport {
        project_root: project_root.display().to_string(),
        cache_exists: true,
        files_checked,
        empty_files,
        ok,
    }
}

pub fn gc(project_root: &Path, max_age_days: i32, dry_run: bool) -> Result<CacheGcReport> {
    let cache_dir = project_cache_dir(project_root);
    if !cache_dir.exists() {
        return Ok(CacheGcReport {
            project_root: project_root.display().to_string(),
            max_age_days,
            dry_run,
            removed_files: 0,
            reclaimed_bytes: 0,
        });
    }

    let cutoff = if max_age_days <= 0 {
        None
    } else {
        Some(SystemTime::now() - Duration::from_secs((max_age_days as u64) * 86_400))
    };

    let mut removed_files = 0u64;
    let mut reclaimed_bytes = 0u64;

    for entry in WalkDir::new(&cache_dir).into_iter().filter_map(|e| e.ok()) {
        if !entry.file_type().is_file() {
            continue;
        }
        let meta = match entry.metadata() {
            Ok(m) => m,
            Err(_) => continue,
        };
        let should_remove = match cutoff {
            None => true,
            Some(c) => meta.modified().map(|m| m < c).unwrap_or(false),
        };
        if !should_remove {
            continue;
        }
        reclaimed_bytes += meta.len();
        removed_files += 1;
        if !dry_run {
            fs::remove_file(entry.path()).map_err(|e| OnoraError::io(entry.path(), e))?;
        }
    }

    Ok(CacheGcReport {
        project_root: project_root.display().to_string(),
        max_age_days,
        dry_run,
        removed_files,
        reclaimed_bytes,
    })
}
