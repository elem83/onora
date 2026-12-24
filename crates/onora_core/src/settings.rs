use crate::errors::{OnoraError, Result};
use crate::paths::XdgPaths;
use crate::{ENGINE_VERSION, SCHEMA_VERSION};
use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use std::fs;
use std::path::Path;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct UserSettings {
    pub version: u32,
    pub engine_version: String,
    #[serde(default)]
    pub default_template: String,
    #[serde(default)]
    pub default_projects_dir: Option<String>,
    #[serde(default)]
    pub editor_binary: Option<String>,
    #[serde(default)]
    pub runner_binary: Option<String>,
    #[serde(default)]
    pub cooker_binary: Option<String>,
    #[serde(default)]
    pub blender_binary: Option<String>,
    #[serde(default)]
    pub active_project: Option<String>,
    #[serde(default)]
    pub max_texture_size: u32,
    #[serde(default)]
    pub prune_days: i32,
    #[serde(default)]
    pub inbox_dir: Option<String>,
    #[serde(default)]
    pub library_dirs: Vec<String>,
    #[serde(flatten)]
    pub extra: Map<String, Value>,
}

impl Default for UserSettings {
    fn default() -> Self {
        Self {
            version: SCHEMA_VERSION,
            engine_version: ENGINE_VERSION.to_string(),
            default_template: "empty".to_string(),
            default_projects_dir: None,
            editor_binary: None,
            runner_binary: None,
            cooker_binary: None,
            blender_binary: None,
            active_project: None,
            max_texture_size: 2048,
            prune_days: 30,
            inbox_dir: None,
            library_dirs: Vec::new(),
            extra: Map::new(),
        }
    }
}

impl UserSettings {
    pub fn load(paths: &XdgPaths) -> Result<Self> {
        let file = paths.settings_file();
        if !file.exists() {
            return Ok(Self::default());
        }
        let raw = fs::read_to_string(&file).map_err(|e| OnoraError::io(&file, e))?;
        serde_json::from_str(&raw).map_err(|e| OnoraError::json_parse(&file, e))
    }

    pub fn save(&self, paths: &XdgPaths) -> Result<()> {
        let file = paths.settings_file();
        if let Some(parent) = file.parent() {
            fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
        }
        write_json_atomic(&file, self)
    }

    pub fn get(&self, key: &str) -> Result<Value> {
        match key {
            "version" => Ok(Value::from(self.version)),
            "engine_version" => Ok(Value::from(self.engine_version.clone())),
            "default_template" => Ok(Value::from(self.default_template.clone())),
            "default_projects_dir" => Ok(opt_string_value(&self.default_projects_dir)),
            "editor_binary" => Ok(opt_string_value(&self.editor_binary)),
            "runner_binary" => Ok(opt_string_value(&self.runner_binary)),
            "cooker_binary" => Ok(opt_string_value(&self.cooker_binary)),
            "blender_binary" => Ok(opt_string_value(&self.blender_binary)),
            "active_project" => Ok(opt_string_value(&self.active_project)),
            "max_texture_size" => Ok(Value::from(self.max_texture_size)),
            "prune_days" => Ok(Value::from(self.prune_days)),
            "inbox_dir" => Ok(opt_string_value(&self.inbox_dir)),
            "library_dirs" => Ok(Value::from(self.library_dirs.clone())),
            other => self.extra.get(other).cloned().ok_or_else(|| {
                OnoraError::invalid_argument(other, format!("Unknown setting key '{other}'"))
                    .with_hint("Run 'onora settings list' to see available keys.")
            }),
        }
    }

    pub fn set(&mut self, key: &str, raw_value: &str) -> Result<Value> {
        let val = match key {
            "engine_version" => {
                self.engine_version = raw_value.to_string();
                Value::from(self.engine_version.clone())
            }
            "default_template" => {
                if raw_value != "empty" && raw_value != "book-of-dead" {
                    return Err(OnoraError::invalid_argument(
                        key,
                        format!("Invalid template '{raw_value}'"),
                    )
                    .with_hint("Use 'empty' or 'book-of-dead'."));
                }
                self.default_template = raw_value.to_string();
                Value::from(self.default_template.clone())
            }
            "default_projects_dir" => {
                self.default_projects_dir = non_empty_opt(raw_value);
                opt_string_value(&self.default_projects_dir)
            }
            "editor_binary" => {
                self.editor_binary = non_empty_opt(raw_value);
                opt_string_value(&self.editor_binary)
            }
            "runner_binary" => {
                self.runner_binary = non_empty_opt(raw_value);
                opt_string_value(&self.runner_binary)
            }
            "cooker_binary" => {
                self.cooker_binary = non_empty_opt(raw_value);
                opt_string_value(&self.cooker_binary)
            }
            "blender_binary" => {
                self.blender_binary = non_empty_opt(raw_value);
                opt_string_value(&self.blender_binary)
            }
            "active_project" => {
                self.active_project = non_empty_opt(raw_value);
                opt_string_value(&self.active_project)
            }
            "inbox_dir" => {
                self.inbox_dir = non_empty_opt(raw_value);
                opt_string_value(&self.inbox_dir)
            }
            "library_dirs" => {
                let list: Vec<String> = serde_json::from_str(raw_value).unwrap_or_else(|_| {
                    raw_value
                        .split(',')
                        .map(|s| s.trim().to_string())
                        .filter(|s| !s.is_empty())
                        .collect()
                });
                self.library_dirs = list;
                Value::from(self.library_dirs.clone())
            }
            "max_texture_size" => {
                let parsed: u32 = raw_value.parse().map_err(|_| {
                    OnoraError::invalid_argument(
                        key,
                        format!("Expected positive integer for '{key}', got '{raw_value}'"),
                    )
                })?;
                if parsed == 0 || parsed > 16384 {
                    return Err(OnoraError::invalid_argument(
                        key,
                        format!("max_texture_size must be between 1 and 16384, got {parsed}"),
                    ));
                }
                self.max_texture_size = parsed;
                Value::from(parsed)
            }
            "prune_days" => {
                let parsed: i32 = raw_value.parse().map_err(|_| {
                    OnoraError::invalid_argument(
                        key,
                        format!("Expected integer for '{key}', got '{raw_value}'"),
                    )
                })?;
                self.prune_days = parsed;
                Value::from(parsed)
            }
            "version" => {
                return Err(OnoraError::invalid_argument(
                    key,
                    "Setting 'version' is read-only.",
                ));
            }
            other => {
                let parsed = serde_json::from_str::<Value>(raw_value)
                    .unwrap_or_else(|_| Value::String(raw_value.to_string()));
                self.extra.insert(other.to_string(), parsed.clone());
                parsed
            }
        };
        Ok(val)
    }
}

fn opt_string_value(opt: &Option<String>) -> Value {
    match opt {
        Some(s) => Value::from(s.clone()),
        None => Value::Null,
    }
}

fn non_empty_opt(raw: &str) -> Option<String> {
    if raw.is_empty() || raw == "null" {
        None
    } else {
        Some(raw.to_string())
    }
}

pub fn write_json_atomic<T: Serialize>(path: &Path, value: &T) -> Result<()> {
    let text = serde_json::to_string_pretty(value).map_err(|e| {
        OnoraError::new("serialize_error", format!("Failed to serialize {}: {}", path.display(), e))
            .with_path(path.to_path_buf())
    })?;
    let tmp = path.with_extension("json.tmp");
    fs::write(&tmp, format!("{text}\n")).map_err(|e| OnoraError::io(&tmp, e))?;
    fs::rename(&tmp, path).map_err(|e| OnoraError::io(path, e))?;
    Ok(())
}
