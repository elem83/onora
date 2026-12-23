use image::{Rgb, RgbImage};
use onora_core::ipc::{self, IpcRequest};
use onora_core::project;
use onora_core::thumbnails;
use onora_core::{TemplateKind, XdgPaths};
use serde_json::{json, Value};
use std::fs;
use std::path::Path;
use std::process::{Command, Stdio};
use std::thread;
use std::time::Duration;
use tempfile::TempDir;

#[test]
fn daemon_ipc_queue_bakes_thumbnails_and_filters_since() {
    let tmp = TempDir::new().unwrap();
    let home = tmp.path().join("onora_home");
    let work = tmp.path().join("work");
    fs::create_dir_all(&work).unwrap();

    let paths = XdgPaths {
        config_dir: home.join("config"),
        data_dir: home.join("data"),
        state_dir: home.join("state"),
        cache_dir: home.join("cache"),
        runtime_dir: home.join("runtime"),
        override_home: Some(home.clone()),
    };
    paths.ensure_all().unwrap();

    let created = project::create_project(&paths, "ipc_demo", TemplateKind::Empty, &work).unwrap();
    let root = Path::new(&created.root);
    let sock = paths.daemon_socket(root);

    let bin = env!("CARGO_BIN_EXE_onora_daemon");
    let mut child = Command::new(bin)
        .arg("--project")
        .arg(root)
        .env("ONORA_HOME", &home)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .unwrap();

    let mut ready = false;
    for _ in 0..60 {
        if sock.exists()
            && ipc::send_request(
                &sock,
                &IpcRequest {
                    cmd: "ping".to_string(),
                    args: Value::Null,
                },
            )
            .map(|r| r.ok)
            .unwrap_or(false)
        {
            ready = true;
            break;
        }
        thread::sleep(Duration::from_millis(50));
    }
    assert!(ready, "daemon did not start in time");

    let status = ipc::send_request(
        &sock,
        &IpcRequest {
            cmd: "status".to_string(),
            args: Value::Null,
        },
    )
    .unwrap();
    assert!(status.ok);
    assert!(status.data.get("queue").is_some());
    let initial_seq = status.data["latest_seq"].as_u64().unwrap();

    let tex_path = root.join("assets/textures/async_test.png");
    let mut img = RgbImage::new(32, 32);
    for p in img.pixels_mut() {
        *p = Rgb([40, 180, 120]);
    }
    img.save(&tex_path).unwrap();

    let mut saw_updated = false;
    let mut saw_job_finished = false;
    for _ in 0..60 {
        let evs = ipc::send_request(
            &sock,
            &IpcRequest {
                cmd: "events".to_string(),
                args: json!({ "since": initial_seq }),
            },
        )
        .unwrap();
        assert!(evs.ok);
        for ev in evs.data["events"].as_array().unwrap() {
            let kind = ev["kind"].as_str().unwrap_or("");
            if kind == "asset_updated" {
                saw_updated = true;
            }
            if kind == "job_finished" && ev["detail"]["job"] == "bake_thumbs" {
                saw_job_finished = true;
            }
        }
        if saw_updated && saw_job_finished {
            break;
        }
        thread::sleep(Duration::from_millis(100));
    }
    assert!(saw_updated, "expected asset_updated event");
    assert!(saw_job_finished, "expected async bake_thumbs job_finished event");

    let info = ipc::send_request(
        &sock,
        &IpcRequest {
            cmd: "info".to_string(),
            args: json!({ "target": "assets/textures/async_test.png" }),
        },
    )
    .unwrap();
    assert!(info.ok);
    let guid = info.data["guid"].as_str().unwrap();
    let thumb = thumbnails::thumbnail_file(root, guid);
    assert!(thumb.exists(), "expected async thumbnail at {}", thumb.display());

    let stop = ipc::send_request(
        &sock,
        &IpcRequest {
            cmd: "stop".to_string(),
            args: Value::Null,
        },
    )
    .unwrap();
    assert!(stop.ok);
    let _ = child.wait();
    assert!(!sock.exists());
}
