use onora_core::cache;
use onora_core::doctor;
use onora_core::project;
use onora_core::settings::UserSettings;
use onora_core::{TemplateKind, XdgPaths};
use std::fs;
use std::path::Path;
use tempfile::TempDir;

fn test_paths(home: &Path) -> XdgPaths {
    XdgPaths {
        config_dir: home.join("config"),
        data_dir: home.join("data"),
        state_dir: home.join("state"),
        cache_dir: home.join("cache"),
        runtime_dir: home.join("runtime"),
        override_home: Some(home.to_path_buf()),
    }
}

#[test]
fn create_list_info_duplicate_archive_repair() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("onora_home"));
    let projects_root = tmp.path().join("projects");
    fs::create_dir_all(&projects_root).unwrap();

    let created = project::create_project(&paths, "demo", TemplateKind::BookOfDead, &projects_root)
        .expect("create project");
    let demo_root = Path::new(&created.root);
    assert!(demo_root.join(".onora/project.json").exists());
    assert!(demo_root.join(".onora/collections.json").exists());
    assert!(demo_root.join("assets/scenes/main.scene.json").exists());
    assert!(demo_root.join("assets/materials/default.material.json").exists());
    assert!(demo_root.join("README.md").exists());

    let listed = project::list_projects(&paths).unwrap();
    assert_eq!(listed.len(), 1);
    assert_eq!(listed[0].name, "demo");
    assert_eq!(listed[0].scene_count, 1);
    assert_eq!(listed[0].health, "ok");

    let info = project::project_info(&paths, demo_root).unwrap();
    assert_eq!(info.health, "ok");
    assert!(info.issues.is_empty());

    let dup = project::duplicate_project(&paths, demo_root, "demo_copy").unwrap();
    assert_ne!(dup.manifest.id, created.manifest.id);
    assert_eq!(dup.manifest.name, "demo_copy");

    fs::remove_dir_all(demo_root.join(".onora/recipes")).unwrap();
    let broken_info = project::project_info(&paths, demo_root).unwrap();
    assert_eq!(broken_info.health, "warn");
    assert!(!broken_info.issues.is_empty());

    let repaired = project::repair_project(&paths, demo_root).unwrap();
    assert!(repaired.ok);
    assert!(demo_root.join(".onora/recipes").exists());

    let archived = project::archive_project(&paths, "demo_copy").unwrap();
    assert!(archived.archived);
}

#[test]
fn settings_roundtrip_and_validation() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("home"));
    paths.ensure_all().unwrap();

    let mut s = UserSettings::load(&paths).unwrap();
    assert_eq!(s.default_template, "empty");
    s.set("default_template", "book-of-dead").unwrap();
    s.set("max_texture_size", "4096").unwrap();
    s.save(&paths).unwrap();

    let reloaded = UserSettings::load(&paths).unwrap();
    assert_eq!(reloaded.default_template, "book-of-dead");
    assert_eq!(reloaded.max_texture_size, 4096);
    assert!(reloaded.get("unknown_key").is_err());

    let mut bad = reloaded;
    assert!(bad.set("default_template", "nope").is_err());
    assert!(bad.set("max_texture_size", "0").is_err());
}

#[test]
fn doctor_fix_and_cache_gc() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("home"));
    let settings = UserSettings::default();

    let before = doctor::run(&paths, &settings, None, false).unwrap();
    assert!(before.checks.iter().any(|c| c.id == "xdg.config" && c.status != doctor::CheckStatus::Ok));

    let after = doctor::run(&paths, &settings, None, true).unwrap();
    assert!(after.ok);
    assert!(after.summary.fixed >= 5);

    let proj_parent = tmp.path().join("work");
    fs::create_dir_all(&proj_parent).unwrap();
    let created = project::create_project(&paths, "room", TemplateKind::Empty, &proj_parent).unwrap();
    let proj_root = Path::new(&created.root);
    let cache_file = project::project_cache_dir(proj_root).join("blob.bin");
    fs::write(&cache_file, b"abc123").unwrap();

    let cinfo = cache::info(proj_root);
    assert_eq!(cinfo.cache_files, 1);
    assert_eq!(cinfo.cache_bytes, 6);

    let verified = cache::verify(proj_root);
    assert!(verified.ok);

    let dry = cache::gc(proj_root, 0, true).unwrap();
    assert_eq!(dry.removed_files, 1);
    assert!(cache_file.exists());

    let real = cache::gc(proj_root, 0, false).unwrap();
    assert_eq!(real.removed_files, 1);
    assert!(!cache_file.exists());
}
