mod cli;
mod format;
mod tui;

use clap::Parser;
use cli::{
    AssetsAction, CacheAction, Cli, Command, CookArgs, DaemonAction, EngineAction, FabAction,
    LibraryAction, ProjectsAction, SettingsAction,
};
use onora_core::assets::AssetType;
use onora_core::doctor::{self, CheckStatus};
use onora_core::errors::OnoraError;
use onora_core::install::{self, InstallOptions};
use onora_core::ipc::{self, IpcRequest};
use onora_core::library::{self, LibraryFilter, LibraryImportOptions};
use onora_core::registry::AssetRegistry;
use onora_core::{cache, project, settings::UserSettings, toolchain, Result, TemplateKind, XdgPaths};
use serde::Serialize;
use serde_json::{json, Value};
use std::io::IsTerminal;
use std::path::PathBuf;
use std::process::{Command as ProcessCommand, Stdio};
use std::str::FromStr;
use std::thread;
use std::time::Duration;

fn main() {
    let cli = Cli::parse();
    let json_mode = cli.json;

    if let Err(err) = run(cli) {
        if json_mode {
            let payload = json!({
                "ok": false,
                "error": err.to_payload(),
            });
            println!(
                "{}",
                serde_json::to_string_pretty(&payload).expect("serialize error payload")
            );
        } else {
            eprintln!("error [{}]: {}", err.code, err.message);
            if let Some(path) = &err.path {
                eprintln!("  path: {}", path.display());
            }
            if let Some(key) = &err.key {
                eprintln!("  key: {key}");
            }
            if let Some(hint) = &err.hint {
                eprintln!("  hint: {hint}");
            }
        }
        std::process::exit(err.exit_code);
    }
}

fn emit_json<T: Serialize>(value: &T) -> Result<()> {
    let out = serde_json::to_string_pretty(value).map_err(|e| {
        OnoraError::new("serialize_error", format!("Failed to serialize JSON output: {e}"))
    })?;
    println!("{out}");
    Ok(())
}

fn run(cli: Cli) -> Result<()> {
    let paths = XdgPaths::resolve()?;
    let json_mode = cli.json;

    let Some(command) = cli.command else {
        if json_mode {
            let settings = UserSettings::load(&paths)?;
            let projects = project::list_projects(&paths)?;
            return emit_json(&json!({
                "ok": true,
                "engine_version": onora_core::ENGINE_VERSION,
                "paths": paths,
                "active_project": settings.active_project,
                "projects": projects,
            }));
        }
        if !std::io::stdout().is_terminal() || !std::io::stdin().is_terminal() {
            return Err(OnoraError::new(
                "not_a_tty",
                "Cannot open the interactive TUI because stdin/stdout is not a terminal.",
            )
            .with_hint("Pass a subcommand or '--json' for non-interactive usage."));
        }
        return tui::run_dashboard(&paths);
    };

    match command {
        Command::New {
            name,
            template,
            path,
        } => {
            let kind = TemplateKind::from_str(&template)?;
            let created = project::create_project(&paths, &name, kind, &path)?;
            if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "project": created,
                }))?;
            } else {
                println!(
                    "Created project '{}' ({}) at {}",
                    created.manifest.name, created.manifest.template, created.root
                );
                for f in &created.created_files {
                    println!("  + {f}");
                }
            }
        }

        Command::Open {
            project: target,
            editor,
            shell,
            folder,
        } => {
            let root = project::resolve_project_root(&paths, Some(&target))?;
            let manifest = project::mark_opened(&paths, &root)?;
            let settings = UserSettings::load(&paths)?;

            let launched = if editor {
                let tool = toolchain::find_editor(&settings);
                let bin = tool.path.ok_or_else(|| {
                    OnoraError::new("missing_binary", "onora_editor binary was not found.")
                        .with_hint("Build onora_editor or set 'editor_binary' via 'onora settings set editor_binary <path>'.")
                })?;
                let sock = paths.daemon_socket(&root);
                if !ipc::is_daemon_running(&paths, &root)
                    && let Some(daemon_bin) = toolchain::find_daemon().path
                {
                    let _ = ProcessCommand::new(&daemon_bin)
                        .arg("--project")
                        .arg(&root)
                        .stdin(Stdio::null())
                        .stdout(Stdio::null())
                        .stderr(Stdio::null())
                        .spawn();
                    for _ in 0..30 {
                        if ipc::is_daemon_running(&paths, &root) {
                            break;
                        }
                        thread::sleep(Duration::from_millis(50));
                    }
                }
                let mut cmd = ProcessCommand::new(&bin);
                cmd.current_dir(&root)
                    .env("ONORA_PROJECT", &root)
                    .env("ONORA_DAEMON_SOCKET", &sock);
                cmd.spawn().map_err(|e| OnoraError::io(&bin, e))?;
                Some(format!("editor:{}", bin.display()))
            } else if shell {
                let sh = std::env::var("SHELL").unwrap_or_else(|_| "/bin/sh".to_string());
                let status = ProcessCommand::new(&sh)
                    .current_dir(&root)
                    .env("ONORA_PROJECT", &root)
                    .status()
                    .map_err(|e| OnoraError::io(&PathBuf::from(&sh), e))?;
                if !status.success() {
                    return Err(OnoraError::new("shell_failed", "Project shell exited with error.")
                        .with_exit_code(status.code().unwrap_or(1)));
                }
                Some(format!("shell:{sh}"))
            } else if folder {
                let opener = "xdg-open";
                ProcessCommand::new(opener)
                    .arg(&root)
                    .spawn()
                    .map_err(|e| OnoraError::io(&PathBuf::from(opener), e))?;
                Some(format!("folder:{opener}"))
            } else {
                None
            };

            if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "project": manifest,
                    "root": root.display().to_string(),
                    "launched": launched,
                }))?;
            } else {
                println!("Active project: {} ({})", manifest.name, root.display());
                if let Some(l) = launched {
                    println!("  launched: {l}");
                }
            }
        }

        Command::Projects { action } => handle_projects(&paths, action, json_mode)?,
        Command::Doctor { project: target, fix } => {
            let settings = UserSettings::load(&paths)?;
            let project_root = match target {
                Some(ref t) => Some(project::resolve_project_root(&paths, Some(t))?),
                None => project::resolve_project_root(&paths, None).ok(),
            };
            let report = doctor::run(&paths, &settings, project_root.as_deref(), fix)?;
            if json_mode {
                emit_json(&report)?;
            } else {
                for check in &report.checks {
                    let tag = match check.status {
                        CheckStatus::Ok => "OK",
                        CheckStatus::Warn => "WARN",
                        CheckStatus::Error => "ERR",
                    };
                    let suffix = if check.fixed { " [fixed]" } else { "" };
                    println!("[{tag:4}] {}: {}{suffix}", check.id, check.message);
                    if let Some(p) = &check.path {
                        println!("       path: {p}");
                    }
                    if let Some(h) = &check.hint {
                        println!("       hint: {h}");
                    }
                }
                println!(
                    "Summary: {} ok, {} warn, {} error, {} fixed",
                    report.summary.ok,
                    report.summary.warn,
                    report.summary.error,
                    report.summary.fixed
                );
            }
            if !report.ok {
                std::process::exit(1);
            }
        }

        Command::Settings { action } => handle_settings(&paths, action, json_mode)?,
        Command::Engine { action } => handle_engine(&paths, action, json_mode)?,
        Command::Cache { action } => handle_cache(&paths, action, json_mode)?,
        Command::Cook(args) => handle_cook(&paths, args, json_mode)?,
        Command::Run {
            project: target,
            scene,
            now,
        } => {
            handle_run(&paths, target.as_deref(), scene.as_deref(), now, json_mode)?;
        }

        Command::Daemon { action } => handle_daemon(&paths, action, json_mode)?,
        Command::Library { action } => handle_library(&paths, action, json_mode)?,
        Command::Assets { action } => handle_assets(&paths, action, json_mode)?,
        Command::Fab { action } => handle_fab(&paths, action, json_mode)?,
    }

    Ok(())
}

fn handle_projects(paths: &XdgPaths, action: ProjectsAction, json_mode: bool) -> Result<()> {
    match action {
        ProjectsAction::List => {
            let list = project::list_projects(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "projects": list }))?;
            } else if list.is_empty() {
                println!("No projects registered yet. Run 'onora new <name>' to create one.");
            } else {
                for p in &list {
                    let archived = if p.archived { " [archived]" } else { "" };
                    println!(
                        "{} [{}]{archived}  scenes={} assets={} source={} cache={}",
                        p.name,
                        p.health,
                        p.scene_count,
                        p.asset_count,
                        format::format_bytes(p.source_bytes),
                        format::format_bytes(p.cache_bytes),
                    );
                    println!("  {}", p.path);
                }
            }
        }
        ProjectsAction::Info { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let info = project::project_info(paths, &root)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "project": info }))?;
            } else {
                println!("{} ({})", info.manifest.name, info.manifest.id);
                println!("  root:     {}", info.root);
                println!("  template: {}", info.manifest.template);
                println!("  engine:   {}", info.manifest.engine_version);
                println!("  health:   {}", info.health);
                println!("  scenes:   {}", info.scene_count);
                println!("  assets:   {}", info.asset_count);
                println!("  source:   {}", format::format_bytes(info.source_bytes));
                println!("  cache:    {}", format::format_bytes(info.cache_bytes));
                println!("  thumbs:   {}", format::format_bytes(info.thumbnails_bytes));
                println!("  socket:   {}", info.daemon_socket);
                for issue in &info.issues {
                    println!("  issue:    {issue}");
                }
            }
        }
        ProjectsAction::Duplicate {
            project: target,
            new_name,
        } => {
            let src = project::resolve_project_root(paths, Some(&target))?;
            let created = project::duplicate_project(paths, &src, &new_name)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "project": created }))?;
            } else {
                println!("Duplicated project to '{}' at {}", created.manifest.name, created.root);
            }
        }
        ProjectsAction::Archive { project: target } => {
            let entry = project::archive_project(paths, &target)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "project": entry }))?;
            } else {
                println!("Archived project '{}' ({})", entry.name, entry.path);
            }
        }
        ProjectsAction::Remove { project: target } => {
            let entry = project::remove_project(paths, &target)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "project": entry }))?;
            } else {
                println!("Removed project '{}' from the project list (files kept)", entry.name);
            }
        }
        ProjectsAction::Repair { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let report = project::repair_project(paths, &root)?;
            if json_mode {
                emit_json(&report)?;
            } else {
                println!("Repaired project at {}", report.root);
                for act in &report.actions {
                    println!("  - {act}");
                }
            }
        }
    }
    Ok(())
}

fn handle_settings(paths: &XdgPaths, action: SettingsAction, json_mode: bool) -> Result<()> {
    match action {
        SettingsAction::List => {
            let settings = UserSettings::load(paths)?;
            if json_mode {
                emit_json(&settings)?;
            } else {
                let pretty = serde_json::to_string_pretty(&settings).unwrap_or_default();
                println!("{pretty}");
            }
        }
        SettingsAction::Get { key } => {
            let settings = UserSettings::load(paths)?;
            let value = settings.get(&key)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "key": key, "value": value }))?;
            } else {
                match value {
                    serde_json::Value::String(s) => println!("{s}"),
                    other => println!("{other}"),
                }
            }
        }
        SettingsAction::Set { key, value } => {
            let mut settings = UserSettings::load(paths)?;
            let stored = settings.set(&key, &value)?;
            settings.save(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "key": key, "value": stored }))?;
            } else {
                println!("{key} = {stored}");
            }
        }
    }
    Ok(())
}

fn handle_engine(paths: &XdgPaths, action: EngineAction, json_mode: bool) -> Result<()> {
    let mut settings = UserSettings::load(paths)?;
    match action {
        EngineAction::List => {
            let editor = toolchain::find_editor(&settings);
            let cooker = toolchain::find_cooker(&settings);
            let baker = toolchain::find_physics_baker();
            if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "active": settings.engine_version,
                    "versions": [onora_core::ENGINE_VERSION],
                    "tools": {
                        "onora_editor": editor,
                        "onora_cook": cooker,
                        "gltf_physics_bake": baker,
                    }
                }))?;
            } else {
                println!("Active engine version: {}", settings.engine_version);
                for tool in [editor, cooker, baker] {
                    match tool.path {
                        Some(p) => println!("  {}: {}", tool.name, p.display()),
                        None => println!("  {}: not found", tool.name),
                    }
                }
            }
        }
        EngineAction::Use { version } => {
            settings.set("engine_version", &version)?;
            settings.save(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "engine_version": version }))?;
            } else {
                println!("Engine version set to {version}");
            }
        }
    }
    Ok(())
}

fn handle_cache(paths: &XdgPaths, action: CacheAction, json_mode: bool) -> Result<()> {
    match action {
        CacheAction::Info { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let info = cache::info(&root);
            if json_mode {
                emit_json(&info)?;
            } else {
                println!("Cache: {}", info.cache_dir);
                println!(
                    "  derived:    {} ({} files)",
                    format::format_bytes(info.cache_bytes),
                    info.cache_files
                );
                println!(
                    "  thumbnails: {} ({} files)",
                    format::format_bytes(info.thumbnails_bytes),
                    info.thumbnails_files
                );
            }
        }
        CacheAction::Verify { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let report = cache::verify(&root);
            if json_mode {
                emit_json(&report)?;
            } else if report.ok {
                println!("Cache OK ({} files checked)", report.files_checked);
            } else {
                println!(
                    "Cache issues found: {} empty file(s)",
                    report.empty_files.len()
                );
                for f in &report.empty_files {
                    println!("  - {f}");
                }
            }
            if !report.ok {
                std::process::exit(1);
            }
        }
        CacheAction::Gc {
            project: target,
            max_age_days,
            dry_run,
        } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let report = cache::gc(&root, max_age_days, dry_run)?;
            if json_mode {
                emit_json(&report)?;
            } else {
                let prefix = if dry_run { "Would remove" } else { "Removed" };
                println!(
                    "{prefix} {} file(s), reclaiming {}",
                    report.removed_files,
                    format::format_bytes(report.reclaimed_bytes)
                );
            }
        }
    }
    Ok(())
}

fn handle_cook(paths: &XdgPaths, args: CookArgs, json_mode: bool) -> Result<()> {
    let root = project::resolve_project_root(paths, args.project.as_deref())?;
    let manifest = project::load_manifest(&root)?;
    let settings = UserSettings::load(paths)?;
    let cooker = toolchain::find_cooker(&settings);
    let bin = cooker.path.ok_or_else(|| {
        OnoraError::new("missing_binary", "onora_cook binary was not found.")
            .with_hint("Build onora_cook with cmake/ninja or run 'onora settings set cooker_binary <path>'.")
    })?;

    let assets_dir = project::project_assets_dir(&root, &manifest);
    let cache_dir = project::project_cache_dir(&root).join("textures");
    let max_size = args.max_size.unwrap_or(settings.max_texture_size);
    let prune_days = args.prune_days.unwrap_or(settings.prune_days);

    let input_path = if let Some(scene) = &args.scene {
        let candidate = assets_dir.join(scene);
        if candidate.exists() {
            candidate
        } else {
            assets_dir.join("scenes").join(scene)
        }
    } else {
        assets_dir
    };

    let mut cmd = ProcessCommand::new(&bin);
    cmd.arg(&input_path)
        .arg("--cache-dir")
        .arg(&cache_dir)
        .arg("--max-size")
        .arg(max_size.to_string())
        .arg("--prune-days")
        .arg(prune_days.to_string());
    if args.verbose {
        cmd.arg("--verbose");
    }

    let output = cmd.output().map_err(|e| OnoraError::io(&bin, e))?;
    let exit_code = output.status.code().unwrap_or(1);

    if json_mode {
        emit_json(&json!({
            "ok": output.status.success(),
            "exit_code": exit_code,
            "cooker": bin.display().to_string(),
            "input": input_path.display().to_string(),
            "cache_dir": cache_dir.display().to_string(),
            "stdout": String::from_utf8_lossy(&output.stdout),
            "stderr": String::from_utf8_lossy(&output.stderr),
        }))?;
    } else {
        print!("{}", String::from_utf8_lossy(&output.stdout));
        eprint!("{}", String::from_utf8_lossy(&output.stderr));
    }

    if !output.status.success() {
        return Err(OnoraError::new(
            "cook_failed",
            format!("onora_cook exited with status {exit_code}"),
        )
        .with_path(input_path)
        .with_exit_code(exit_code));
    }
    Ok(())
}

fn handle_daemon(paths: &XdgPaths, action: DaemonAction, json_mode: bool) -> Result<()> {
    match action {
        DaemonAction::Status { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let sock = paths.daemon_socket(&root);
            if ipc::is_daemon_running(paths, &root) {
                let resp = ipc::send_request(
                    &sock,
                    &IpcRequest {
                        cmd: "status".to_string(),
                        args: Value::Null,
                    },
                )?;
                if json_mode {
                    emit_json(&json!({ "ok": resp.ok, "status": resp.data }))?;
                } else {
                    println!("Daemon running for {} ({})", root.display(), sock.display());
                    if let Some(pid) = resp.data.get("pid") {
                        println!("  pid: {pid}");
                    }
                    if let Some(ev) = resp.data.get("event_count") {
                        println!("  events: {ev}");
                    }
                }
            } else if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "status": {
                        "running": false,
                        "project_root": root.display().to_string(),
                        "socket": sock.display().to_string(),
                    }
                }))?;
            } else {
                println!("Daemon is stopped for {} ({})", root.display(), sock.display());
            }
        }
        DaemonAction::Start { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let sock = paths.daemon_socket(&root);
            if ipc::is_daemon_running(paths, &root) {
                if json_mode {
                    emit_json(&json!({
                        "ok": true,
                        "already_running": true,
                        "socket": sock.display().to_string(),
                    }))?;
                } else {
                    println!("Daemon already running at {}", sock.display());
                }
                return Ok(());
            }
            let tool = toolchain::find_daemon();
            let bin = tool.path.ok_or_else(|| {
                OnoraError::new("missing_binary", "onora_daemon binary was not found.")
                    .with_hint("Build onora_daemon with 'cargo build --bin onora_daemon'.")
            })?;
            ProcessCommand::new(&bin)
                .arg("--project")
                .arg(&root)
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .map_err(|e| OnoraError::io(&bin, e))?;

            let mut ready = false;
            for _ in 0..50 {
                if ipc::is_daemon_running(paths, &root) {
                    ready = true;
                    break;
                }
                thread::sleep(Duration::from_millis(50));
            }
            if !ready {
                return Err(OnoraError::new(
                    "daemon_start_timeout",
                    format!("onora_daemon did not respond at {}", sock.display()),
                )
                .with_path(sock));
            }
            if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "running": true,
                    "project_root": root.display().to_string(),
                    "socket": sock.display().to_string(),
                }))?;
            } else {
                println!("Started daemon for {} at {}", root.display(), sock.display());
            }
        }
        DaemonAction::Stop { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let sock = paths.daemon_socket(&root);
            if !ipc::is_daemon_running(paths, &root) {
                if json_mode {
                    emit_json(&json!({ "ok": true, "was_running": false }))?;
                } else {
                    println!("Daemon is not running for {}", root.display());
                }
                return Ok(());
            }
            let resp = ipc::send_request(
                &sock,
                &IpcRequest {
                    cmd: "stop".to_string(),
                    args: Value::Null,
                },
            )?;
            if json_mode {
                emit_json(&json!({ "ok": resp.ok, "stopped": true }))?;
            } else {
                println!("Stopped daemon for {}", root.display());
            }
        }
        DaemonAction::Events { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let sock = paths.daemon_socket(&root);
            let resp = ipc::send_request(
                &sock,
                &IpcRequest {
                    cmd: "events".to_string(),
                    args: Value::Null,
                },
            )?;
            if json_mode {
                emit_json(&json!({ "ok": resp.ok, "events": resp.data.get("events").cloned().unwrap_or(json!([])) }))?;
            } else if let Some(events) = resp.data.get("events").and_then(|v| v.as_array()) {
                for ev in events {
                    let ts = ev.get("ts").and_then(|v| v.as_u64()).unwrap_or(0);
                    let kind = ev.get("kind").and_then(|v| v.as_str()).unwrap_or("unknown");
                    println!("[{ts}] {kind}: {}", ev.get("detail").unwrap_or(&Value::Null));
                }
            }
        }
    }
    Ok(())
}

fn handle_library(paths: &XdgPaths, action: LibraryAction, json_mode: bool) -> Result<()> {
    match action {
        LibraryAction::List { asset_type } => {
            let settings = UserSettings::load(paths)?;
            let roots = library::effective_library_roots(paths, &settings);
            let assets = library::filter_library_assets(
                library::scan_library_assets(paths, &settings)?,
                &LibraryFilter {
                    query: None,
                    asset_type,
                    root: None,
                },
            );
            if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "roots": roots.iter().map(|p| p.display().to_string()).collect::<Vec<_>>(),
                    "assets": assets,
                }))?;
            } else {
                println!("Library roots:");
                for root in &roots {
                    let mark = if root.exists() { "" } else { " (missing)" };
                    println!("  {}{mark}", root.display());
                }
                if assets.is_empty() {
                    println!("No library assets found. Drop supported asset files in a root above or run 'onora library add <path>'.");
                } else {
                    println!("Library assets ({}):", assets.len());
                    for a in &assets {
                        println!(
                            "  [{:10}] {:28} {}",
                            a.asset_type,
                            a.name,
                            a.path
                        );
                    }
                }
            }
        }
        LibraryAction::Add { path } => {
            if !path.exists() || !path.is_dir() {
                return Err(OnoraError::not_found("Library directory", path.display().to_string())
                    .with_path(path));
            }
            let canonical = std::fs::canonicalize(&path).unwrap_or(path);
            let mut settings = UserSettings::load(paths)?;
            let entry = canonical.display().to_string();
            if !settings.library_dirs.iter().any(|p| p == &entry) {
                settings.library_dirs.push(entry.clone());
                settings.save(paths)?;
            }
            if json_mode {
                emit_json(&json!({ "ok": true, "library_dirs": settings.library_dirs }))?;
            } else {
                println!("Added library path: {entry}");
            }
        }
        LibraryAction::Remove { path } => {
            let mut settings = UserSettings::load(paths)?;
            let before = settings.library_dirs.len();
            settings.library_dirs.retain(|p| p != &path && !p.ends_with(&format!("/{path}")));
            if settings.library_dirs.len() == before {
                return Err(OnoraError::not_found("Library path", path));
            }
            settings.save(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "library_dirs": settings.library_dirs }))?;
            } else {
                println!("Removed library path: {path}");
            }
        }
        LibraryAction::Find { query, asset_type, root } => {
            let settings = UserSettings::load(paths)?;
            let assets = library::filter_library_assets(
                library::scan_library_assets(paths, &settings)?,
                &LibraryFilter { query, asset_type, root },
            );
            if json_mode {
                emit_json(&json!({ "ok": true, "assets": assets }))?;
            } else if assets.is_empty() {
                println!("No matching library assets.");
            } else {
                for a in &assets {
                    println!("[{:10}] {:30} {}", a.asset_type, a.name, a.path);
                }
            }
        }
        LibraryAction::Import { target, name, collection, tags, project: project_target } => {
            let root = project::resolve_project_root(paths, project_target.as_deref())?;
            let settings = UserSettings::load(paths)?;
            let assets = library::scan_library_assets(paths, &settings)?;
            let direct_path = PathBuf::from(&target);
            let chosen = if direct_path.is_file() {
                assets.into_iter().find(|a| PathBuf::from(&a.path) == direct_path).or_else(|| {
                    AssetType::infer(&direct_path).map(|kind| library::LibraryAsset {
                        name: direct_path.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| target.clone()),
                        path: direct_path.display().to_string(),
                        asset_type: kind.as_str().to_string(),
                        root: direct_path.parent().map(|p| p.display().to_string()).unwrap_or_default(),
                        size_bytes: std::fs::metadata(&direct_path).map(|m| m.len()).unwrap_or(0),
                        metadata: String::new(),
                        thumbnail_path: None,
                    })
                })
            } else {
                let matches = library::filter_library_assets(
                    assets,
                    &LibraryFilter { query: Some(target.clone()), asset_type: None, root: None },
                );
                match matches.len() {
                    0 => return Err(OnoraError::not_found("Library asset", target)
                        .with_hint("Run 'onora library find <query>' to see available assets.")),
                    1 => matches.into_iter().next(),
                    _ => return Err(OnoraError::invalid_argument(
                        "target",
                        format!("Ambiguous library asset '{target}' ({} matches); pass a full path.", matches.len()),
                    )),
                }
            };
            let chosen = chosen.ok_or_else(|| OnoraError::not_found("Library asset", target))?;
            let report = library::import_asset(
                &root,
                &chosen,
                &LibraryImportOptions { name, collection, tags },
            )?;
            if json_mode {
                emit_json(&json!({ "ok": true, "import": report }))?;
            } else {
                println!("Imported {}", report.destination);
                println!("  from:       {}", report.source);
                println!("  collection: {}", report.collection);
                println!("  tags:       {}", report.tags.join(", "));
                println!("  guid:       {}", report.asset.guid);
            }
        }
    }
    Ok(())
}

fn handle_assets(paths: &XdgPaths, action: AssetsAction, json_mode: bool) -> Result<()> {
    match action {
        AssetsAction::Scan { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let sock = paths.daemon_socket(&root);
            if ipc::is_daemon_running(paths, &root) {
                let resp = ipc::send_request(
                    &sock,
                    &IpcRequest {
                        cmd: "scan".to_string(),
                        args: Value::Null,
                    },
                )?;
                if !resp.ok {
                    return Err(OnoraError::new(
                        "scan_failed",
                        resp.error.unwrap_or_else(|| "daemon scan failed".to_string()),
                    ));
                }
                if json_mode {
                    emit_json(&json!({ "ok": true, "report": resp.data }))?;
                } else {
                    println!("Scan complete: {}", resp.data);
                }
                return Ok(());
            }
            let reg = AssetRegistry::open(&root)?;
            let report = reg.scan_project(&root)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "report": report }))?;
            } else {
                println!(
                    "Scanned {} assets ({} new .meta, {} ready, {} warn, {} error, {} stale removed)",
                    report.scanned_files,
                    report.created_metas,
                    report.ready,
                    report.warnings,
                    report.errors,
                    report.removed_stale
                );
                for d in &report.diagnostics {
                    println!("  [{}] {} ({}): {}", d.severity.to_uppercase(), d.path, d.code, d.message);
                }
            }
        }
        AssetsAction::Validate { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let reg = AssetRegistry::open(&root)?;
            let report = reg.validate(&root)?;
            if json_mode {
                emit_json(&report)?;
            } else {
                println!(
                    "Validated {} assets: {} error(s), {} warning(s)",
                    report.asset_count, report.error_count, report.warning_count
                );
                for d in &report.diagnostics {
                    println!("  [{}] {} ({}): {}", d.severity.to_uppercase(), d.path, d.code, d.message);
                    if let Some(h) = &d.hint {
                        println!("       hint: {h}");
                    }
                }
            }
            if !report.ok {
                std::process::exit(1);
            }
        }
        AssetsAction::List { project: target } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let reg = AssetRegistry::open(&root)?;
            let items = reg.list()?;
            if json_mode {
                emit_json(&json!({ "ok": true, "assets": items }))?;
            } else if items.is_empty() {
                println!("No assets indexed yet. Run 'onora assets scan'.");
            } else {
                for a in &items {
                    println!(
                        "[{}] {:10} {:12} {} ({})",
                        a.status.to_uppercase(),
                        a.asset_type,
                        a.collection,
                        a.path,
                        a.guid
                    );
                }
            }
        }
        AssetsAction::Find {
            query,
            project: target,
        } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let reg = AssetRegistry::open(&root)?;
            let items = reg.find(&query)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "query": query, "assets": items }))?;
            } else {
                for a in &items {
                    println!(
                        "[{}] {:10} {:12} {} ({})",
                        a.status.to_uppercase(),
                        a.asset_type,
                        a.collection,
                        a.path,
                        a.guid
                    );
                }
            }
        }
        AssetsAction::Info {
            target: asset_target,
            project: target,
        } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let reg = AssetRegistry::open(&root)?;
            let record = reg.info(&asset_target)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "asset": record }))?;
            } else {
                println!("{} ({})", record.path, record.guid);
                println!("  type:       {}", record.asset_type);
                println!("  status:     {}", record.status);
                println!("  collection: {}", record.collection);
                println!("  tags:       {}", record.tags.join(", "));
                println!("  recipe:     {} v{}", record.recipe, record.recipe_version);
                println!("  cache_key:  {}", record.cache_key);
                println!("  size:       {}", format::format_bytes(record.size_bytes));
                for dep in &record.dependencies {
                    println!("  dep:        {dep}");
                }
                for d in &record.diagnostics {
                    println!("  [{}] {}: {}", d.severity.to_uppercase(), d.code, d.message);
                }
            }
        }
        AssetsAction::Sort {
            target: asset_target,
            collection,
            tags,
            project: target,
        } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let reg = AssetRegistry::open(&root)?;
            let record = reg.sort_asset(&root, &asset_target, &collection, &tags)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "asset": record }))?;
            } else {
                println!(
                    "Sorted {} -> collection='{}' tags=[{}]",
                    record.path,
                    record.collection,
                    record.tags.join(", ")
                );
            }
        }
        AssetsAction::Install {
            source,
            pack,
            collection,
            tags,
            origin,
            license,
            project: target,
        } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let opts = InstallOptions {
                pack_name: pack,
                collection,
                tags,
                origin,
                license,
            };
            let report = install::install_source(&root, &source, &opts)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "report": report }))?;
            } else {
                println!(
                    "Installed pack '{}' ({} files, {}) -> collection='{}' tags=[{}]",
                    report.pack_name,
                    report.installed_files.len(),
                    format::format_bytes(report.total_bytes),
                    report.collection,
                    report.tags.join(", ")
                );
                for mat in &report.generated_materials {
                    println!("  + material: {mat}");
                }
                for w in &report.warnings {
                    println!("  warning: {w}");
                }
            }
        }
        AssetsAction::Thumbs {
            force,
            project: target,
        } => {
            let root = project::resolve_project_root(paths, target.as_deref())?;
            let settings = UserSettings::load(paths)?;
            let report = onora_core::thumbnails::bake_project_thumbnails(&root, &settings, force)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "report": report }))?;
            } else {
                println!(
                    "Thumbnails: {} baked, {} skipped, {} failed",
                    report.baked, report.skipped, report.failed
                );
                for err in &report.errors {
                    println!("  error: {err}");
                }
            }
            if report.failed > 0 {
                std::process::exit(1);
            }
        }
    }
    Ok(())
}

fn resolve_run_scene(root: &std::path::Path, requested: Option<&str>) -> Result<PathBuf> {
    if let Some(raw) = requested {
        let direct = root.join(raw);
        if direct.is_file() {
            return Ok(direct);
        }
        let with_dir = root.join("assets").join("scenes").join(raw);
        if with_dir.is_file() {
            return Ok(with_dir);
        }
        let with_ext = root
            .join("assets")
            .join("scenes")
            .join(format!("{raw}.scene.json"));
        if with_ext.is_file() {
            return Ok(with_ext);
        }
        return Err(OnoraError::new(
            "missing_scene",
            format!("Scene '{raw}' was not found in '{}'.", root.display()),
        )
        .with_path(with_ext)
        .with_hint("Pass a valid scene name or path relative to the project root."));
    }

    for candidate in [
        root.join("assets/scenes/main.scene.json"),
        root.join("assets/scenes/sandbox.scene.json"),
    ] {
        if candidate.is_file() {
            return Ok(candidate);
        }
    }

    let scenes_dir = root.join("assets/scenes");
    if scenes_dir.is_dir() {
        let mut found = Vec::new();
        if let Ok(entries) = std::fs::read_dir(&scenes_dir) {
            for entry in entries.flatten() {
                let p = entry.path();
                if p.is_file()
                    && p.file_name()
                        .and_then(|n| n.to_str())
                        .is_some_and(|n| n.ends_with(".scene.json"))
                {
                    found.push(p);
                }
            }
        }
        found.sort();
        if let Some(first) = found.into_iter().next() {
            return Ok(first);
        }
    }

    Err(OnoraError::new(
        "missing_scene",
        format!("No .scene.json file found under '{}/assets/scenes'.", root.display()),
    )
    .with_path(scenes_dir)
    .with_hint("Create a scene or pass --scene <path>."))
}

fn ensure_daemon_running(paths: &XdgPaths, root: &std::path::Path) {
    if ipc::is_daemon_running(paths, root) {
        return;
    }
    if let Some(daemon_bin) = toolchain::find_daemon().path {
        let _ = ProcessCommand::new(&daemon_bin)
            .arg("--project")
            .arg(root)
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn();
        for _ in 0..30 {
            if ipc::is_daemon_running(paths, root) {
                break;
            }
            thread::sleep(Duration::from_millis(50));
        }
    }
}

fn handle_run(
    paths: &XdgPaths,
    target: Option<&str>,
    scene: Option<&str>,
    now: bool,
    json_mode: bool,
) -> Result<()> {
    let root = project::resolve_project_root(paths, target)?;
    let settings = UserSettings::load(paths)?;
    let scene_path = resolve_run_scene(&root, scene)?;
    let tool = toolchain::find_runner(&settings);
    let bin = tool.path.ok_or_else(|| {
        OnoraError::new(
            "missing_binary",
            "Standalone runner binary (sandbox_game / onora_player) was not found.",
        )
        .with_hint("Build sandbox_game or set 'runner_binary' via 'onora settings set runner_binary <path>'.")
    })?;

    ensure_daemon_running(paths, &root);
    let sock = paths.daemon_socket(&root);

    let mut cmd = ProcessCommand::new(&bin);
    cmd.current_dir(&root)
        .arg("--scene")
        .arg(&scene_path)
        .env("ONORA_PROJECT", &root)
        .env("ONORA_DAEMON_SOCKET", &sock);

    if let Some(bin_dir) = bin.parent() {
        let module_so = bin_dir.join("libsandbox_game_module.so");
        if module_so.is_file() {
            cmd.arg("--module").arg(module_so);
        }
    }

    if now {
        let child = cmd.spawn().map_err(|e| OnoraError::io(&bin, e))?;
        let pid = child.id();
        if json_mode {
            emit_json(&json!({
                "ok": true,
                "project": root.display().to_string(),
                "scene": scene_path.display().to_string(),
                "binary": bin.display().to_string(),
                "detached": true,
                "pid": pid,
            }))?;
        } else {
            println!(
                "Launched {} ({}) [pid {}]",
                bin.display(),
                scene_path.display(),
                pid
            );
        }
        return Ok(());
    }

    let status = cmd.status().map_err(|e| OnoraError::io(&bin, e))?;
    let exit_code = status.code().unwrap_or(1);
    if json_mode {
        emit_json(&json!({
            "ok": status.success(),
            "project": root.display().to_string(),
            "scene": scene_path.display().to_string(),
            "binary": bin.display().to_string(),
            "detached": false,
            "exit_code": exit_code,
        }))?;
    }
    if !status.success() {
        return Err(OnoraError::new(
            "run_failed",
            format!("Runner exited with status {exit_code}."),
        )
        .with_exit_code(exit_code));
    }
    Ok(())
}

fn handle_fab(paths: &XdgPaths, action: FabAction, json_mode: bool) -> Result<()> {
    match action {
        FabAction::AuthUrl => {
            if json_mode {
                emit_json(&json!({
                    "ok": true,
                    "auth_url": onora_fab::EPIC_AUTH_REDIRECT_URL,
                }))?;
            } else {
                println!("Open this URL in your browser, sign in, copy 'authorizationCode', then run:");
                println!("  {}", onora_fab::EPIC_AUTH_REDIRECT_URL);
                println!("  onora fab login --code <CODE>");
            }
        }
        FabAction::Login { code } => {
            let account = onora_fab::login_with_code(paths, &code)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "account": account }))?;
            } else {
                println!(
                    "Logged in as {} ({})",
                    account.display_name.as_deref().unwrap_or("unknown"),
                    account.account_id
                );
            }
        }
        FabAction::Whoami => {
            let account = onora_fab::whoami(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "account": account }))?;
            } else {
                println!(
                    "{} ({})",
                    account.display_name.as_deref().unwrap_or("unknown"),
                    account.account_id
                );
            }
        }
        FabAction::List => {
            let items = onora_fab::list_library(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "count": items.len(), "items": items }))?;
            } else if items.is_empty() {
                println!("No Fab library items returned.");
            } else {
                for item in &items {
                    println!("{} [{}] ({})", item.title, item.namespace, item.id);
                }
            }
        }
        FabAction::Search { query } => {
            let items = onora_fab::search_library(paths, &query)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "query": query, "count": items.len(), "items": items }))?;
            } else {
                for item in &items {
                    println!("{} [{}] ({})", item.title, item.namespace, item.id);
                }
            }
        }
        FabAction::Catalog { query, free, count } => {
            let items = onora_fab::search_marketplace(paths, &query, free, count)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "query": query, "count": items.len(), "items": items }))?;
            } else if items.is_empty() {
                println!("No Fab catalog items found.");
            } else {
                for item in &items {
                    let price = if item.is_free { "free" } else { "paid" };
                    let cat = item.category.as_deref().unwrap_or("-");
                    println!("{} [{cat}, {price}] ({})", item.title, item.uid);
                }
            }
        }
        FabAction::Formats { listing_uid } => {
            let formats = onora_fab::listing_formats(paths, &listing_uid)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "listing_uid": listing_uid, "formats": formats }))?;
            } else if formats.is_empty() {
                println!("No downloadable formats returned.");
            } else {
                for fmt in &formats {
                    println!("{} ({}) - {} file(s)", fmt.name, fmt.code, fmt.files.len());
                    for f in &fmt.files {
                        let size = f
                            .file_size
                            .map(format::format_bytes)
                            .unwrap_or_else(|| "?".to_string());
                        println!("  - {} ({}, {size})", f.name, f.uid);
                    }
                }
            }
        }
        FabAction::Claim { listing_uid } => {
            onora_fab::add_to_library(paths, &listing_uid)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "listing_uid": listing_uid, "claimed": true }))?;
            } else {
                println!("Added '{listing_uid}' to your Fab library.");
            }
        }
        FabAction::Install {
            target,
            format: fmt,
            pack,
            collection,
            tags,
            project: proj,
        } => {
            let root = project::resolve_project_root(paths, proj.as_deref())?;
            let opts = onora_fab::FabInstallOptions {
                target,
                format: fmt,
                pack_name: pack,
                collection,
                tags,
            };
            let report = onora_fab::download_and_install(paths, &root, &opts)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "report": report }))?;
            } else {
                println!(
                    "Installed Fab pack '{}' ({}, {} downloaded / {}, {} installed)",
                    report.pack_name,
                    report.format,
                    report.downloaded_files,
                    format::format_bytes(report.downloaded_bytes),
                    report.install.installed_files.len(),
                );
                for mat in &report.install.generated_materials {
                    println!("  + material: {mat}");
                }
            }
        }
        FabAction::Logout => {
            let removed = onora_fab::logout(paths)?;
            if json_mode {
                emit_json(&json!({ "ok": true, "removed": removed }))?;
            } else if removed {
                println!("Removed stored Fab session.");
            } else {
                println!("No stored Fab session to remove.");
            }
        }
    }
    Ok(())
}
