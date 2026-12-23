use egs_api::api::types::account::UserData;
use egs_api::api::types::download_manifest::DownloadManifest;
use egs_api::api::types::fab_asset_manifest::DownloadInfo;
use egs_api::api::types::fab_search::FabSearchParams;
use egs_api::EpicGames;
use flate2::read::ZlibDecoder;
use onora_core::errors::{OnoraError, Result};
use onora_core::install::{self, InstallOptions, InstallReport};
use onora_core::XdgPaths;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs;
use std::io::Read;
use std::path::{Component, Path, PathBuf};

pub const EPIC_AUTH_REDIRECT_URL: &str =
    "https://www.epicgames.com/id/api/redirect?clientId=34a02cf8f4414e29b15921876da36f9a&responseType=code";

const EPIC_CHUNK_MAGIC: u32 = 0xB1FE_3AA2;
const EPIC_CHUNK_STORED_COMPRESSED: u8 = 0x01;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabAccount {
    pub account_id: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub display_name: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabLibraryItem {
    pub id: String,
    pub title: String,
    pub namespace: String,
    pub raw: serde_json::Value,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabCatalogItem {
    pub uid: String,
    pub title: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub seller: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub category: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub listing_type: Option<String>,
    pub is_free: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub thumbnail_url: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabFormatFileInfo {
    pub uid: String,
    pub name: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub file_size: Option<u64>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabFormatInfo {
    pub code: String,
    pub name: String,
    pub files: Vec<FabFormatFileInfo>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabInstallOptions {
    pub target: String,
    pub format: Option<String>,
    pub pack_name: Option<String>,
    pub collection: Option<String>,
    pub tags: Vec<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FabDownloadReport {
    pub target: String,
    pub pack_name: String,
    pub format: String,
    pub downloaded_files: usize,
    pub downloaded_bytes: u64,
    pub install: InstallReport,
}

pub fn session_file(paths: &XdgPaths) -> PathBuf {
    paths.config_dir.join("fab_session.json")
}

pub fn has_session(paths: &XdgPaths) -> bool {
    session_file(paths).exists()
}

pub fn logout(paths: &XdgPaths) -> Result<bool> {
    let file = session_file(paths);
    if !file.exists() {
        return Ok(false);
    }
    fs::remove_file(&file).map_err(|e| OnoraError::io(&file, e))?;
    Ok(true)
}

fn save_user_data(paths: &XdgPaths, user: &UserData) -> Result<()> {
    paths.ensure_all()?;
    let file = session_file(paths);
    let text = serde_json::to_string_pretty(user).map_err(|e| {
        OnoraError::new("serialize_error", format!("Failed to serialize Fab session: {e}"))
    })?;
    let tmp = file.with_extension("json.tmp");
    fs::write(&tmp, format!("{text}\n")).map_err(|e| OnoraError::io(&tmp, e))?;
    set_private_permissions(&tmp)?;
    fs::rename(&tmp, &file).map_err(|e| OnoraError::io(&file, e))?;
    Ok(())
}

fn load_user_data(paths: &XdgPaths) -> Result<UserData> {
    let file = session_file(paths);
    if !file.exists() {
        return Err(OnoraError::new("fab_not_logged_in", "No Fab session found.")
            .with_path(file)
            .with_hint("Run 'onora fab auth-url', sign in, then run 'onora fab login --code <CODE>'."));
    }
    let raw = fs::read_to_string(&file).map_err(|e| OnoraError::io(&file, e))?;
    serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(&file, e))
}

#[cfg(unix)]
fn set_private_permissions(path: &Path) -> Result<()> {
    use std::os::unix::fs::PermissionsExt;
    let mut perms = fs::metadata(path)
        .map_err(|e| OnoraError::io(path, e))?
        .permissions();
    perms.set_mode(0o600);
    fs::set_permissions(path, perms).map_err(|e| OnoraError::io(path, e))?;
    Ok(())
}

#[cfg(not(unix))]
fn set_private_permissions(_path: &Path) -> Result<()> {
    Ok(())
}

fn build_runtime() -> Result<tokio::runtime::Runtime> {
    tokio::runtime::Runtime::new().map_err(|e| {
        OnoraError::new("runtime_error", format!("Failed to create async runtime: {e}"))
    })
}

async fn authenticated_client(paths: &XdgPaths) -> Result<(EpicGames, UserData)> {
    let stored = load_user_data(paths)?;
    let mut egs = EpicGames::new();
    egs.set_user_details(stored);
    if !egs.login().await {
        return Err(OnoraError::new(
            "fab_session_expired",
            "Stored Fab session could not be refreshed.",
        )
        .with_hint("Re-authenticate with 'onora fab auth-url' and 'onora fab login --code <CODE>'."));
    }
    let details = egs.user_details();
    save_user_data(paths, &details)?;
    Ok((egs, details))
}

pub fn login_with_code(paths: &XdgPaths, code: &str) -> Result<FabAccount> {
    let rt = build_runtime()?;
    rt.block_on(async {
        let mut egs = EpicGames::new();
        let ok = egs.auth_code(None, Some(code.trim().to_string())).await;
        if !ok {
            return Err(OnoraError::new(
                "fab_auth_failed",
                "Epic/Fab rejected the authorization code.",
            )
            .with_hint("Fetch a fresh code from 'onora fab auth-url' and retry."));
        }
        let details = egs.user_details();
        save_user_data(paths, &details)?;
        account_from_user_data(&details)
    })
}

pub fn whoami(paths: &XdgPaths) -> Result<FabAccount> {
    let rt = build_runtime()?;
    rt.block_on(async {
        let (_, details) = authenticated_client(paths).await?;
        account_from_user_data(&details)
    })
}

pub fn list_library(paths: &XdgPaths) -> Result<Vec<FabLibraryItem>> {
    let rt = build_runtime()?;
    rt.block_on(async {
        let (mut egs, details) = authenticated_client(paths).await?;
        let account_id = details.account_id.ok_or_else(|| {
            OnoraError::new("fab_missing_account_id", "Fab session has no account_id.")
        })?;
        let raw_items = egs.try_fab_library_items(account_id).await.map_err(|e| {
            OnoraError::new("fab_library_failed", format!("Failed to fetch Fab library items: {e}"))
        })?;
        let value = serde_json::to_value(raw_items).map_err(|e| {
            OnoraError::new("serialize_error", format!("Failed to convert Fab library items: {e}"))
        })?;
        Ok(normalize_items(&value))
    })
}

pub fn search_library(paths: &XdgPaths, query: &str) -> Result<Vec<FabLibraryItem>> {
    let lower = query.to_lowercase();
    let items = list_library(paths)?;
    Ok(items
        .into_iter()
        .filter(|item| {
            item.title.to_lowercase().contains(&lower)
                || item.namespace.to_lowercase().contains(&lower)
                || item.id.to_lowercase().contains(&lower)
                || item.raw.to_string().to_lowercase().contains(&lower)
        })
        .collect())
}

pub fn search_marketplace(
    paths: &XdgPaths,
    query: &str,
    free_only: bool,
    count: u32,
) -> Result<Vec<FabCatalogItem>> {
    let rt = build_runtime()?;
    rt.block_on(async {
        let egs = if has_session(paths) {
            authenticated_client(paths).await.map(|(c, _)| c).unwrap_or_else(|_| EpicGames::new())
        } else {
            EpicGames::new()
        };
        let params = FabSearchParams {
            q: if query.trim().is_empty() {
                None
            } else {
                Some(query.trim().to_string())
            },
            is_free: if free_only { Some(true) } else { None },
            count: Some(count.clamp(1, 50)),
            ..FabSearchParams::default()
        };
        let res = egs.try_fab_search(&params).await.map_err(|e| {
            OnoraError::new("fab_search_failed", format!("Fab marketplace search failed: {e}"))
        })?;
        Ok(res
            .results
            .into_iter()
            .map(|entry| FabCatalogItem {
                uid: entry.uid,
                title: entry.title.unwrap_or_default(),
                seller: entry.user.and_then(|u| u.seller_name),
                category: entry.category.and_then(|c| c.name),
                listing_type: entry.listing_type,
                is_free: entry.is_free.unwrap_or(false),
                thumbnail_url: entry
                    .thumbnails
                    .and_then(|ts| ts.into_iter().find_map(|t| t.media_url)),
            })
            .collect())
    })
}

pub fn listing_formats(paths: &XdgPaths, listing_uid: &str) -> Result<Vec<FabFormatInfo>> {
    let rt = build_runtime()?;
    rt.block_on(async {
        let (egs, _) = authenticated_client(paths).await?;
        let raw = egs.try_fab_listing_formats(listing_uid).await.map_err(|e| {
            OnoraError::new(
                "fab_formats_failed",
                format!("Failed to fetch formats for '{listing_uid}': {e}"),
            )
        })?;
        Ok(raw
            .into_iter()
            .filter_map(|fmt| {
                let ft = fmt.asset_format_type?;
                let code = ft.code?;
                let name = ft.name.unwrap_or_else(|| code.clone());
                let files = fmt
                    .files
                    .unwrap_or_default()
                    .into_iter()
                    .filter_map(|f| {
                        let uid = f.uid?;
                        Some(FabFormatFileInfo {
                            uid,
                            name: f.name.unwrap_or_default(),
                            file_size: f.file_size,
                        })
                    })
                    .collect();
                Some(FabFormatInfo { code, name, files })
            })
            .collect())
    })
}

pub fn add_to_library(paths: &XdgPaths, listing_uid: &str) -> Result<()> {
    let rt = build_runtime()?;
    rt.block_on(async {
        let (egs, _) = authenticated_client(paths).await?;
        egs.fab_add_to_library(listing_uid).await.map_err(|e| {
            OnoraError::new(
                "fab_claim_failed",
                format!("Failed to add '{listing_uid}' to Fab library: {e}"),
            )
        })
    })
}

pub fn download_and_install(
    paths: &XdgPaths,
    project_root: &Path,
    opts: &FabInstallOptions,
) -> Result<FabDownloadReport> {
    let rt = build_runtime()?;
    let (pack_name, chosen_format, staging_dir, downloaded_files, downloaded_bytes) =
        rt.block_on(async {
            let (mut egs, details) = authenticated_client(paths).await?;
            let account_id = details.account_id.ok_or_else(|| {
                OnoraError::new("fab_missing_account_id", "Fab session has no account_id.")
            })?;

            let target = opts.target.trim();
            let (download_info, resolved_pack, resolved_format) =
                resolve_download_info(&mut egs, &account_id, target, opts.format.as_deref())
                    .await?;

            let pack_name = opts
                .pack_name
                .clone()
                .filter(|s| !s.trim().is_empty())
                .unwrap_or_else(|| sanitize_pack_name(&resolved_pack));

            let base_url = download_info
                .distribution_point_base_urls
                .first()
                .cloned()
                .ok_or_else(|| {
                    OnoraError::new(
                        "fab_no_distribution_point",
                        "Fab download manifest did not include any distribution point base URLs.",
                    )
                })?;

            let manifest = egs
                .fab_download_manifest(download_info, &base_url)
                .await
                .map_err(|e| {
                    OnoraError::new(
                        "fab_manifest_failed",
                        format!("Failed to download Fab manifest: {e}"),
                    )
                })?;

            let staging_dir = paths.cache_dir.join("fab-staging").join(&pack_name);
            if staging_dir.exists() {
                fs::remove_dir_all(&staging_dir).map_err(|e| OnoraError::io(&staging_dir, e))?;
            }
            fs::create_dir_all(&staging_dir).map_err(|e| OnoraError::io(&staging_dir, e))?;

            let (files, bytes) = download_manifest_files(&manifest, &staging_dir).await?;
            Ok::<_, OnoraError>((pack_name, resolved_format, staging_dir, files, bytes))
        })?;

    let mut tags = opts.tags.clone();
    if !tags.iter().any(|t| t.eq_ignore_ascii_case("fab")) {
        tags.push("fab".to_string());
    }
    let install_opts = InstallOptions {
        pack_name: Some(pack_name.clone()),
        collection: opts.collection.clone(),
        tags,
        origin: Some(format!("fab:{}", opts.target.trim())),
        license: Some("Fab Standard License".to_string()),
    };
    let install_result = install::install_source(project_root, &staging_dir, &install_opts);
    let _ = fs::remove_dir_all(&staging_dir);
    let install_report = install_result?;

    Ok(FabDownloadReport {
        target: opts.target.clone(),
        pack_name,
        format: chosen_format,
        downloaded_files,
        downloaded_bytes,
        install: install_report,
    })
}

async fn resolve_download_info(
    egs: &mut EpicGames,
    account_id: &str,
    target: &str,
    preferred_format: Option<&str>,
) -> Result<(DownloadInfo, String, String)> {
    let lower = target.to_lowercase();
    if let Ok(library) = egs.try_fab_library_items(account_id.to_string()).await
        && let Ok(value) = serde_json::to_value(library)
    {
        for item in normalize_items(&value) {
            let matches = item.id.eq_ignore_ascii_case(target)
                || item.title.to_lowercase() == lower
                || item.title.to_lowercase().contains(&lower);
            if !matches {
                continue;
            }
            let artifact_id = item
                .raw
                .get("assetId")
                .or_else(|| item.raw.get("artifactId"))
                .and_then(|v| v.as_str())
                .unwrap_or(&item.id);
            let namespace = item
                .raw
                .get("assetNamespace")
                .or_else(|| item.raw.get("namespace"))
                .and_then(|v| v.as_str())
                .unwrap_or(&item.namespace);
            if let Ok(infos) = egs
                .fab_asset_manifest(artifact_id, namespace, &item.id, None)
                .await
                && let Some(chosen) = pick_download_info(infos, preferred_format)
            {
                let fmt = chosen.asset_format.clone();
                return Ok((chosen, item.title, fmt));
            }
        }
    }

    let formats = egs.try_fab_listing_formats(target).await.map_err(|e| {
        OnoraError::new(
            "fab_resolve_failed",
            format!("Could not find '{target}' in your Fab library or fetch its formats: {e}"),
        )
        .with_hint("Use 'onora fab list' or 'onora fab catalog <query>' to find a valid asset ID.")
    })?;

    let (fmt_code, file_uid, file_name) = pick_format_file(&formats, preferred_format).ok_or_else(|| {
        OnoraError::new(
            "fab_no_downloadable_format",
            format!("Listing '{target}' has no downloadable files for the requested format."),
        )
        .with_hint("Inspect available formats with 'onora fab formats <listing_uid>'.")
    })?;

    let info = egs
        .try_fab_file_download_info(target, &fmt_code, &file_uid)
        .await
        .map_err(|e| {
            OnoraError::new(
                "fab_download_info_failed",
                format!("Failed to get download info for '{target}' ({fmt_code}): {e}"),
            )
            .with_hint("Make sure you own the asset (claim free listings with 'onora fab claim <uid>').")
        })?;

    let pack_label = if file_name.is_empty() {
        target.to_string()
    } else {
        file_name
    };
    Ok((info, pack_label, fmt_code))
}

fn pick_download_info(
    infos: Vec<DownloadInfo>,
    preferred_format: Option<&str>,
) -> Option<DownloadInfo> {
    if let Some(pref) = preferred_format {
        let p = pref.to_lowercase();
        if let Some(found) = infos
            .iter()
            .find(|i| i.asset_format.to_lowercase().contains(&p))
        {
            return Some(found.clone());
        }
    }
    let priority = ["gltf", "glb", "fbx", "textures", "usd", "unreal-engine"];
    for key in priority {
        if let Some(found) = infos
            .iter()
            .find(|i| i.asset_format.to_lowercase().contains(key))
        {
            return Some(found.clone());
        }
    }
    infos.into_iter().next()
}

fn pick_format_file(
    formats: &[egs_api::api::types::fab_search::FabListingFormat],
    preferred_format: Option<&str>,
) -> Option<(String, String, String)> {
    let mut candidates = Vec::new();
    for fmt in formats {
        let Some(code) = fmt
            .asset_format_type
            .as_ref()
            .and_then(|t| t.code.as_deref())
        else {
            continue;
        };
        let Some(files) = fmt.files.as_ref() else {
            continue;
        };
        for file in files {
            if let Some(uid) = file.uid.as_deref() {
                candidates.push((
                    code.to_string(),
                    uid.to_string(),
                    file.name.clone().unwrap_or_default(),
                ));
            }
        }
    }
    if let Some(pref) = preferred_format {
        let p = pref.to_lowercase();
        if let Some(found) = candidates.iter().find(|(c, _, _)| c.to_lowercase().contains(&p)) {
            return Some(found.clone());
        }
    }
    let priority = ["gltf", "glb", "fbx", "texture", "usd", "blender", "unreal-engine"];
    for key in priority {
        if let Some(found) = candidates.iter().find(|(c, _, _)| c.to_lowercase().contains(key)) {
            return Some(found.clone());
        }
    }
    candidates.into_iter().next()
}

async fn download_manifest_files(
    manifest: &DownloadManifest,
    staging_dir: &Path,
) -> Result<(usize, u64)> {
    let client = reqwest::Client::new();
    let files = manifest.files();
    let mut chunk_cache: HashMap<String, Vec<u8>> = HashMap::new();
    let mut downloaded_files = 0usize;
    let mut downloaded_bytes = 0u64;

    for (rel_name, file_manifest) in &files {
        let safe_rel = sanitize_relative_path(rel_name)?;
        let dest = staging_dir.join(&safe_rel);
        if let Some(parent) = dest.parent() {
            fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
        }
        let mut out_bytes = Vec::new();
        for part in &file_manifest.file_chunk_parts {
            let chunk_bytes = if let Some(cached) = chunk_cache.get(&part.guid) {
                cached
            } else {
                let url = part.link.as_ref().ok_or_else(|| {
                    OnoraError::new(
                        "fab_missing_chunk_url",
                        format!("Missing download URL for chunk '{}' in '{rel_name}'.", part.guid),
                    )
                })?;
                let resp = client.get(url.as_str()).send().await.map_err(|e| {
                    OnoraError::new(
                        "fab_http_error",
                        format!("Failed to download chunk '{}': {e}", part.guid),
                    )
                })?;
                if !resp.status().is_success() {
                    return Err(OnoraError::new(
                        "fab_http_status",
                        format!("Chunk '{}' returned HTTP {}.", part.guid, resp.status()),
                    ));
                }
                let raw = resp.bytes().await.map_err(|e| {
                    OnoraError::new(
                        "fab_http_body_error",
                        format!("Failed to read chunk '{}' body: {e}", part.guid),
                    )
                })?;
                downloaded_bytes += raw.len() as u64;
                let decoded = decode_epic_chunk(&raw)?;
                chunk_cache.insert(part.guid.clone(), decoded);
                chunk_cache.get(&part.guid).expect("inserted chunk")
            };
            let start = part.offset as usize;
            let end = start.saturating_add(part.size as usize);
            if end > chunk_bytes.len() {
                return Err(OnoraError::new(
                    "fab_chunk_bounds",
                    format!(
                        "Chunk '{}' range [{start}..{end}] exceeds decoded chunk size {}.",
                        part.guid,
                        chunk_bytes.len()
                    ),
                ));
            }
            out_bytes.extend_from_slice(&chunk_bytes[start..end]);
        }
        fs::write(&dest, &out_bytes).map_err(|e| OnoraError::io(&dest, e))?;
        downloaded_files += 1;
    }

    Ok((downloaded_files, downloaded_bytes))
}

pub fn decode_epic_chunk(raw: &[u8]) -> Result<Vec<u8>> {
    if raw.len() < 41 {
        return Ok(raw.to_vec());
    }
    let magic = u32::from_le_bytes([raw[0], raw[1], raw[2], raw[3]]);
    if magic != EPIC_CHUNK_MAGIC {
        return Ok(raw.to_vec());
    }
    let header_size = u32::from_le_bytes([raw[8], raw[9], raw[10], raw[11]]) as usize;
    if header_size > raw.len() {
        return Err(OnoraError::new(
            "fab_chunk_corrupt",
            format!("Epic chunk header size {header_size} exceeds buffer length {}.", raw.len()),
        ));
    }
    let stored_as = raw[40];
    let payload = &raw[header_size..];
    if (stored_as & EPIC_CHUNK_STORED_COMPRESSED) != 0 {
        let mut decoder = ZlibDecoder::new(payload);
        let mut out = Vec::new();
        decoder.read_to_end(&mut out).map_err(|e| {
            OnoraError::new(
                "fab_chunk_decompress_failed",
                format!("Failed to decompress Epic chunk: {e}"),
            )
        })?;
        Ok(out)
    } else {
        Ok(payload.to_vec())
    }
}

fn sanitize_relative_path(raw: &str) -> Result<PathBuf> {
    let normalized = raw.replace('\\', "/");
    let mut out = PathBuf::new();
    for comp in Path::new(&normalized).components() {
        match comp {
            Component::Normal(s) => out.push(s),
            Component::CurDir => {}
            Component::ParentDir | Component::RootDir | Component::Prefix(_) => {
                return Err(OnoraError::new(
                    "fab_unsafe_path",
                    format!("Refusing unsafe path in Fab manifest: '{raw}'"),
                ));
            }
        }
    }
    if out.as_os_str().is_empty() {
        return Err(OnoraError::new(
            "fab_unsafe_path",
            format!("Empty path in Fab manifest: '{raw}'"),
        ));
    }
    Ok(out)
}

fn sanitize_pack_name(raw: &str) -> String {
    let cleaned: String = raw
        .chars()
        .map(|c| {
            if c.is_ascii_alphanumeric() || c == '-' || c == '_' {
                c.to_ascii_lowercase()
            } else {
                '_'
            }
        })
        .collect();
    let trimmed = cleaned.trim_matches('_');
    if trimmed.is_empty() {
        "fab_pack".to_string()
    } else {
        trimmed.to_string()
    }
}

fn account_from_user_data(details: &UserData) -> Result<FabAccount> {
    let account_id = details.account_id.clone().ok_or_else(|| {
        OnoraError::new("fab_missing_account_id", "Authenticated session is missing account_id.")
    })?;
    Ok(FabAccount {
        account_id,
        display_name: details.display_name.clone(),
    })
}

fn normalize_items(value: &serde_json::Value) -> Vec<FabLibraryItem> {
    let mut out = Vec::new();
    let arr = match value {
        serde_json::Value::Array(a) => a.as_slice(),
        serde_json::Value::Object(map) => match map.get("results").and_then(|v| v.as_array()) {
            Some(a) => a.as_slice(),
            None => return out,
        },
        _ => return out,
    };
    for entry in arr {
        let id = entry
            .get("assetId")
            .or_else(|| entry.get("uid"))
            .or_else(|| entry.get("id"))
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .to_string();
        let title = entry
            .get("title")
            .or_else(|| entry.get("name"))
            .and_then(|v| v.as_str())
            .unwrap_or(&id)
            .to_string();
        let namespace = entry
            .get("assetNamespace")
            .or_else(|| entry.get("namespace"))
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .to_string();
        out.push(FabLibraryItem {
            id,
            title,
            namespace,
            raw: entry.clone(),
        });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use flate2::write::ZlibEncoder;
    use flate2::Compression;
    use std::io::Write;

    #[test]
    fn decodes_compressed_epic_chunk() {
        let payload = b"onora fab chunk payload test data";
        let mut encoder = ZlibEncoder::new(Vec::new(), Compression::default());
        encoder.write_all(payload).expect("write payload");
        let compressed = encoder.finish().expect("finish zlib");

        let mut chunk = vec![0u8; 41];
        chunk[0..4].copy_from_slice(&EPIC_CHUNK_MAGIC.to_le_bytes());
        chunk[8..12].copy_from_slice(&41u32.to_le_bytes());
        chunk[40] = EPIC_CHUNK_STORED_COMPRESSED;
        chunk.extend_from_slice(&compressed);

        let decoded = decode_epic_chunk(&chunk).expect("decode chunk");
        assert_eq!(decoded, payload);
    }

    #[test]
    fn rejects_path_traversal_in_manifest() {
        assert!(sanitize_relative_path("../escape.png").is_err());
        assert!(sanitize_relative_path("/etc/passwd").is_err());
        assert_eq!(
            sanitize_relative_path("textures\\albedo.png").expect("valid path"),
            PathBuf::from("textures/albedo.png")
        );
    }
}
