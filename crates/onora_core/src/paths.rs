use crate::errors::{OnoraError, Result};
use serde::Serialize;
use sha2::{Digest, Sha256};
use std::env;
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Serialize)]
pub struct XdgPaths {
    pub config_dir: PathBuf,
    pub data_dir: PathBuf,
    pub state_dir: PathBuf,
    pub cache_dir: PathBuf,
    pub runtime_dir: PathBuf,
    pub override_home: Option<PathBuf>,
}

impl XdgPaths {
    pub fn resolve() -> Result<Self> {
        if let Some(onora_home) = env::var_os("ONORA_HOME").filter(|v| !v.is_empty()) {
            let root = PathBuf::from(onora_home);
            return Ok(Self {
                config_dir: root.join("config"),
                data_dir: root.join("data"),
                state_dir: root.join("state"),
                cache_dir: root.join("cache"),
                runtime_dir: root.join("runtime"),
                override_home: Some(root),
            });
        }

        let home = dirs::home_dir().ok_or_else(|| {
            OnoraError::new("no_home_dir", "Could not determine user home directory.")
                .with_hint("Set HOME or ONORA_HOME environment variable.")
        })?;

        let config_base = env_path("XDG_CONFIG_HOME").unwrap_or_else(|| home.join(".config"));
        let data_base = env_path("XDG_DATA_HOME").unwrap_or_else(|| home.join(".local/share"));
        let state_base = env_path("XDG_STATE_HOME").unwrap_or_else(|| home.join(".local/state"));
        let cache_base = env_path("XDG_CACHE_HOME").unwrap_or_else(|| home.join(".cache"));
        let runtime_base = env_path("XDG_RUNTIME_DIR").unwrap_or_else(|| state_base.join("run"));

        Ok(Self {
            config_dir: config_base.join("onora"),
            data_dir: data_base.join("onora"),
            state_dir: state_base.join("onora"),
            cache_dir: cache_base.join("onora"),
            runtime_dir: runtime_base.join("onora"),
            override_home: None,
        })
    }

    pub fn settings_file(&self) -> PathBuf {
        self.config_dir.join("settings.json")
    }

    pub fn projects_index_file(&self) -> PathBuf {
        self.data_dir.join("projects.json")
    }

    pub fn templates_dir(&self) -> PathBuf {
        self.data_dir.join("templates")
    }

    pub fn library_dir(&self) -> PathBuf {
        self.data_dir.join("library")
    }

    pub fn daemon_socket(&self, project_root: &Path) -> PathBuf {
        let mut hasher = Sha256::new();
        hasher.update(project_root.to_string_lossy().as_bytes());
        let digest = hasher.finalize();
        let mut hex = String::with_capacity(16);
        for byte in &digest[..8] {
            hex.push_str(&format!("{byte:02x}"));
        }
        self.runtime_dir.join(format!("{hex}.sock"))
    }

    pub fn ensure_all(&self) -> Result<()> {
        let library_dir = self.library_dir();
        for dir in [
            &self.config_dir,
            &self.data_dir,
            &self.state_dir,
            &self.cache_dir,
            &self.runtime_dir,
            &library_dir,
        ] {
            fs::create_dir_all(dir).map_err(|e| OnoraError::io(dir, e))?;
        }
        Ok(())
    }

    pub fn all_dirs(&self) -> [(&'static str, &Path); 5] {
        [
            ("config", &self.config_dir),
            ("data", &self.data_dir),
            ("state", &self.state_dir),
            ("cache", &self.cache_dir),
            ("runtime", &self.runtime_dir),
        ]
    }
}

fn env_path(var: &str) -> Option<PathBuf> {
    env::var_os(var)
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
}
