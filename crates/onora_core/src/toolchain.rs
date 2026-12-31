use crate::settings::UserSettings;
use serde::Serialize;
use std::env;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Serialize)]
pub struct DiscoveredBinary {
    pub name: String,
    pub path: Option<PathBuf>,
    pub source: Option<String>,
}

pub fn find_editor(settings: &UserSettings) -> DiscoveredBinary {
    find_tool("onora_editor", settings.editor_binary.as_deref())
}

pub fn find_runner(settings: &UserSettings) -> DiscoveredBinary {
    let primary = find_tool("sandbox_game", settings.runner_binary.as_deref());
    if primary.path.is_some() {
        return primary;
    }
    find_tool("onora_player", None)
}

pub fn find_cooker(settings: &UserSettings) -> DiscoveredBinary {
    find_tool("onora_cook", settings.cooker_binary.as_deref())
}

pub fn find_physics_baker() -> DiscoveredBinary {
    find_tool("gltf_physics_bake", None)
}

pub fn find_blender(settings: &UserSettings) -> DiscoveredBinary {
    if let Some(cfg) = settings.blender_binary.as_deref()
        && !cfg.trim().is_empty()
    {
        return DiscoveredBinary {
            name: "blender".to_string(),
            path: Some(PathBuf::from(cfg.trim())),
            source: Some("settings".to_string()),
        };
    }
    if let Some(path) = find_on_path("blender") {
        return DiscoveredBinary {
            name: "blender".to_string(),
            path: Some(path),
            source: Some("PATH".to_string()),
        };
    }
    if let Some(flatpak) = find_on_path("flatpak")
        && std::process::Command::new(&flatpak)
            .args(["info", "org.blender.Blender"])
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .status()
            .map(|s| s.success())
            .unwrap_or(false)
    {
        return DiscoveredBinary {
            name: "blender".to_string(),
            path: Some(PathBuf::from("flatpak run org.blender.Blender")),
            source: Some("flatpak".to_string()),
        };
    }
    DiscoveredBinary {
        name: "blender".to_string(),
        path: None,
        source: None,
    }
}

pub fn find_daemon() -> DiscoveredBinary {
    let name = "onora_daemon";
    if let Some(path) = find_on_path(name) {
        return DiscoveredBinary {
            name: name.to_string(),
            path: Some(path),
            source: Some("PATH".to_string()),
        };
    }
    let search_roots = [
        env::current_exe().ok().and_then(|p| p.parent().map(Path::to_path_buf)),
        env::current_dir().ok(),
    ];
    let relative_candidates = [
        name.to_string(),
        format!("target/debug/{name}"),
        format!("target/release/{name}"),
    ];
    for root in search_roots.into_iter().flatten() {
        for rel in &relative_candidates {
            let candidate = root.join(rel);
            if is_executable(&candidate) {
                return DiscoveredBinary {
                    name: name.to_string(),
                    path: Some(candidate),
                    source: Some("workspace".to_string()),
                };
            }
        }
    }
    DiscoveredBinary {
        name: name.to_string(),
        path: None,
        source: None,
    }
}

pub fn find_on_path(binary: &str) -> Option<PathBuf> {
    let path_var = env::var_os("PATH")?;
    for dir in env::split_paths(&path_var) {
        let candidate = dir.join(binary);
        if is_executable(&candidate) {
            return Some(candidate);
        }
    }
    None
}

fn find_tool(name: &str, configured: Option<&str>) -> DiscoveredBinary {
    if let Some(cfg) = configured {
        let path = PathBuf::from(cfg);
        if is_executable(&path) {
            return DiscoveredBinary {
                name: name.to_string(),
                path: Some(path),
                source: Some("settings".to_string()),
            };
        }
    }

    if let Some(path) = find_on_path(name) {
        return DiscoveredBinary {
            name: name.to_string(),
            path: Some(path),
            source: Some("PATH".to_string()),
        };
    }

    let search_roots = [
        env::current_dir().ok(),
        env::current_exe().ok().and_then(|p| p.parent().map(Path::to_path_buf)),
    ];
    let relative_candidates = [
        format!("build/{name}"),
        format!("build/bin/{name}"),
        format!("out/build/default/{name}"),
        format!("out/build/release/{name}"),
        format!("out/build/debug/{name}"),
        name.to_string(),
    ];

    for root in search_roots.into_iter().flatten() {
        for rel in &relative_candidates {
            let candidate = root.join(rel);
            if is_executable(&candidate) {
                return DiscoveredBinary {
                    name: name.to_string(),
                    path: Some(candidate),
                    source: Some("workspace".to_string()),
                };
            }
        }
    }

    DiscoveredBinary {
        name: name.to_string(),
        path: None,
        source: None,
    }
}

#[cfg(unix)]
fn is_executable(path: &Path) -> bool {
    use std::os::unix::fs::PermissionsExt;
    path.metadata()
        .map(|m| m.is_file() && (m.permissions().mode() & 0o111 != 0))
        .unwrap_or(false)
}

#[cfg(not(unix))]
fn is_executable(path: &Path) -> bool {
    path.is_file()
}
