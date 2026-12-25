mod flash;
mod paths;
mod ruffle;
mod search;
mod server;

use std::env;
use std::ffi::{c_char, CString};

extern "C" {
    fn fb_run_app(
        base: *const c_char,
        port: i32,
        token: *const c_char,
        ruffle_script: *const c_char,
        app_root: *const c_char,
        flash_available: i32,
        version: *const c_char,
        flash_path: *const c_char,
        source: *const c_char,
        hint: *const c_char,
    ) -> i32;
}

fn to_cstring(text: &str) -> CString {
    CString::new(text).unwrap_or_else(|_| CString::new("").unwrap())
}

fn main() {
    let root = paths::app_root();
    let flash = flash::find_pepper_flash(&root);
    flash::configure_environment(&flash);

    if env::var_os("QT_SCALE_FACTOR_ROUNDING_POLICY").is_none() {
        env::set_var("QT_SCALE_FACTOR_ROUNDING_POLICY", "PassThrough");
    }

    let mut server = match server::AssetServer::new(&root.join("assets")) {
        Ok(server) => server,
        Err(error) => {
            eprintln!("failed to start asset server: {error}");
            std::process::exit(1);
        }
    };
    let base = server.base();
    let token = server.token().to_string();
    let port = server.port() as i32;
    let ruffle_script = ruffle::bootstrap_script(server.port(), &base);

    let base_c = to_cstring(&base);
    let token_c = to_cstring(&token);
    let ruffle_c = to_cstring(&ruffle_script);
    let root_c = to_cstring(&root.to_string_lossy());
    let version_c = to_cstring(&flash.version);
    let path_c = to_cstring(
        &flash
            .path
            .as_ref()
            .map(|path| path.to_string_lossy().to_string())
            .unwrap_or_default(),
    );
    let source_c = to_cstring(&flash.source);
    let hint_c = to_cstring(&flash.hint);

    let code = unsafe {
        fb_run_app(
            base_c.as_ptr(),
            port,
            token_c.as_ptr(),
            ruffle_c.as_ptr(),
            root_c.as_ptr(),
            i32::from(flash.available()),
            version_c.as_ptr(),
            path_c.as_ptr(),
            source_c.as_ptr(),
            hint_c.as_ptr(),
        )
    };

    server.stop();
    std::process::exit(code);
}
