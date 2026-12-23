use onora_core::assets;
use onora_core::install::{self, InstallOptions};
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
fn installs_quixel_folder_and_generates_material() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("onora_home"));
    let work = tmp.path().join("work");
    fs::create_dir_all(&work).unwrap();

    let created = project::create_project(&paths, "room", TemplateKind::BookOfDead, &work).unwrap();
    let root = Path::new(&created.root);

    let pack_src = tmp.path().join("concrete_wall_ab12cd");
    fs::create_dir_all(&pack_src).unwrap();
    fs::write(pack_src.join("wall_Albedo.jpg"), b"albedo").unwrap();
    fs::write(pack_src.join("wall_Normal.jpg"), b"normal").unwrap();
    fs::write(pack_src.join("wall_Roughness.jpg"), b"rough").unwrap();
    fs::write(pack_src.join("wall_AO.jpg"), b"ao").unwrap();
    fs::write(pack_src.join("wall.glb"), b"glb").unwrap();
    fs::write(pack_src.join("LICENSE.txt"), b"Quixel License").unwrap();

    let report = install::install_source(root, &pack_src, &InstallOptions::default()).unwrap();
    assert_eq!(report.pack_name, "concrete_wall_ab12cd");
    assert_eq!(report.collection, "concrete");
    assert!(report.tags.contains(&"quixel".to_string()));
    assert!(report.tags.contains(&"concrete".to_string()));
    assert_eq!(report.generated_materials.len(), 1);
    assert!(report.license.is_some());
    assert!(root.join("assets/packs/concrete_wall_ab12cd/wall_Albedo.jpg").exists());
    let mat_json_path = root.join("assets/materials/concrete_wall_ab12cd.material.json");
    assert!(mat_json_path.exists());
    let mat_json: serde_json::Value =
        serde_json::from_str(&fs::read_to_string(&mat_json_path).unwrap()).unwrap();
    assert_eq!(mat_json["name"], "concrete_wall_ab12cd");
    assert_eq!(mat_json["graph"]["version"], 2);
    assert!(mat_json["graph"]["nodes"].as_array().unwrap().len() >= 4);
    assert!(mat_json["graph"]["edges"]
        .as_array()
        .unwrap()
        .iter()
        .any(|e| e["toGuid"] == 0 && e["toPin"] == "BaseColor"));

    let mat_meta = assets::load_meta(&assets::meta_path_for(
        &root.join("assets/materials/concrete_wall_ab12cd.material.json"),
    ))
    .unwrap();
    assert_eq!(mat_meta.collection, "concrete");
    assert!(mat_meta.origin.is_some());
    assert!(mat_meta.license.is_some());

    let reg = AssetRegistry::open(root).unwrap();
    let validation = reg.validate(root).unwrap();
    assert!(validation.ok);
    assert_eq!(validation.error_count, 0);

    let found = reg.find("type:material tag:quixel tag:concrete").unwrap();
    assert_eq!(found.len(), 1);
}
