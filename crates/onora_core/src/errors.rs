use serde::Serialize;
use std::path::{Path, PathBuf};
use thiserror::Error;

#[derive(Debug, Clone, Serialize)]
pub struct ErrorPayload {
    pub code: String,
    pub message: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub path: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub key: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub hint: Option<String>,
}

#[derive(Debug, Error)]
#[error("{message}")]
pub struct OnoraError {
    pub code: &'static str,
    pub message: String,
    pub path: Option<PathBuf>,
    pub key: Option<String>,
    pub hint: Option<String>,
    pub exit_code: i32,
}

impl OnoraError {
    pub fn new(code: &'static str, message: impl Into<String>) -> Self {
        Self {
            code,
            message: message.into(),
            path: None,
            key: None,
            hint: None,
            exit_code: 1,
        }
    }

    pub fn with_path(mut self, path: impl Into<PathBuf>) -> Self {
        self.path = Some(path.into());
        self
    }

    pub fn with_key(mut self, key: impl Into<String>) -> Self {
        self.key = Some(key.into());
        self
    }

    pub fn with_hint(mut self, hint: impl Into<String>) -> Self {
        self.hint = Some(hint.into());
        self
    }

    pub fn with_exit_code(mut self, exit_code: i32) -> Self {
        self.exit_code = exit_code;
        self
    }

    pub fn io(path: &Path, err: std::io::Error) -> Self {
        Self::new("io_error", format!("I/O error at {}: {}", path.display(), err))
            .with_path(path.to_path_buf())
            .with_hint("Check file permissions and that the parent directory exists.")
    }

    pub fn json_parse(path: &Path, err: serde_json::Error) -> Self {
        Self::new(
            "invalid_json",
            format!("Failed to parse JSON in {}: {}", path.display(), err),
        )
        .with_path(path.to_path_buf())
        .with_hint("Fix the JSON syntax or restore the file from version control.")
    }

    pub fn not_found(kind: &str, name: impl Into<String>) -> Self {
        let name = name.into();
        Self::new("not_found", format!("{kind} '{name}' was not found"))
            .with_exit_code(2)
    }

    pub fn already_exists(path: &Path, message: impl Into<String>) -> Self {
        Self::new("already_exists", message)
            .with_path(path.to_path_buf())
            .with_exit_code(3)
    }

    pub fn invalid_argument(key: impl Into<String>, message: impl Into<String>) -> Self {
        Self::new("invalid_argument", message)
            .with_key(key)
            .with_exit_code(2)
    }

    pub fn to_payload(&self) -> ErrorPayload {
        ErrorPayload {
            code: self.code.to_string(),
            message: self.message.clone(),
            path: self.path.as_ref().map(|p| p.display().to_string()),
            key: self.key.clone(),
            hint: self.hint.clone(),
        }
    }
}

pub type Result<T> = std::result::Result<T, OnoraError>;
