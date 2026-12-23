use crate::cache;
use crate::errors::Result;
use crate::paths::XdgPaths;
use crate::project;
use crate::settings::UserSettings;
use crate::toolchain;
use serde::Serialize;
use std::fs;
use std::path::Path;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum CheckStatus {
    Ok,
    Warn,
    Error,
}

#[derive(Debug, Clone, Serialize)]
pub struct DoctorCheck {
    pub id: String,
    pub category: String,
    pub status: CheckStatus,
    pub message: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub path: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub hint: Option<String>,
    pub fixed: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct DoctorReport {
    pub ok: bool,
    pub checks: Vec<DoctorCheck>,
    pub summary: DoctorSummary,
}

#[derive(Debug, Clone, Serialize)]
pub struct DoctorSummary {
    pub ok: usize,
    pub warn: usize,
    pub error: usize,
    pub fixed: usize,
}

pub fn run(paths: &XdgPaths, settings: &UserSettings, project_root: Option<&Path>, fix: bool) -> Result<DoctorReport> {
    let mut checks = Vec::new();

    for (label, dir) in paths.all_dirs() {
        let mut fixed = false;
        if !dir.exists() && fix {
            if fs::create_dir_all(dir).is_ok() {
                fixed = true;
            }
        }
        if dir.exists() {
            let writable = is_dir_writable(dir);
            checks.push(DoctorCheck {
                id: format!("xdg.{label}"),
                category: "paths".to_string(),
                status: if writable {
                    CheckStatus::Ok
                } else {
                    CheckStatus::Error
                },
                message: if writable {
                    format!("{label} directory is ready")
                } else {
                    format!("{label} directory is not writable")
                },
                path: Some(dir.display().to_string()),
                hint: if writable {
                    None
                } else {
                    Some("Check directory permissions or set ONORA_HOME to a writable path.".to_string())
                },
                fixed,
            });
        } else {
            checks.push(DoctorCheck {
                id: format!("xdg.{label}"),
                category: "paths".to_string(),
                status: CheckStatus::Warn,
                message: format!("{label} directory does not exist yet"),
                path: Some(dir.display().to_string()),
                hint: Some("Run 'onora doctor --fix' to create missing directories.".to_string()),
                fixed,
            });
        }
    }

    for (tool, required) in [
        ("cmake", false),
        ("ninja", false),
        ("rustc", false),
        ("cargo", false),
    ] {
        match toolchain::find_on_path(tool) {
            Some(p) => checks.push(DoctorCheck {
                id: format!("toolchain.{tool}"),
                category: "toolchain".to_string(),
                status: CheckStatus::Ok,
                message: format!("{tool} found"),
                path: Some(p.display().to_string()),
                hint: None,
                fixed: false,
            }),
            None => checks.push(DoctorCheck {
                id: format!("toolchain.{tool}"),
                category: "toolchain".to_string(),
                status: if required {
                    CheckStatus::Error
                } else {
                    CheckStatus::Warn
                },
                message: format!("{tool} not found on PATH"),
                path: None,
                hint: Some(format!("Install '{tool}' if you need to build or use this workflow.")),
                fixed: false,
            }),
        }
    }

    for tool in [
        toolchain::find_editor(settings),
        toolchain::find_cooker(settings),
        toolchain::find_physics_baker(),
        toolchain::find_blender(settings),
    ] {
        match tool.path {
            Some(p) => checks.push(DoctorCheck {
                id: format!("engine.{}", tool.name),
                category: "engine".to_string(),
                status: CheckStatus::Ok,
                message: format!("{} available ({})", tool.name, tool.source.unwrap_or_default()),
                path: Some(p.display().to_string()),
                hint: None,
                fixed: false,
            }),
            None => checks.push(DoctorCheck {
                id: format!("engine.{}", tool.name),
                category: "engine".to_string(),
                status: CheckStatus::Warn,
                message: format!("{} binary not built or configured", tool.name),
                path: None,
                hint: Some("Build the C++ targets with cmake/ninja or configure the binary path via 'onora settings set'.".to_string()),
                fixed: false,
            }),
        }
    }

    checks.push(check_gpu());

    if let Some(root) = project_root {
        let mut repaired = false;
        if fix && project::project_manifest_path(root).exists() {
            let report = project::repair_project(paths, root)?;
            repaired = !report.actions.is_empty();
        }
        match project::project_info(paths, root) {
            Ok(info) => {
                let status = if info.issues.is_empty() {
                    CheckStatus::Ok
                } else {
                    CheckStatus::Warn
                };
                let msg = if info.issues.is_empty() {
                    format!(
                        "Project '{}' is healthy ({} scenes, {} assets)",
                        info.manifest.name, info.scene_count, info.asset_count
                    )
                } else {
                    format!(
                        "Project '{}' has {} issue(s): {}",
                        info.manifest.name,
                        info.issues.len(),
                        info.issues.join("; ")
                    )
                };
                checks.push(DoctorCheck {
                    id: "project.manifest".to_string(),
                    category: "project".to_string(),
                    status,
                    message: msg,
                    path: Some(root.display().to_string()),
                    hint: if info.issues.is_empty() {
                        None
                    } else {
                        Some("Run 'onora doctor --fix' or 'onora projects repair'.".to_string())
                    },
                    fixed: repaired,
                });

                let verify = cache::verify(root);
                checks.push(DoctorCheck {
                    id: "project.cache".to_string(),
                    category: "cache".to_string(),
                    status: if verify.ok {
                        CheckStatus::Ok
                    } else {
                        CheckStatus::Warn
                    },
                    message: if verify.ok {
                        format!("Cache verified ({} files checked)", verify.files_checked)
                    } else {
                        format!("Cache has {} empty file(s)", verify.empty_files.len())
                    },
                    path: Some(project::project_cache_dir(root).display().to_string()),
                    hint: if verify.ok {
                        None
                    } else {
                        Some("Run 'onora cache gc --max-age-days 0' and recook.".to_string())
                    },
                    fixed: false,
                });
            }
            Err(err) => {
                checks.push(DoctorCheck {
                    id: "project.manifest".to_string(),
                    category: "project".to_string(),
                    status: CheckStatus::Error,
                    message: err.message,
                    path: Some(root.display().to_string()),
                    hint: err.hint,
                    fixed: false,
                });
            }
        }
    }

    let ok_count = checks.iter().filter(|c| c.status == CheckStatus::Ok).count();
    let warn_count = checks.iter().filter(|c| c.status == CheckStatus::Warn).count();
    let err_count = checks.iter().filter(|c| c.status == CheckStatus::Error).count();
    let fixed_count = checks.iter().filter(|c| c.fixed).count();

    Ok(DoctorReport {
        ok: err_count == 0,
        checks,
        summary: DoctorSummary {
            ok: ok_count,
            warn: warn_count,
            error: err_count,
            fixed: fixed_count,
        },
    })
}

fn check_gpu() -> DoctorCheck {
    let dri = Path::new("/dev/dri");
    if dri.exists() {
        let render_nodes = fs::read_dir(dri)
            .ok()
            .into_iter()
            .flatten()
            .filter_map(|e| e.ok())
            .filter(|e| e.file_name().to_string_lossy().starts_with("renderD"))
            .count();
        if render_nodes > 0 {
            return DoctorCheck {
                id: "gpu.vulkan".to_string(),
                category: "gpu".to_string(),
                status: CheckStatus::Ok,
                message: format!("Found {render_nodes} GPU render node(s) in /dev/dri"),
                path: Some(dri.display().to_string()),
                hint: None,
                fixed: false,
            };
        }
    }
    DoctorCheck {
        id: "gpu.vulkan".to_string(),
        category: "gpu".to_string(),
        status: CheckStatus::Warn,
        message: "No GPU render nodes detected under /dev/dri".to_string(),
        path: None,
        hint: Some("Headless cooking still works; editor viewport requires a Vulkan-capable GPU.".to_string()),
        fixed: false,
    }
}

fn is_dir_writable(dir: &Path) -> bool {
    let probe = dir.join(".onora_write_probe");
    match fs::write(&probe, b"ok") {
        Ok(()) => {
            let _ = fs::remove_file(&probe);
            true
        }
        Err(_) => false,
    }
}
