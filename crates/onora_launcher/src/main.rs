use gpui::{
    prelude::*, px, size, App, Bounds, Context, FocusHandle, KeyDownEvent, SharedString, Window,
    WindowBounds, WindowOptions,
};
use onora_core::doctor::{self, DoctorReport};
use onora_core::ipc;
use onora_core::library::{self, LibraryAsset, LibraryFilter, LibraryImportOptions};
use onora_core::project::{self, ProjectSummary};
use onora_core::settings::UserSettings;
use onora_core::toolchain::{self, DiscoveredBinary};
use onora_core::{TemplateKind, XdgPaths};
use onora_fab::{FabAccount, FabCatalogItem, FabInstallOptions, FabLibraryItem};
use std::borrow::Cow;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::str::FromStr;
use std::sync::mpsc::{self, Receiver, Sender};
use std::thread;
use std::time::Duration;

mod ui;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Tab {
    Projects,
    Library,
    Fab,
    Engine,
    Settings,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum FabSubTab {
    Library,
    Catalog,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum ActiveField {
    None,
    NewProjectName,
    LibraryPath,
    LibraryQuery,
    LibraryCollection,
    LibraryTags,
    FabQuery,
    FabCode,
    SettingValue,
}

enum BgEvent {
    AccountLoaded(Result<FabAccount, String>),
    LoginFinished(Result<FabAccount, String>),
    LibraryLoaded(Result<Vec<FabLibraryItem>, String>),
    CatalogLoaded(Result<Vec<FabCatalogItem>, String>),
    ClaimFinished(Result<String, String>),
    InstallFinished(Result<String, String>),
    DoctorFinished(Result<DoctorReport, String>),
    Status(String, bool),
}

struct LauncherApp {
    paths: XdgPaths,
    settings: UserSettings,
    projects: Vec<ProjectSummary>,
    active_tab: Tab,
    fab_sub_tab: FabSubTab,
    active_field: ActiveField,
    focus_handle: FocusHandle,
    new_project_name: String,
    new_project_template: &'static str,
    fab_query: String,
    fab_code: String,
    fab_free_only: bool,
    fab_account: Option<FabAccount>,
    fab_library: Vec<FabLibraryItem>,
    fab_catalog: Vec<FabCatalogItem>,
    library_assets: Vec<LibraryAsset>,
    library_roots: Vec<PathBuf>,
    library_query: String,
    library_type: String,
    library_path_draft: String,
    library_collection: String,
    library_tags: String,
    tools: Vec<DiscoveredBinary>,
    doctor_report: Option<DoctorReport>,
    selected_setting_key: String,
    setting_value_draft: String,
    status_message: String,
    status_is_error: bool,
    busy: bool,
    tx: Sender<BgEvent>,
    rx: Receiver<BgEvent>,
}

impl LauncherApp {
    fn new(cx: &mut Context<Self>) -> Self {
        let paths = XdgPaths::resolve().expect("resolve XDG paths");
        let settings = UserSettings::load(&paths).unwrap_or_default();
        let projects = project::list_projects(&paths).unwrap_or_default();
        let tools = collect_tools(&settings);
        let (tx, rx) = mpsc::channel();
        let focus_handle = cx.focus_handle();

        let mut app = Self {
            paths,
            settings,
            projects,
            active_tab: Tab::Projects,
            fab_sub_tab: FabSubTab::Library,
            active_field: ActiveField::None,
            focus_handle,
            new_project_name: String::new(),
            new_project_template: "empty",
            fab_query: String::new(),
            fab_code: String::new(),
            fab_free_only: true,
            fab_account: None,
            fab_library: Vec::new(),
            fab_catalog: Vec::new(),
            library_assets: Vec::new(),
            library_roots: Vec::new(),
            library_query: String::new(),
            library_type: String::new(),
            library_path_draft: String::new(),
            library_collection: String::new(),
            library_tags: String::new(),
            tools,
            doctor_report: None,
            selected_setting_key: "blender_binary".to_string(),
            setting_value_draft: String::new(),
            status_message: "Ready".to_string(),
            status_is_error: false,
            busy: false,
            tx,
            rx,
        };
        app.sync_setting_draft();
        app.refresh_library();
        if onora_fab::has_session(&app.paths) {
            app.refresh_fab_account();
        }
        cx.spawn(async move |this, cx| loop {
            cx.background_executor()
                .timer(Duration::from_millis(120))
                .await;
            let keep_going = this
                .update(cx, |app, cx| {
                    if app.drain_events() {
                        cx.notify();
                    }
                })
                .is_ok();
            if !keep_going {
                break;
            }
        })
        .detach();
        app
    }

    fn set_status(&mut self, msg: impl Into<String>, is_error: bool) {
        self.status_message = msg.into();
        self.status_is_error = is_error;
    }

    fn refresh_projects(&mut self) {
        match project::list_projects(&self.paths) {
            Ok(list) => {
                self.projects = list;
                self.settings = UserSettings::load(&self.paths).unwrap_or_default();
                self.tools = collect_tools(&self.settings);
            }
            Err(e) => self.set_status(format!("Failed to list projects: {}", e.message), true),
        }
    }

    fn set_active_project(&mut self, root_str: &str) {
        if self.settings.active_project.as_deref() == Some(root_str) {
            return;
        }
        self.settings.active_project = Some(root_str.to_string());
        match self.settings.save(&self.paths) {
            Ok(()) => {
                self.refresh_projects();
                self.set_status(format!("Active project set to {root_str}"), false);
            }
            Err(e) => self.set_status(format!("Save failed: {}", e.message), true),
        }
    }

    fn remove_project(&mut self, path: &str) {
        match project::remove_project(&self.paths, path) {
            Ok(entry) => {
                self.refresh_projects();
                self.set_status(
                    format!("Removed '{}' from the project list (files kept)", entry.name),
                    false,
                );
            }
            Err(e) => self.set_status(format!("Remove failed: {}", e.message), true),
        }
    }

    fn refresh_current_tab(&mut self) {
        match self.active_tab {
            Tab::Projects => self.refresh_projects(),
            Tab::Library => self.refresh_library(),
            Tab::Fab => {
                if self.fab_account.is_none() {
                    self.refresh_fab_account();
                } else if self.fab_sub_tab == FabSubTab::Catalog {
                    self.search_fab_catalog();
                } else {
                    self.refresh_fab_library();
                }
            }
            Tab::Engine => {
                self.tools = collect_tools(&self.settings);
                self.set_status("Refreshed toolchain.", false);
            }
            Tab::Settings => {
                self.sync_setting_draft();
                self.set_status("Reloaded setting value.", false);
            }
        }
    }

    fn refresh_library(&mut self) {
        let settings = UserSettings::load(&self.paths).unwrap_or_default();
        self.settings = settings.clone();
        self.library_roots = library::effective_library_roots(&self.paths, &settings);
        let filter = LibraryFilter {
            query: if self.library_query.trim().is_empty() {
                None
            } else {
                Some(self.library_query.clone())
            },
            asset_type: if self.library_type.is_empty() {
                None
            } else {
                Some(self.library_type.clone())
            },
            root: None,
        };
        match library::scan_library_assets(&self.paths, &settings) {
            Ok(assets) => {
                self.library_assets = library::filter_library_assets(assets, &filter);
            }
            Err(e) => self.set_status(format!("Library scan failed: {}", e.message), true),
        }
    }

    fn add_library_path(&mut self) {
        let raw = self.library_path_draft.trim().to_string();
        if raw.is_empty() {
            self.set_status("Enter a library folder path first.", true);
            return;
        }
        let path = PathBuf::from(&raw);
        if !path.is_dir() {
            self.set_status(format!("Not a directory: {raw}"), true);
            return;
        }
        let canonical = std::fs::canonicalize(&path).unwrap_or(path);
        let entry = canonical.display().to_string();
        if !self.settings.library_dirs.iter().any(|p| p == &entry) {
            self.settings.library_dirs.push(entry.clone());
            if let Err(e) = self.settings.save(&self.paths) {
                self.set_status(format!("Save failed: {}", e.message), true);
                return;
            }
        }
        self.library_path_draft.clear();
        self.refresh_library();
        self.set_status(format!("Added library folder: {entry}"), false);
    }

    fn remove_library_path(&mut self, path: &str) {
        self.settings.library_dirs.retain(|p| p != path);
        if let Err(e) = self.settings.save(&self.paths) {
            self.set_status(format!("Save failed: {}", e.message), true);
            return;
        }
        self.refresh_library();
        self.set_status(format!("Removed library folder: {path}"), false);
    }

    fn import_library_asset(&mut self, asset: &LibraryAsset) {
        let Some(root) = self.active_project_root() else {
            self.set_status("Select or create a project before importing assets.", true);
            return;
        };
        let options = LibraryImportOptions {
            name: None,
            collection: if self.library_collection.trim().is_empty() {
                None
            } else {
                Some(self.library_collection.trim().to_string())
            },
            tags: self
                .library_tags
                .split(|c: char| c == ',' || c == ';' || c.is_whitespace())
                .map(|t| t.trim().to_lowercase())
                .filter(|t| !t.is_empty())
                .collect(),
        };
        match library::import_asset(&root, asset, &options) {
            Ok(report) => {
                let msg = format!("Imported {} -> {}", report.asset.name, report.destination);
                self.refresh_projects();
                self.set_status(msg, false);
            }
            Err(e) => self.set_status(format!("Import failed: {}", e.message), true),
        }
    }

    fn active_project_root(&self) -> Option<PathBuf> {
        if let Some(p) = &self.settings.active_project {
            let pb = PathBuf::from(p);
            if pb.exists() {
                return Some(pb);
            }
        }
        self.projects
            .iter()
            .find(|p| p.exists && !p.archived)
            .map(|p| PathBuf::from(&p.path))
    }

    fn drain_events(&mut self) -> bool {
        let mut changed = false;
        while let Ok(ev) = self.rx.try_recv() {
            changed = true;
            self.busy = false;
            match ev {
                BgEvent::AccountLoaded(Ok(acc)) => {
                    let name = acc
                        .display_name
                        .clone()
                        .unwrap_or_else(|| acc.account_id.clone());
                    self.fab_account = Some(acc);
                    self.set_status(format!("Signed in to Fab as {name}"), false);
                }
                BgEvent::AccountLoaded(Err(e)) => {
                    self.fab_account = None;
                    self.set_status(e, true);
                }
                BgEvent::LoginFinished(Ok(acc)) => {
                    let name = acc
                        .display_name
                        .clone()
                        .unwrap_or_else(|| acc.account_id.clone());
                    self.fab_account = Some(acc);
                    self.fab_code.clear();
                    self.set_status(format!("Logged in to Fab as {name}"), false);
                    self.refresh_fab_library();
                }
                BgEvent::LoginFinished(Err(e)) => {
                    self.set_status(e, true);
                }
                BgEvent::LibraryLoaded(Ok(items)) => {
                    let n = items.len();
                    self.fab_library = items;
                    self.set_status(format!("Loaded {n} Fab library item(s)"), false);
                }
                BgEvent::LibraryLoaded(Err(e)) => {
                    self.set_status(e, true);
                }
                BgEvent::CatalogLoaded(Ok(items)) => {
                    let n = items.len();
                    self.fab_catalog = items;
                    self.set_status(format!("Found {n} Fab catalog listing(s)"), false);
                }
                BgEvent::CatalogLoaded(Err(e)) => {
                    self.set_status(e, true);
                }
                BgEvent::ClaimFinished(Ok(uid)) => {
                    self.set_status(format!("Claimed '{uid}' to your Fab library"), false);
                    self.refresh_fab_library();
                }
                BgEvent::ClaimFinished(Err(e)) => {
                    self.set_status(e, true);
                }
                BgEvent::InstallFinished(Ok(msg)) => {
                    self.set_status(msg, false);
                    self.refresh_projects();
                }
                BgEvent::InstallFinished(Err(e)) => {
                    self.set_status(e, true);
                }
                BgEvent::DoctorFinished(Ok(report)) => {
                    self.set_status(
                        format!(
                            "Doctor: {} ok, {} warn, {} error, {} fixed",
                            report.summary.ok,
                            report.summary.warn,
                            report.summary.error,
                            report.summary.fixed
                        ),
                        !report.ok,
                    );
                    self.doctor_report = Some(report);
                }
                BgEvent::DoctorFinished(Err(e)) => {
                    self.set_status(e, true);
                }
                BgEvent::Status(msg, is_err) => {
                    self.set_status(msg, is_err);
                }
            }
        }
        changed
    }

    fn refresh_fab_account(&mut self) {
        let paths = self.paths.clone();
        let tx = self.tx.clone();
        self.busy = true;
        thread::spawn(move || {
            let res = onora_fab::whoami(&paths).map_err(|e| e.message);
            let _ = tx.send(BgEvent::AccountLoaded(res));
        });
    }

    fn submit_fab_login(&mut self) {
        let code = self.fab_code.trim().to_string();
        if code.is_empty() {
            self.set_status("Paste an authorization code first.", true);
            return;
        }
        let paths = self.paths.clone();
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status("Authenticating with Epic/Fab...", false);
        thread::spawn(move || {
            let res = onora_fab::login_with_code(&paths, &code).map_err(|e| e.message);
            let _ = tx.send(BgEvent::LoginFinished(res));
        });
    }

    fn refresh_fab_library(&mut self) {
        let paths = self.paths.clone();
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status("Loading Fab library...", false);
        thread::spawn(move || {
            let res = onora_fab::list_library(&paths).map_err(|e| e.message);
            let _ = tx.send(BgEvent::LibraryLoaded(res));
        });
    }

    fn search_fab_catalog(&mut self) {
        let paths = self.paths.clone();
        let query = self.fab_query.clone();
        let free_only = self.fab_free_only;
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status("Searching Fab catalog...", false);
        thread::spawn(move || {
            let res = onora_fab::search_marketplace(&paths, &query, free_only, 25)
                .map_err(|e| e.message);
            let _ = tx.send(BgEvent::CatalogLoaded(res));
        });
    }

    fn claim_fab_item(&mut self, uid: String) {
        let paths = self.paths.clone();
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status(format!("Claiming {uid}..."), false);
        thread::spawn(move || {
            let res = onora_fab::add_to_library(&paths, &uid)
                .map(|()| uid)
                .map_err(|e| e.message);
            let _ = tx.send(BgEvent::ClaimFinished(res));
        });
    }

    fn install_fab_item(&mut self, target: String, title: String) {
        let Some(root) = self.active_project_root() else {
            self.set_status("Create or select an active project first.", true);
            return;
        };
        let paths = self.paths.clone();
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status(format!("Installing '{title}' into {}...", root.display()), false);
        thread::spawn(move || {
            let opts = FabInstallOptions {
                target,
                format: None,
                pack_name: None,
                collection: Some("Fab".to_string()),
                tags: vec!["fab".to_string()],
            };
            let res = onora_fab::download_and_install(&paths, &root, &opts)
                .map(|r| {
                    format!(
                        "Installed '{}' ({} files, {} material(s))",
                        r.pack_name,
                        r.install.installed_files.len(),
                        r.install.generated_materials.len()
                    )
                })
                .map_err(|e| e.message);
            let _ = tx.send(BgEvent::InstallFinished(res));
        });
    }

    fn create_project(&mut self) {
        let name = self.new_project_name.trim().to_string();
        if name.is_empty() {
            self.set_status("Enter a project name first.", true);
            return;
        }
        let base_dir = self
            .settings
            .default_projects_dir
            .as_deref()
            .map(PathBuf::from)
            .unwrap_or_else(|| {
                std::env::var_os("HOME")
                    .map(|h| PathBuf::from(h).join("OnoraProjects"))
                    .unwrap_or_else(|| self.paths.data_dir.join("projects"))
            });
        let target_dir = base_dir.join(&name);
        let kind = TemplateKind::from_str(self.new_project_template).unwrap_or(TemplateKind::Empty);
        match project::create_project(&self.paths, &name, kind, &target_dir) {
            Ok(created) => {
                self.new_project_name.clear();
                self.refresh_projects();
                self.set_status(
                    format!("Created project '{}' at {}", created.manifest.name, created.root),
                    false,
                );
            }
            Err(e) => self.set_status(format!("Create failed: {}", e.message), true),
        }
    }

    fn launch_editor(&mut self, root_str: &str) {
        let root = PathBuf::from(root_str);
        let _ = project::mark_opened(&self.paths, &root);
        let Some(bin) = toolchain::find_editor(&self.settings).path else {
            self.set_status("onora_editor binary not found. Set editor_binary in Settings.", true);
            return;
        };
        ensure_daemon(&self.paths, &root);
        let sock = self.paths.daemon_socket(&root);
        match Command::new(&bin)
            .current_dir(&root)
            .env("ONORA_PROJECT", &root)
            .env("ONORA_DAEMON_SOCKET", &sock)
            .spawn()
        {
            Ok(_) => {
                self.refresh_projects();
                self.set_status(format!("Launched editor for {}", root.display()), false);
            }
            Err(e) => self.set_status(format!("Failed to launch editor: {e}"), true),
        }
    }

    fn run_game(&mut self, root_str: &str) {
        let root = PathBuf::from(root_str);
        let _ = project::mark_opened(&self.paths, &root);
        let Some(bin) = toolchain::find_runner(&self.settings).path else {
            self.set_status(
                "sandbox_game binary not found. Build it or set runner_binary in Settings.",
                true,
            );
            return;
        };
        let scene = find_default_scene(&root);
        let Some(scene_path) = scene else {
            self.set_status("No .scene.json found in assets/scenes.", true);
            return;
        };
        ensure_daemon(&self.paths, &root);
        let sock = self.paths.daemon_socket(&root);
        let mut cmd = Command::new(&bin);
        cmd.current_dir(&root)
            .arg("--scene")
            .arg(&scene_path)
            .env("ONORA_PROJECT", &root)
            .env("ONORA_DAEMON_SOCKET", &sock);
        if let Some(dir) = bin.parent() {
            let module_so = dir.join("libsandbox_game_module.so");
            if module_so.is_file() {
                cmd.arg("--module").arg(module_so);
            }
        }
        match cmd.spawn() {
            Ok(_) => {
                self.refresh_projects();
                self.set_status(format!("Running {}", scene_path.display()), false);
            }
            Err(e) => self.set_status(format!("Failed to launch game: {e}"), true),
        }
    }

    fn cook_project(&mut self, root_str: String) {
        let Some(cooker) = toolchain::find_cooker(&self.settings).path else {
            self.set_status("onora_cook binary not found.", true);
            return;
        };
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status(format!("Cooking {root_str}..."), false);
        thread::spawn(move || {
            let res = Command::new(&cooker)
                .current_dir(&root_str)
                .args(["assets/"])
                .status();
            match res {
                Ok(s) if s.success() => {
                    let _ = tx.send(BgEvent::Status(format!("Cook completed for {root_str}"), false));
                }
                Ok(s) => {
                    let _ = tx.send(BgEvent::Status(
                        format!("Cook failed with exit {:?}", s.code()),
                        true,
                    ));
                }
                Err(e) => {
                    let _ = tx.send(BgEvent::Status(format!("Cook spawn error: {e}"), true));
                }
            }
        });
    }

    fn run_doctor(&mut self, fix: bool) {
        let paths = self.paths.clone();
        let settings = self.settings.clone();
        let active = self.active_project_root();
        let tx = self.tx.clone();
        self.busy = true;
        self.set_status("Running doctor checks...", false);
        thread::spawn(move || {
            let res = doctor::run(&paths, &settings, active.as_deref(), fix).map_err(|e| e.message);
            let _ = tx.send(BgEvent::DoctorFinished(res));
        });
    }

    fn open_folder(&mut self, path: &str) {
        match Command::new("xdg-open").arg(path).spawn() {
            Ok(_) => self.set_status(format!("Opened {path}"), false),
            Err(e) => self.set_status(format!("Failed to open folder: {e}"), true),
        }
    }

    fn sync_setting_draft(&mut self) {
        let val = self
            .settings
            .get(&self.selected_setting_key)
            .ok()
            .map(|v| match v {
                serde_json::Value::Null => String::new(),
                serde_json::Value::String(s) => s,
                other => other.to_string(),
            })
            .unwrap_or_default();
        self.setting_value_draft = val;
    }

    fn save_selected_setting(&mut self) {
        let key = self.selected_setting_key.clone();
        let val = self.setting_value_draft.clone();
        match self.settings.set(&key, &val) {
            Ok(_) => match self.settings.save(&self.paths) {
                Ok(()) => {
                    self.tools = collect_tools(&self.settings);
                    self.set_status(format!("Saved setting '{key}'"), false);
                }
                Err(e) => self.set_status(format!("Save failed: {}", e.message), true),
            },
            Err(e) => self.set_status(format!("Invalid value: {}", e.message), true),
        }
    }

    fn on_key_down(&mut self, event: &KeyDownEvent, _window: &mut Window, cx: &mut Context<Self>) {
        let key = event.keystroke.key.as_str();
        if event.keystroke.modifiers.control {
            match key {
                "1" => {
                    self.active_tab = Tab::Projects;
                    self.active_field = ActiveField::None;
                    cx.notify();
                    return;
                }
                "2" => {
                    self.active_tab = Tab::Fab;
                    self.active_field = ActiveField::None;
                    cx.notify();
                    return;
                }
                "3" => {
                    self.active_tab = Tab::Engine;
                    self.active_field = ActiveField::None;
                    cx.notify();
                    return;
                }
                "4" => {
                    self.active_tab = Tab::Settings;
                    self.active_field = ActiveField::None;
                    cx.notify();
                    return;
                }
                "5" => {
                    self.active_tab = Tab::Library;
                    self.active_field = ActiveField::None;
                    self.refresh_library();
                    cx.notify();
                    return;
                }
                "r" => {
                    self.refresh_current_tab();
                    cx.notify();
                    return;
                }
                _ => {}
            }
        }
        if key == "f5" {
            self.refresh_current_tab();
            cx.notify();
            return;
        }
        if self.active_field == ActiveField::None {
            return;
        }
        let target = match self.active_field {
            ActiveField::NewProjectName => &mut self.new_project_name,
            ActiveField::LibraryPath => &mut self.library_path_draft,
            ActiveField::LibraryQuery => &mut self.library_query,
            ActiveField::LibraryCollection => &mut self.library_collection,
            ActiveField::LibraryTags => &mut self.library_tags,
            ActiveField::FabQuery => &mut self.fab_query,
            ActiveField::FabCode => &mut self.fab_code,
            ActiveField::SettingValue => &mut self.setting_value_draft,
            ActiveField::None => return,
        };

        match key {
            "escape" => {
                self.active_field = ActiveField::None;
                cx.notify();
            }
            "backspace" => {
                target.pop();
                cx.notify();
            }
            "enter" => {
                let field = self.active_field;
                self.active_field = ActiveField::None;
                match field {
                    ActiveField::NewProjectName => self.create_project(),
                    ActiveField::LibraryPath => self.add_library_path(),
                    ActiveField::LibraryQuery => self.refresh_library(),
                    ActiveField::LibraryCollection => {}
                    ActiveField::LibraryTags => {}
                    ActiveField::FabQuery => {
                        if self.fab_sub_tab == FabSubTab::Catalog {
                            self.search_fab_catalog();
                        }
                    }
                    ActiveField::FabCode => self.submit_fab_login(),
                    ActiveField::SettingValue => self.save_selected_setting(),
                    ActiveField::None => {}
                }
                cx.notify();
            }
            "space" => {
                target.push(' ');
                cx.notify();
            }
            _ => {
                if event.keystroke.modifiers.control || event.keystroke.modifiers.alt {
                    return;
                }
                if let Some(ch) = &event.keystroke.key_char {
                    target.push_str(ch);
                    cx.notify();
                } else if key.chars().count() == 1 {
                    target.push_str(key);
                    cx.notify();
                }
            }
        }
    }
}

fn collect_tools(settings: &UserSettings) -> Vec<DiscoveredBinary> {
    vec![
        toolchain::find_editor(settings),
        toolchain::find_runner(settings),
        toolchain::find_cooker(settings),
        toolchain::find_physics_baker(),
        toolchain::find_daemon(),
        toolchain::find_blender(settings),
    ]
}

fn ensure_daemon(paths: &XdgPaths, root: &Path) {
    if ipc::is_daemon_running(paths, root) {
        return;
    }
    if let Some(daemon_bin) = toolchain::find_daemon().path {
        let _ = Command::new(daemon_bin)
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

fn find_default_scene(root: &Path) -> Option<PathBuf> {
    for rel in [
        "assets/scenes/main.scene.json",
        "assets/scenes/sandbox.scene.json",
    ] {
        let p = root.join(rel);
        if p.is_file() {
            return Some(p);
        }
    }
    let dir = root.join("assets/scenes");
    let mut found = Vec::new();
    if let Ok(entries) = std::fs::read_dir(dir) {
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
    found.into_iter().next()
}

fn fmt_bytes(bytes: u64) -> String {
    const KB: f64 = 1024.0;
    const MB: f64 = KB * 1024.0;
    const GB: f64 = MB * 1024.0;
    let b = bytes as f64;
    if b >= GB {
        format!("{:.2} GiB", b / GB)
    } else if b >= MB {
        format!("{:.1} MiB", b / MB)
    } else if b >= KB {
        format!("{:.0} KiB", b / KB)
    } else {
        format!("{bytes} B")
    }
}

struct StderrLogger;

impl log::Log for StderrLogger {
    fn enabled(&self, metadata: &log::Metadata<'_>) -> bool {
        let t = metadata.target();
        metadata.level() <= log::Level::Warn
            && (t.starts_with("gpui") || t.starts_with("wgpu") || t.starts_with("onora"))
    }

    fn log(&self, record: &log::Record<'_>) {
        if self.enabled(record.metadata()) {
            eprintln!("[{} {}] {}", record.level(), record.target(), record.args());
        }
    }

    fn flush(&self) {}
}

static LOGGER: StderrLogger = StderrLogger;

fn main() {
    let _ = log::set_logger(&LOGGER);
    log::set_max_level(log::LevelFilter::Warn);
    gpui_platform::application().run(|cx: &mut App| {
        let _ = cx.text_system().add_fonts(vec![
            Cow::Borrowed(include_bytes!("../assets/fonts/Geist-Regular.ttf")),
            Cow::Borrowed(include_bytes!("../assets/fonts/Geist-Medium.ttf")),
            Cow::Borrowed(include_bytes!("../assets/fonts/Geist-SemiBold.ttf")),
            Cow::Borrowed(include_bytes!("../assets/fonts/Geist-Bold.ttf")),
            Cow::Borrowed(include_bytes!("../assets/fonts/GeistMono-Regular.ttf")),
            Cow::Borrowed(include_bytes!("../assets/fonts/GeistMono-Medium.ttf")),
        ]);
        cx.activate(true);
        let bounds = Bounds::centered(None, size(px(1180.0), px(740.0)), cx);
        let task = cx.open_window(
            WindowOptions {
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                titlebar: Some(gpui::TitlebarOptions {
                    title: Some(SharedString::from("Onora")),
                    ..Default::default()
                }),
                ..Default::default()
            },
            |_window, cx| cx.new(LauncherApp::new),
        );
        cx.spawn(async move |cx| {
            if let Err(err) = task.await {
                eprintln!("onora_launcher: failed to open window: {err:#}");
                let _ = cx.update(|cx| cx.quit());
            }
        })
        .detach();
    });
}
