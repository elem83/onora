pub mod assets;
pub mod cache;
pub mod doctor;
pub mod errors;
pub mod install;
pub mod library;
pub mod ipc;
pub mod paths;
pub mod project;
pub mod registry;
pub mod settings;
pub mod template;
pub mod thumbnails;
pub mod toolchain;

pub use errors::{OnoraError, Result};
pub use paths::XdgPaths;
pub use project::{ProjectInfo, ProjectManifest, ProjectSummary};
pub use settings::UserSettings;
pub use template::TemplateKind;

pub const ENGINE_VERSION: &str = env!("CARGO_PKG_VERSION");
pub const SCHEMA_VERSION: u32 = 1;
