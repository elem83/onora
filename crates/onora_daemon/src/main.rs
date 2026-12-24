use clap::Parser;
use notify::{Event, EventKind, RecommendedWatcher, RecursiveMode, Watcher};
use onora_core::ipc::{self, IpcRequest, IpcResponse};
use onora_core::library::{self as asset_library, LibraryFilter, LibraryImportOptions};
use onora_core::project;
use onora_core::registry::AssetRegistry;
use onora_core::settings::UserSettings;
use onora_core::thumbnails;
use onora_core::toolchain;
use onora_core::XdgPaths;
use serde_json::{json, Value};
use std::collections::VecDeque;
use std::fs;
use std::io::{BufRead, BufReader, Write};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::PathBuf;
use std::process::Command;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{mpsc, Arc, Mutex};
use std::thread;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

const MAX_EVENTS: usize = 256;

#[derive(Debug, Parser)]
#[command(name = "onora_daemon", about = "Per-project Onora asset daemon")]
struct Args {
    #[arg(long, help = "Project root containing .onora/project.json")]
    project: PathBuf,
}

enum JobKind {
    Scan,
    Validate,
    BakeThumbnails { force: bool },
    CookAssets,
    CookAsset { target: String },
    Shutdown,
}

struct DaemonJob {
    id: u64,
    kind: JobKind,
}

struct DaemonState {
    project_root: PathBuf,
    socket_path: PathBuf,
    started_at: u64,
    next_seq: u64,
    next_job_id: u64,
    queue_depth: usize,
    pending_scan: bool,
    pending_validate: bool,
    pending_thumbs: bool,
    pending_thumbs_force: bool,
    pending_cook: bool,
    active_job: Option<String>,
    completed_jobs: u64,
    events: VecDeque<Value>,
    running: AtomicBool,
}

impl DaemonState {
    fn push_event(&mut self, kind: &str, detail: Value) {
        let ts = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_secs())
            .unwrap_or(0);
        self.next_seq += 1;
        let seq = self.next_seq;
        if self.events.len() >= MAX_EVENTS {
            self.events.pop_front();
        }
        self.events.push_back(json!({
            "seq": seq,
            "ts": ts,
            "kind": kind,
            "detail": detail,
        }));
    }

    fn alloc_job_id(&mut self) -> u64 {
        self.next_job_id += 1;
        self.queue_depth += 1;
        self.next_job_id
    }
}

fn main() {
    let args = Args::parse();
    if let Err(err) = run(args) {
        eprintln!("onora_daemon error: {err}");
        std::process::exit(1);
    }
}

fn enqueue_job(
    state: &Arc<Mutex<DaemonState>>,
    job_tx: &mpsc::Sender<DaemonJob>,
    kind: JobKind,
    label: &str,
) -> Option<u64> {
    let job_id = {
        let mut s = state.lock().ok()?;
        match &kind {
            JobKind::Scan => {
                if s.pending_scan {
                    return Some(s.next_job_id);
                }
                s.pending_scan = true;
            }
            JobKind::Validate => {
                if s.pending_validate {
                    return Some(s.next_job_id);
                }
                s.pending_validate = true;
            }
            JobKind::BakeThumbnails { force } => {
                if s.pending_thumbs {
                    if *force {
                        s.pending_thumbs_force = true;
                    }
                    return Some(s.next_job_id);
                }
                s.pending_thumbs = true;
                s.pending_thumbs_force = *force;
            }
            JobKind::CookAssets => {
                if s.pending_cook {
                    return Some(s.next_job_id);
                }
                s.pending_cook = true;
            }
            JobKind::CookAsset { .. } => {}
            JobKind::Shutdown => {}
        }
        s.alloc_job_id()
    };
    if job_tx.send(DaemonJob { id: job_id, kind }).is_err() {
        if let Ok(mut s) = state.lock() {
            s.queue_depth = s.queue_depth.saturating_sub(1);
            if label == "scan" {
                s.pending_scan = false;
            } else if label == "validate" {
                s.pending_validate = false;
            } else if label == "bake_thumbs" {
                s.pending_thumbs = false;
                s.pending_thumbs_force = false;
            } else if label == "cook" {
                s.pending_cook = false;
            }
        }
        return None;
    }
    if let Ok(mut s) = state.lock() {
        let depth = s.queue_depth;
        s.push_event(
            "job_queued",
            json!({ "job_id": job_id, "job": label, "queue_depth": depth }),
        );
    }
    Some(job_id)
}

fn run(args: Args) -> Result<(), String> {
    let paths = XdgPaths::resolve().map_err(|e| e.message)?;
    paths.ensure_all().map_err(|e| e.message)?;

    let root = fs::canonicalize(&args.project).unwrap_or(args.project);
    let manifest = project::load_manifest(&root).map_err(|e| e.message)?;
    let socket_path = paths.daemon_socket(&root);

    if socket_path.exists() {
        if ipc::is_daemon_running(&paths, &root) {
            return Err(format!(
                "Daemon already running for '{}' at {}",
                manifest.name,
                socket_path.display()
            ));
        }
        let _ = fs::remove_file(&socket_path);
    }

    let listener = UnixListener::bind(&socket_path)
        .map_err(|e| format!("Failed to bind {}: {e}", socket_path.display()))?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        if let Ok(meta) = fs::metadata(&socket_path) {
            let mut perms = meta.permissions();
            perms.set_mode(0o600);
            let _ = fs::set_permissions(&socket_path, perms);
        }
    }
    listener
        .set_nonblocking(true)
        .map_err(|e| format!("Failed to set nonblocking socket: {e}"))?;

    let started_at = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0);

    let state = Arc::new(Mutex::new(DaemonState {
        project_root: root.clone(),
        socket_path: socket_path.clone(),
        started_at,
        next_seq: 0,
        next_job_id: 0,
        queue_depth: 0,
        pending_scan: false,
        pending_validate: false,
        pending_thumbs: false,
        pending_thumbs_force: false,
        pending_cook: false,
        active_job: None,
        completed_jobs: 0,
        events: VecDeque::with_capacity(MAX_EVENTS),
        running: AtomicBool::new(true),
    }));

    let (job_tx, job_rx) = mpsc::channel::<DaemonJob>();
    let worker_state = Arc::clone(&state);
    let worker_root = root.clone();
    let worker_paths = paths.clone();
    let worker_handle = thread::spawn(move || {
        while let Ok(job) = job_rx.recv() {
            let label = match &job.kind {
                JobKind::Scan => "scan",
                JobKind::Validate => "validate",
                JobKind::BakeThumbnails { .. } => "bake_thumbs",
                JobKind::CookAssets => "cook",
                JobKind::CookAsset { .. } => "cook_asset",
                JobKind::Shutdown => break,
            };
            let force_thumbs = if let Ok(mut s) = worker_state.lock() {
                s.queue_depth = s.queue_depth.saturating_sub(1);
                s.active_job = Some(format!("{label}#{}", job.id));
                let f = match &job.kind {
                    JobKind::Scan => {
                        s.pending_scan = false;
                        false
                    }
                    JobKind::Validate => {
                        s.pending_validate = false;
                        false
                    }
                    JobKind::BakeThumbnails { force } => {
                        let effective = *force || s.pending_thumbs_force;
                        s.pending_thumbs = false;
                        s.pending_thumbs_force = false;
                        effective
                    }
                    JobKind::CookAssets => {
                        s.pending_cook = false;
                        false
                    }
                    JobKind::CookAsset { .. } | JobKind::Shutdown => false,
                };
                s.push_event("job_started", json!({ "job_id": job.id, "job": label }));
                f
            } else {
                false
            };

            let detail = match job.kind {
                JobKind::Scan => match AssetRegistry::open(&worker_root).and_then(|r| r.scan_project(&worker_root)) {
                    Ok(report) => {
                        if let Ok(mut s) = worker_state.lock() {
                            s.push_event(
                                "scan_complete",
                                serde_json::to_value(&report).unwrap_or(Value::Null),
                            );
                        }
                        json!({
                            "job_id": job.id,
                            "job": "scan",
                            "ok": true,
                            "scanned_files": report.scanned_files,
                            "removed_stale": report.removed_stale,
                            "warnings": report.warnings,
                            "errors": report.errors,
                        })
                    }
                    Err(err) => json!({
                        "job_id": job.id,
                        "job": "scan",
                        "ok": false,
                        "error": err.message,
                    }),
                },
                JobKind::Validate => match AssetRegistry::open(&worker_root).and_then(|r| r.validate(&worker_root)) {
                    Ok(report) => {
                        if let Ok(mut s) = worker_state.lock() {
                            s.push_event(
                                "validation_result",
                                json!({
                                    "ok": report.ok,
                                    "errors": report.error_count,
                                    "warnings": report.warning_count,
                                }),
                            );
                        }
                        json!({
                            "job_id": job.id,
                            "job": "validate",
                            "ok": report.ok,
                            "errors": report.error_count,
                            "warnings": report.warning_count,
                        })
                    }
                    Err(err) => json!({
                        "job_id": job.id,
                        "job": "validate",
                        "ok": false,
                        "error": err.message,
                    }),
                },
                JobKind::BakeThumbnails { .. } => {
                    let settings = UserSettings::load(&worker_paths).unwrap_or_default();
                    match thumbnails::bake_project_thumbnails(&worker_root, &settings, force_thumbs) {
                        Ok(report) => json!({
                            "job_id": job.id,
                            "job": "bake_thumbs",
                            "ok": true,
                            "baked": report.baked,
                            "skipped": report.skipped,
                            "failed": report.failed,
                        }),
                        Err(err) => json!({
                            "job_id": job.id,
                            "job": "bake_thumbs",
                            "ok": false,
                            "error": err.message,
                        }),
                    }
                }
                JobKind::CookAssets => {
                    let settings = UserSettings::load(&worker_paths).unwrap_or_default();
                    match toolchain::find_cooker(&settings).path {
                        Some(bin) => {
                            let assets_dir = worker_root.join("assets");
                            let cache_dir = project::project_cache_dir(&worker_root).join("textures");
                            match Command::new(&bin)
                                .arg(&assets_dir)
                                .arg("--cache-dir")
                                .arg(&cache_dir)
                                .arg("--max-size")
                                .arg(settings.max_texture_size.to_string())
                                .arg("--prune-days")
                                .arg(settings.prune_days.to_string())
                                .output()
                            {
                                Ok(out) => json!({
                                    "job_id": job.id,
                                    "job": "cook",
                                    "ok": out.status.success(),
                                    "exit_code": out.status.code(),
                                }),
                                Err(err) => json!({
                                    "job_id": job.id,
                                    "job": "cook",
                                    "ok": false,
                                    "error": err.to_string(),
                                }),
                            }
                        }
                        None => json!({
                            "job_id": job.id,
                            "job": "cook",
                            "ok": false,
                            "error": "onora_cook binary not found",
                        }),
                    }
                }
                JobKind::CookAsset { target } => {
                    let settings = UserSettings::load(&worker_paths).unwrap_or_default();
                    let src = worker_root.join(&target);
                    if !src.exists() {
                        json!({
                            "job_id": job.id,
                            "job": "cook_asset",
                            "target": target,
                            "ok": false,
                            "error": format!("asset not found: {target}"),
                        })
                    } else {
                        match toolchain::find_cooker(&settings).path {
                            Some(bin) => {
                                let cache_dir = project::project_cache_dir(&worker_root).join("textures");
                                match Command::new(&bin)
                                    .arg(&src)
                                    .arg("--cache-dir")
                                    .arg(&cache_dir)
                                    .arg("--max-size")
                                    .arg(settings.max_texture_size.to_string())
                                    .arg("--prune-days")
                                    .arg(settings.prune_days.to_string())
                                    .output()
                                {
                                    Ok(out) => json!({
                                        "job_id": job.id,
                                        "job": "cook_asset",
                                        "target": target,
                                        "ok": out.status.success(),
                                        "exit_code": out.status.code(),
                                    }),
                                    Err(err) => json!({
                                        "job_id": job.id,
                                        "job": "cook_asset",
                                        "target": target,
                                        "ok": false,
                                        "error": err.to_string(),
                                    }),
                                }
                            }
                            None => json!({
                                "job_id": job.id,
                                "job": "cook_asset",
                                "target": target,
                                "ok": false,
                                "error": "onora_cook binary not found",
                            }),
                        }
                    }
                }
                JobKind::Shutdown => break,
            };

            if let Ok(mut s) = worker_state.lock() {
                s.active_job = None;
                s.completed_jobs += 1;
                s.push_event("job_finished", detail);
            }
        }
    });

    let registry = AssetRegistry::open(&root).map_err(|e| e.message)?;
    let initial = registry.scan_project(&root).map_err(|e| e.message)?;
    if let Ok(mut s) = state.lock() {
        s.push_event(
            "scan_complete",
            serde_json::to_value(&initial).unwrap_or(Value::Null),
        );
    }
    let _ = enqueue_job(&state, &job_tx, JobKind::BakeThumbnails { force: false }, "bake_thumbs");

    let assets_dir = project::project_assets_dir(&root, &manifest);
    let (tx, rx) = mpsc::channel::<notify::Result<Event>>();
    let mut watcher: RecommendedWatcher = notify::recommended_watcher(tx)
        .map_err(|e| format!("Failed to start filesystem watcher: {e}"))?;
    if assets_dir.exists() {
        watcher
            .watch(&assets_dir, RecursiveMode::Recursive)
            .map_err(|e| format!("Failed to watch {}: {e}", assets_dir.display()))?;
    }

    let watcher_state = Arc::clone(&state);
    let watcher_root = root.clone();
    let watcher_job_tx = job_tx.clone();
    let watcher_handle = thread::spawn(move || {
        let _keep_watcher = watcher;
        let Ok(wreg) = AssetRegistry::open(&watcher_root) else {
            return;
        };
        let mut pending: Vec<String> = Vec::new();
        let mut last_change = std::time::Instant::now();
        while watcher_state
            .lock()
            .map(|s| s.running.load(Ordering::Relaxed))
            .unwrap_or(false)
        {
            match rx.recv_timeout(Duration::from_millis(120)) {
                Ok(Ok(event)) => {
                    if !matches!(
                        event.kind,
                        EventKind::Create(_) | EventKind::Modify(_) | EventKind::Remove(_)
                    ) {
                        continue;
                    }
                    for p in event.paths {
                        let is_relevant = (matches!(event.kind, EventKind::Remove(_)) || !p.is_dir())
                            && p.extension().and_then(|e| e.to_str()) != Some("meta")
                            && p.extension().and_then(|e| e.to_str()) != Some("tmp");
                        if !is_relevant {
                            continue;
                        }
                        let rel = p
                            .strip_prefix(&watcher_root)
                            .unwrap_or(&p)
                            .display()
                            .to_string();
                        if !pending.contains(&rel) {
                            pending.push(rel);
                        }
                        last_change = std::time::Instant::now();
                    }
                }
                Ok(Err(err)) => {
                    if let Ok(mut s) = watcher_state.lock() {
                        s.push_event("watcher_error", json!({ "message": err.to_string() }));
                    }
                }
                Err(mpsc::RecvTimeoutError::Timeout) => {}
                Err(mpsc::RecvTimeoutError::Disconnected) => break,
            }

            if !pending.is_empty() && last_change.elapsed() >= Duration::from_millis(150) {
                let batch = std::mem::take(&mut pending);
                if let Ok(report) = wreg.update_paths(&watcher_root, &batch) {
                    if let Ok(mut s) = watcher_state.lock() {
                        s.push_event(
                            "asset_updated",
                            json!({
                                "paths": batch,
                                "updated": report.scanned_files,
                                "removed": report.removed_stale,
                                "warnings": report.warnings,
                                "errors": report.errors,
                            }),
                        );
                    }
                    if report.scanned_files > 0 {
                        let _ = enqueue_job(
                            &watcher_state,
                            &watcher_job_tx,
                            JobKind::BakeThumbnails { force: false },
                            "bake_thumbs",
                        );
                    }
                }
            }
        }
    });

    loop {
        let keep_running = state
            .lock()
            .map(|s| s.running.load(Ordering::Relaxed))
            .unwrap_or(false);
        if !keep_running {
            break;
        }
        match listener.accept() {
            Ok((stream, _)) => {
                handle_client(stream, &state, &registry, &root, &job_tx);
            }
            Err(err) if err.kind() == std::io::ErrorKind::WouldBlock => {
                thread::sleep(Duration::from_millis(40));
            }
            Err(_) => {
                thread::sleep(Duration::from_millis(40));
            }
        }
    }

    let _ = job_tx.send(DaemonJob {
        id: 0,
        kind: JobKind::Shutdown,
    });
    let _ = watcher_handle.join();
    let _ = worker_handle.join();
    let _ = fs::remove_file(&socket_path);
    Ok(())
}

fn handle_client(
    mut stream: UnixStream,
    state: &Arc<Mutex<DaemonState>>,
    registry: &AssetRegistry,
    root: &PathBuf,
    job_tx: &mpsc::Sender<DaemonJob>,
) {
    let Ok(cloned) = stream.try_clone() else {
        return;
    };
    let mut reader = BufReader::new(cloned);
    let mut line = String::new();
    if reader.read_line(&mut line).is_err() || line.trim().is_empty() {
        return;
    }

    let req: IpcRequest = match serde_json::from_str(&line) {
        Ok(r) => r,
        Err(e) => {
            write_response(
                &mut stream,
                &IpcResponse {
                    ok: false,
                    data: Value::Null,
                    error: Some(format!("invalid request JSON: {e}")),
                },
            );
            return;
        }
    };

    let response = dispatch(req, state, registry, root, job_tx);
    write_response(&mut stream, &response);
}

fn dispatch(
    req: IpcRequest,
    state: &Arc<Mutex<DaemonState>>,
    registry: &AssetRegistry,
    root: &PathBuf,
    job_tx: &mpsc::Sender<DaemonJob>,
) -> IpcResponse {
    match req.cmd.as_str() {
        "ping" => IpcResponse {
            ok: true,
            data: json!({ "pong": true }),
            error: None,
        },
        "status" => match state.lock() {
            Ok(s) => IpcResponse {
                ok: true,
                data: json!({
                    "running": true,
                    "pid": std::process::id(),
                    "project_root": s.project_root.display().to_string(),
                    "socket": s.socket_path.display().to_string(),
                    "started_at": s.started_at,
                    "event_count": s.events.len(),
                    "latest_seq": s.next_seq,
                    "queue": {
                        "depth": s.queue_depth,
                        "active": s.active_job,
                        "completed": s.completed_jobs,
                    },
                }),
                error: None,
            },
            Err(e) => err_resp(e.to_string()),
        },
        "library_roots" => {
            let paths = match XdgPaths::resolve() {
                Ok(p) => p,
                Err(e) => return err_resp(e.message),
            };
            let settings = UserSettings::load(&paths).unwrap_or_default();
            let roots: Vec<String> = asset_library::effective_library_roots(&paths, &settings)
                .iter()
                .map(|p| p.display().to_string())
                .collect();
            ok_json(json!({ "roots": roots, "configured": settings.library_dirs }))
        }
        "library_add_root" => {
            let Some(raw) = req.args.get("path").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'path'");
            };
            let path = PathBuf::from(raw);
            if !path.is_dir() {
                return err_resp(format!("not a directory: {raw}"));
            }
            let paths = match XdgPaths::resolve() {
                Ok(p) => p,
                Err(e) => return err_resp(e.message),
            };
            let canonical = fs::canonicalize(&path).unwrap_or(path);
            let entry = canonical.display().to_string();
            let mut settings = UserSettings::load(&paths).unwrap_or_default();
            if !settings.library_dirs.iter().any(|p| p == &entry) {
                settings.library_dirs.push(entry.clone());
                if let Err(e) = settings.save(&paths) {
                    return err_resp(e.message);
                }
            }
            ok_json(json!({ "roots": settings.library_dirs }))
        }
        "library_remove_root" => {
            let Some(raw) = req.args.get("path").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'path'");
            };
            let paths = match XdgPaths::resolve() {
                Ok(p) => p,
                Err(e) => return err_resp(e.message),
            };
            let mut settings = UserSettings::load(&paths).unwrap_or_default();
            settings.library_dirs.retain(|p| p != raw);
            if let Err(e) = settings.save(&paths) {
                return err_resp(e.message);
            }
            ok_json(json!({ "roots": settings.library_dirs }))
        }
        "library_list" => {
            let paths = match XdgPaths::resolve() {
                Ok(p) => p,
                Err(e) => return err_resp(e.message),
            };
            let settings = UserSettings::load(&paths).unwrap_or_default();
            let filter = LibraryFilter {
                query: req.args.get("query").and_then(|v| v.as_str()).map(|s| s.to_string()),
                asset_type: req.args.get("type").and_then(|v| v.as_str()).map(|s| s.to_string()),
                root: req.args.get("root").and_then(|v| v.as_str()).map(|s| s.to_string()),
            };
            match asset_library::scan_library_assets(&paths, &settings) {
                Ok(assets) => ok_json(json!({ "assets": asset_library::filter_library_assets(assets, &filter) })),
                Err(e) => err_resp(e.message),
            }
        }
        "library_import" => {
            let Some(target) = req.args.get("target").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'target'");
            };
            let paths = match XdgPaths::resolve() {
                Ok(p) => p,
                Err(e) => return err_resp(e.message),
            };
            let settings = UserSettings::load(&paths).unwrap_or_default();
            let assets = match asset_library::scan_library_assets(&paths, &settings) {
                Ok(a) => a,
                Err(e) => return err_resp(e.message),
            };
            let target_path = PathBuf::from(target);
            let chosen = if target_path.is_file() {
                assets.into_iter().find(|a| PathBuf::from(&a.path) == target_path)
            } else {
                asset_library::filter_library_assets(
                    assets,
                    &LibraryFilter { query: Some(target.to_string()), asset_type: None, root: None },
                )
                .into_iter()
                .next()
            };
            let Some(chosen) = chosen else {
                return err_resp(format!("library asset not found: {target}"));
            };
            let options = LibraryImportOptions {
                name: req.args.get("name").and_then(|v| v.as_str()).map(|s| s.to_string()),
                collection: req.args.get("collection").and_then(|v| v.as_str()).map(|s| s.to_string()),
                tags: req
                    .args
                    .get("tags")
                    .and_then(|v| v.as_array())
                    .map(|arr| arr.iter().filter_map(|v| v.as_str().map(|s| s.to_string())).collect())
                    .unwrap_or_default(),
            };
            match asset_library::import_asset(root, &chosen, &options) {
                Ok(report) => {
                    if let Ok(mut s) = state.lock() {
                        s.push_event(
                            "asset_imported",
                            json!({ "path": report.destination, "source": report.source }),
                        );
                    }
                    ok_json(json!({ "import": report }))
                }
                Err(e) => err_resp(e.message),
            }
        }
        "scan" => match enqueue_job(state, job_tx, JobKind::Scan, "scan") {
            Some(job_id) => {
                let _ = enqueue_job(state, job_tx, JobKind::BakeThumbnails { force: false }, "bake_thumbs");
                ok_json(json!({ "queued": true, "job_id": job_id }))
            }
            None => err_resp("failed to enqueue scan job"),
        },
        "bake_thumbs" => {
            let force = req
                .args
                .get("force")
                .and_then(|v| v.as_bool())
                .unwrap_or(false);
            match enqueue_job(state, job_tx, JobKind::BakeThumbnails { force }, "bake_thumbs") {
                Some(job_id) => ok_json(json!({ "queued": true, "job_id": job_id })),
                None => err_resp("failed to enqueue thumbnail job"),
            }
        }
        "cook" => match enqueue_job(state, job_tx, JobKind::CookAssets, "cook") {
            Some(job_id) => ok_json(json!({ "queued": true, "job_id": job_id })),
            None => err_resp("failed to enqueue cook job"),
        },
        "cook_asset" => {
            let Some(target) = req.args.get("target").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'target'");
            };
            match enqueue_job(
                state,
                job_tx,
                JobKind::CookAsset { target: target.to_string() },
                "cook_asset",
            ) {
                Some(job_id) => ok_json(json!({ "queued": true, "job_id": job_id, "target": target })),
                None => err_resp("failed to enqueue cook_asset job"),
            }
        }
        "move" => {
            let Some(src_rel) = req.args.get("src").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'src'");
            };
            let Some(dst_rel) = req.args.get("dst").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'dst'");
            };
            let src_path = root.join(src_rel);
            let dst_path = root.join(dst_rel);
            if !src_path.exists() {
                return err_resp(format!("source does not exist: {src_rel}"));
            }
            if dst_path.exists() {
                return err_resp(format!("destination already exists: {dst_rel}"));
            }
            if let Some(parent) = dst_path.parent() {
                if let Err(e) = fs::create_dir_all(parent) {
                    return err_resp(format!("failed to create destination dir: {e}"));
                }
            }
            if let Err(e) = fs::rename(&src_path, &dst_path) {
                return err_resp(format!("failed to move asset: {e}"));
            }
            let src_meta = onora_core::assets::meta_path_for(&src_path);
            let dst_meta = onora_core::assets::meta_path_for(&dst_path);
            if src_meta.exists() {
                let _ = fs::rename(&src_meta, &dst_meta);
            }
            let changed = vec![src_rel.to_string(), dst_rel.to_string()];
            match registry.update_paths(root, &changed) {
                Ok(report) => {
                    if let Ok(mut s) = state.lock() {
                        s.push_event(
                            "asset_updated",
                            json!({
                                "paths": changed,
                                "updated": report.scanned_files,
                                "removed": report.removed_stale,
                                "warnings": report.warnings,
                                "errors": report.errors,
                            }),
                        );
                    }
                    ok_json(json!({ "moved": true, "src": src_rel, "dst": dst_rel }))
                }
                Err(e) => err_resp(e.message),
            }
        }
        "validate" => match enqueue_job(state, job_tx, JobKind::Validate, "validate") {
            Some(job_id) => ok_json(json!({ "queued": true, "job_id": job_id })),
            None => err_resp("failed to enqueue validate job"),
        },
        "list" => match registry.list() {
            Ok(list) => ok_json(list),
            Err(e) => err_resp(e.message),
        },
        "find" => {
            let query = req
                .args
                .get("query")
                .and_then(|v| v.as_str())
                .unwrap_or("");
            match registry.find(query) {
                Ok(list) => ok_json(list),
                Err(e) => err_resp(e.message),
            }
        }
        "info" => {
            let Some(target) = req.args.get("target").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'target'");
            };
            match registry.info(target) {
                Ok(record) => ok_json(record),
                Err(e) => err_resp(e.message),
            }
        }
        "sort" => {
            let Some(target) = req.args.get("target").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'target'");
            };
            let Some(collection) = req.args.get("collection").and_then(|v| v.as_str()) else {
                return err_resp("missing required arg 'collection'");
            };
            let tags: Vec<String> = req
                .args
                .get("tags")
                .and_then(|v| v.as_array())
                .map(|arr| {
                    arr.iter()
                        .filter_map(|x| x.as_str().map(String::from))
                        .collect()
                })
                .unwrap_or_default();
            match registry.sort_asset(root, target, collection, &tags) {
                Ok(record) => ok_json(record),
                Err(e) => err_resp(e.message),
            }
        }
        "events" => match state.lock() {
            Ok(s) => {
                let since = req
                    .args
                    .get("since")
                    .and_then(|v| v.as_u64());
                let filtered: Vec<Value> = match since {
                    Some(cutoff) => s
                        .events
                        .iter()
                        .filter(|ev| ev.get("seq").and_then(|v| v.as_u64()).unwrap_or(0) > cutoff)
                        .cloned()
                        .collect(),
                    None => s.events.iter().cloned().collect(),
                };
                IpcResponse {
                    ok: true,
                    data: json!({
                        "latest_seq": s.next_seq,
                        "events": filtered,
                    }),
                    error: None,
                }
            }
            Err(e) => err_resp(e.to_string()),
        },
        "stop" => {
            if let Ok(mut s) = state.lock() {
                s.push_event("shutdown", Value::Null);
                s.running.store(false, Ordering::Relaxed);
            }
            IpcResponse {
                ok: true,
                data: json!({ "stopping": true }),
                error: None,
            }
        }
        other => err_resp(format!("unknown daemon command '{other}'")),
    }
}

fn ok_json<T: serde::Serialize>(val: T) -> IpcResponse {
    match serde_json::to_value(val) {
        Ok(data) => IpcResponse {
            ok: true,
            data,
            error: None,
        },
        Err(e) => err_resp(format!("serialize error: {e}")),
    }
}

fn err_resp(msg: impl Into<String>) -> IpcResponse {
    IpcResponse {
        ok: false,
        data: Value::Null,
        error: Some(msg.into()),
    }
}

fn write_response(stream: &mut UnixStream, resp: &IpcResponse) {
    if let Ok(text) = serde_json::to_string(resp) {
        let _ = stream.write_all(format!("{text}\n").as_bytes());
        let _ = stream.flush();
    }
}
