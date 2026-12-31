use crate::errors::{OnoraError, Result};
use crate::paths::XdgPaths;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::io::{BufRead, BufReader, Write};
use std::os::unix::net::UnixStream;
use std::path::Path;
use std::time::Duration;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct IpcRequest {
    pub cmd: String,
    #[serde(default)]
    pub args: Value,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct IpcResponse {
    pub ok: bool,
    #[serde(default)]
    pub data: Value,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
}

pub fn send_request(socket_path: &Path, req: &IpcRequest) -> Result<IpcResponse> {
    let mut stream = UnixStream::connect(socket_path).map_err(|e| {
        OnoraError::new(
            "daemon_unreachable",
            format!("Could not connect to daemon socket {}: {e}", socket_path.display()),
        )
        .with_path(socket_path.to_path_buf())
        .with_hint("Start the daemon with 'onora daemon start'.")
    })?;
    let _ = stream.set_read_timeout(Some(Duration::from_secs(10)));
    let _ = stream.set_write_timeout(Some(Duration::from_secs(5)));

    let line = serde_json::to_string(req).map_err(|e| {
        OnoraError::new("serialize_error", format!("Failed to serialize IPC request: {e}"))
    })?;
    stream
        .write_all(format!("{line}\n").as_bytes())
        .map_err(|e| OnoraError::io(socket_path, e))?;
    stream.flush().map_err(|e| OnoraError::io(socket_path, e))?;

    let mut reader = BufReader::new(stream);
    let mut response_line = String::new();
    reader
        .read_line(&mut response_line)
        .map_err(|e| OnoraError::io(socket_path, e))?;

    if response_line.trim().is_empty() {
        return Err(OnoraError::new(
            "daemon_closed",
            "Daemon closed connection without sending a response.",
        )
        .with_path(socket_path.to_path_buf()));
    }

    serde_json::from_str(&response_line).map_err(|e| {
        OnoraError::new(
            "invalid_ipc_response",
            format!("Failed to parse daemon IPC response: {e}"),
        )
        .with_path(socket_path.to_path_buf())
    })
}

pub fn is_daemon_running(paths: &XdgPaths, project_root: &Path) -> bool {
    let sock = paths.daemon_socket(project_root);
    if !sock.exists() {
        return false;
    }
    send_request(
        &sock,
        &IpcRequest {
            cmd: "ping".to_string(),
            args: Value::Null,
        },
    )
    .map(|r| r.ok)
    .unwrap_or(false)
}
