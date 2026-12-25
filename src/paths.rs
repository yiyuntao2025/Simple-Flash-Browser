use std::env;
use std::path::PathBuf;

pub fn app_root() -> PathBuf {
    if let Ok(root) = env::var("FLASHBROWSER_ROOT") {
        let path = PathBuf::from(root);
        if path.exists() {
            return path;
        }
    }

    if let Ok(exe) = env::current_exe() {
        if let Some(dir) = exe.parent() {
            if dir.join("assets").is_dir() {
                return dir.to_path_buf();
            }
        }
    }

    let manifest = PathBuf::from(env!("CARGO_MANIFEST_DIR"));
    if manifest.join("assets").is_dir() {
        return manifest;
    }

    env::current_exe()
        .ok()
        .and_then(|exe| exe.parent().map(PathBuf::from))
        .unwrap_or_else(|| PathBuf::from("."))
}
