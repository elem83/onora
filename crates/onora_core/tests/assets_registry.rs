use onora_core::assets::{self, AssetType};
use onora_core::project;
use onora_core::registry::AssetRegistry;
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
fn scan_rebuild_sort_and_find() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("onora_home"));
    let parent = tmp.path().join("work");
    fs::create_dir_all(&parent).unwrap();

    let created = project::create_project(&paths, "lab", TemplateKind::Empty, &parent).unwrap();
    let root = Path::new(&created.root);

    let reg = AssetRegistry::open(root).unwrap();
    let scan = reg.scan_project(root).unwrap();
    assert_eq!(scan.scanned_files, 2);
    assert_eq!(scan.created_metas, 2);
    assert_eq!(scan.errors, 0);

    let mat = reg.info("assets/materials/default.material.json").unwrap();
    let original_guid = mat.guid.clone();
    drop(reg);

    fs::remove_file(project::project_registry_path(root)).unwrap();
    let rebuilt = AssetRegistry::open(root).unwrap();
    let rescan = rebuilt.scan_project(root).unwrap();
    assert_eq!(rescan.scanned_files, 2);
    assert_eq!(rescan.created_metas, 0);

    let mat_after = rebuilt.info("assets/materials/default.material.json").unwrap();
    assert_eq!(mat_after.guid, original_guid);

    let sorted = rebuilt
        .sort_asset(
            root,
            &original_guid,
            "concrete",
            &["quixel".to_string(), "wall".to_string()],
        )
        .unwrap();
    assert_eq!(sorted.collection, "concrete");
    assert!(sorted.tags.contains(&"quixel".to_string()));

    let hits = rebuilt.find("type:material tag:quixel collection:concrete").unwrap();
    assert_eq!(hits.len(), 1);
    assert_eq!(hits[0].guid, original_guid);
}

#[test]
fn detects_missing_ref_and_duplicate_guid() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("onora_home"));
    let parent = tmp.path().join("work");
    fs::create_dir_all(&parent).unwrap();

    let created = project::create_project(&paths, "diag", TemplateKind::Empty, &parent).unwrap();
    let root = Path::new(&created.root);

    let bad_mat = root.join("assets/materials/broken.material.json");
    fs::write(
        &bad_mat,
        r#"{ "version": 1, "name": "broken", "baseColorTexture": "assets/textures/nope.png" }"#,
    )
    .unwrap();

    let reg = AssetRegistry::open(root).unwrap();
    let report = reg.validate(root).unwrap();
    assert!(!report.ok);
    assert!(report
        .diagnostics
        .iter()
        .any(|d| d.code == "missing_reference" && d.message.contains("nope.png")));

    let default_meta_path = assets::meta_path_for(&root.join("assets/materials/default.material.json"));
    let broken_meta_path = assets::meta_path_for(&bad_mat);
    let default_meta = assets::load_meta(&default_meta_path).unwrap();
    let mut broken_meta = assets::load_meta(&broken_meta_path).unwrap();
    broken_meta.guid = default_meta.guid;
    assets::save_meta(&broken_meta_path, &broken_meta).unwrap();

    let dup_report = reg.validate(root).unwrap();
    assert!(!dup_report.ok);
    assert!(dup_report.diagnostics.iter().any(|d| d.code == "duplicate_guid"));
}

#[test]
fn cache_key_changes_with_source_or_recipe() {
    let mut meta = assets::AssetMeta::new(AssetType::Texture);
    let k1 = assets::compute_cache_key("hash_a", &meta);
    let k2 = assets::compute_cache_key("hash_b", &meta);
    assert_ne!(k1, k2);

    meta.recipe_version = 2;
    let k3 = assets::compute_cache_key("hash_a", &meta);
    assert_ne!(k1, k3);
}

#[test]
fn incremental_update_paths_and_used_by() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("onora_home"));
    let parent = tmp.path().join("work");
    fs::create_dir_all(&parent).unwrap();

    let created = project::create_project(&paths, "inc", TemplateKind::Empty, &parent).unwrap();
    let root = Path::new(&created.root);

    let reg = AssetRegistry::open(root).unwrap();
    reg.scan_project(root).unwrap();

    let tex_rel = "assets/textures/wall_albedo.png".to_string();
    let mat_rel = "assets/materials/wall.material.json".to_string();
    fs::write(root.join(&tex_rel), b"png").unwrap();
    fs::write(
        root.join(&mat_rel),
        r#"{ "name": "wall", "graph": { "version": 2, "nodes": [ { "guid": 1, "type": "TextureSampleParameter2D", "texture": "assets/textures/wall_albedo.png" } ], "edges": [] } }"#,
    )
    .unwrap();

    let inc = reg.update_paths(root, &[tex_rel.clone(), mat_rel.clone()]).unwrap();
    assert_eq!(inc.scanned_files, 2);
    assert_eq!(inc.created_metas, 2);
    assert_eq!(inc.errors, 0);

    let tex_info = reg.info(&tex_rel).unwrap();
    let expected_thumb = format!(".onora/thumbnails/{}.png", tex_info.guid);
    assert_eq!(tex_info.thumbnail_path.as_deref(), Some(expected_thumb.as_str()));
    assert!(tex_info.used_by.contains(&mat_rel));

    fs::remove_file(root.join(&mat_rel)).unwrap();
    let rm = reg.update_paths(root, &[mat_rel.clone()]).unwrap();
    assert_eq!(rm.removed_stale, 1);
    assert!(reg.info(&mat_rel).is_err());
    let tex_after = reg.info(&tex_rel).unwrap();
    assert!(tex_after.used_by.is_empty());
}
