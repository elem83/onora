use clap::{Args, Parser, Subcommand};
use std::path::PathBuf;

#[derive(Debug, Parser)]
#[command(
    name = "onora",
    version,
    about = "Onora launcher, project manager, and pipeline CLI"
)]
pub struct Cli {
    #[arg(long, global = true, help = "Emit machine-readable JSON output")]
    pub json: bool,

    #[command(subcommand)]
    pub command: Option<Command>,
}

#[derive(Debug, Subcommand)]
pub enum Command {
    #[command(about = "Create a new Onora project from a template")]
    New {
        name: String,
        #[arg(long, default_value = "empty", help = "Template: empty | book-of-dead")]
        template: String,
        #[arg(long, default_value = ".", help = "Parent directory for the new project")]
        path: PathBuf,
    },

    #[command(about = "Open a project in Onora")]
    Open {
        project: String,
        #[arg(long, help = "Launch the Onora editor")]
        editor: bool,
        #[arg(long, help = "Open a shell inside the project directory")]
        shell: bool,
        #[arg(long, help = "Open the project folder in the system file manager")]
        folder: bool,
    },

    #[command(about = "Manage registered Onora projects")]
    Projects {
        #[command(subcommand)]
        action: ProjectsAction,
    },

    #[command(about = "Check toolchain, GPU, paths, permissions, disk, and cache")]
    Doctor {
        #[arg(long, help = "Project path or name to inspect")]
        project: Option<String>,
        #[arg(long, help = "Attempt to create missing directories and repair project metadata")]
        fix: bool,
    },

    #[command(about = "Inspect or modify user settings")]
    Settings {
        #[command(subcommand)]
        action: SettingsAction,
    },

    #[command(about = "Inspect or select engine versions")]
    Engine {
        #[command(subcommand)]
        action: EngineAction,
    },

    #[command(about = "Manage derived asset cache")]
    Cache {
        #[command(subcommand)]
        action: CacheAction,
    },

    #[command(about = "Cook project assets using onora_cook")]
    Cook(CookArgs),

    #[command(about = "Run the standalone game runtime for a project")]
    Run {
        #[arg(long)]
        project: Option<String>,
        #[arg(long)]
        scene: Option<String>,
        #[arg(long)]
        now: bool,
    },

    #[command(about = "Control the per-project asset daemon")]
    Daemon {
        #[command(subcommand)]
        action: DaemonAction,
    },

    #[command(about = "Browse and import assets from external library folders")]
    Library {
        #[command(subcommand)]
        action: LibraryAction,
    },

    #[command(about = "Inspect and manage project assets")]
    Assets {
        #[command(subcommand)]
        action: AssetsAction,
    },

    #[command(about = "Authenticate and browse your Fab/Quixel library")]
    Fab {
        #[command(subcommand)]
        action: FabAction,
    },
}

#[derive(Debug, Subcommand)]
pub enum ProjectsAction {
    List,
    Info {
        project: Option<String>,
    },
    Duplicate {
        project: String,
        new_name: String,
    },
    Archive {
        project: String,
    },
    Remove {
        project: String,
    },
    Repair {
        project: Option<String>,
    },
}

#[derive(Debug, Subcommand)]
pub enum SettingsAction {
    List,
    Get { key: String },
    Set { key: String, value: String },
}

#[derive(Debug, Subcommand)]
pub enum EngineAction {
    List,
    Use { version: String },
}

#[derive(Debug, Subcommand)]
pub enum CacheAction {
    Info {
        #[arg(long)]
        project: Option<String>,
    },
    Verify {
        #[arg(long)]
        project: Option<String>,
    },
    Gc {
        #[arg(long)]
        project: Option<String>,
        #[arg(long, default_value_t = 30)]
        max_age_days: i32,
        #[arg(long)]
        dry_run: bool,
    },
}

#[derive(Debug, Args)]
pub struct CookArgs {
    #[arg(long)]
    pub project: Option<String>,
    #[arg(long)]
    pub scene: Option<String>,
    #[arg(long)]
    pub all: bool,
    #[arg(long)]
    pub max_size: Option<u32>,
    #[arg(long)]
    pub prune_days: Option<i32>,
    #[arg(long, short)]
    pub verbose: bool,
}

#[derive(Debug, Subcommand)]
pub enum DaemonAction {
    Status {
        #[arg(long)]
        project: Option<String>,
    },
    Start {
        #[arg(long)]
        project: Option<String>,
    },
    Stop {
        #[arg(long)]
        project: Option<String>,
    },
    Events {
        #[arg(long)]
        project: Option<String>,
    },
}

#[derive(Debug, Subcommand)]
pub enum AssetsAction {
    List {
        #[arg(long)]
        project: Option<String>,
    },
    Find {
        query: String,
        #[arg(long)]
        project: Option<String>,
    },
    Info {
        target: String,
        #[arg(long)]
        project: Option<String>,
    },
    Scan {
        #[arg(long)]
        project: Option<String>,
    },
    Validate {
        #[arg(long)]
        project: Option<String>,
    },
    Sort {
        target: String,
        #[arg(long)]
        collection: String,
        #[arg(long = "tag")]
        tags: Vec<String>,
        #[arg(long)]
        project: Option<String>,
    },
    Install {
        source: PathBuf,
        #[arg(long)]
        pack: Option<String>,
        #[arg(long)]
        collection: Option<String>,
        #[arg(long = "tag")]
        tags: Vec<String>,
        #[arg(long)]
        origin: Option<String>,
        #[arg(long)]
        license: Option<String>,
        #[arg(long)]
        project: Option<String>,
    },
    Thumbs {
        #[arg(long)]
        force: bool,
        #[arg(long)]
        project: Option<String>,
    },
}

#[derive(Debug, Subcommand)]
pub enum LibraryAction {
    #[command(about = "List configured library roots and discovered assets")]
    List {
        #[arg(long = "type")]
        asset_type: Option<String>,
    },
    #[command(about = "Add an external asset folder to the library paths")]
    Add { path: PathBuf },
    #[command(about = "Remove an external asset folder from the library paths")]
    Remove { path: String },
    #[command(about = "Search library assets")]
    Find {
        query: Option<String>,
        #[arg(long = "type")]
        asset_type: Option<String>,
        #[arg(long)]
        root: Option<String>,
    },
    #[command(about = "Copy a library asset into the active project")]
    Import {
        target: String,
        #[arg(long)]
        name: Option<String>,
        #[arg(long)]
        collection: Option<String>,
        #[arg(long = "tag")]
        tags: Vec<String>,
        #[arg(long)]
        project: Option<String>,
    },
}

#[derive(Debug, Subcommand)]
pub enum FabAction {
    AuthUrl,
    Login {
        #[arg(long, help = "Authorization code from Epic/Fab browser login")]
        code: String,
    },
    Whoami,
    List,
    Search {
        query: String,
    },
    Catalog {
        query: String,
        #[arg(long)]
        free: bool,
        #[arg(long, default_value_t = 20)]
        count: u32,
    },
    Formats {
        listing_uid: String,
    },
    Claim {
        listing_uid: String,
    },
    Install {
        target: String,
        #[arg(long)]
        format: Option<String>,
        #[arg(long)]
        pack: Option<String>,
        #[arg(long)]
        collection: Option<String>,
        #[arg(long = "tag")]
        tags: Vec<String>,
        #[arg(long)]
        project: Option<String>,
    },
    Logout,
}
