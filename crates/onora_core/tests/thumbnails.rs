use image::{Rgb, RgbImage};
use onora_core::project;
use onora_core::registry::AssetRegistry;
use onora_core::thumbnails;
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
fn bakes_real_png_thumbnails_for_textures_and_materials() {
    let tmp = TempDir::new().unwrap();
    let paths = test_paths(&tmp.path().join("onora_home"));
    let parent = tmp.path().join("work");
    fs::create_dir_all(&parent).unwrap();

    let created = project::create_project(&paths, "thumbs", TemplateKind::Empty, &parent).unwrap();
    let root = Path::new(&created.root);

    let tex_path = root.join("assets/textures/brick_albedo.png");
    let mut img = RgbImage::new(64, 64);
    for p in img.pixels_mut() {
        *p = Rgb([180, 90, 60]);
    }
    img.save(&tex_path).unwrap();

    let mat_path = root.join("assets/materials/brick.material.json");
    fs::write(
        &mat_path,
        r#"{
          "name": "brick",
          "graph": {
            "version": 2,
            "nodes": [
              { "guid": 1, "type": "TextureSampleParameter2D", "parameter": "base_color_map", "srgb": true, "texture": "assets/textures/brick_albedo.png" }
            ],
            "edges": [
              { "fromGuid": 1, "fromPin": "RGB", "toGuid": 0, "toPin": "BaseColor" }
            ]
          }
        }"#,
    )
    .unwrap();

    let reg = AssetRegistry::open(root).unwrap();
    reg.scan_project(root).unwrap();
    let tex_rec = reg.info("assets/textures/brick_albedo.png").unwrap();
    let mat_rec = reg.info("assets/materials/brick.material.json").unwrap();

    let settings = onora_core::settings::UserSettings::default();
    let report = thumbnails::bake_project_thumbnails(root, &settings, false).unwrap();
    assert_eq!(report.failed, 0);
    assert_eq!(report.baked, 2);

    let tex_thumb = thumbnails::thumbnail_file(root, &tex_rec.guid);
    let mat_thumb = thumbnails::thumbnail_file(root, &mat_rec.guid);
    let tex_bytes = fs::read(&tex_thumb).unwrap();
    let mat_bytes = fs::read(&mat_thumb).unwrap();
    assert_eq!(&tex_bytes[..4], b"\x89PNG");
    assert_eq!(&mat_bytes[..4], b"\x89PNG");

    let second = thumbnails::bake_project_thumbnails(root, &settings, false).unwrap();
    assert_eq!(second.baked, 0);
    assert_eq!(second.failed, 0);
}
