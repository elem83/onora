use std::env;
use std::path::PathBuf;

fn main() {
    if env::var_os("CARGO_FEATURE_LINKED").is_none() {
        return;
    }
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR missing"));
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .expect("failed to resolve repo root");
    let build_dir = repo_root.join("build");
    println!("cargo:rustc-link-search=native={}", build_dir.display());
    println!("cargo:rustc-link-arg=-Wl,-rpath,{}", build_dir.display());
    println!("cargo:rerun-if-changed={}", build_dir.join("libonora_capi.so").display());

    #[cfg(unix)]
    if let Ok(profile) = env::var("PROFILE") {
        let target_shaders = repo_root.join("target").join(profile).join("shaders");
        let build_shaders = build_dir.join("shaders");
        if build_shaders.exists() && !target_shaders.exists() {
            let _ = std::os::unix::fs::symlink(&build_shaders, &target_shaders);
        }
    }
}
