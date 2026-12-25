use std::env;
use std::path::PathBuf;
use std::process::Command;

fn main() {
    println!("cargo:rerun-if-changed=cpp/qt_shell.cpp");
    println!("cargo:rerun-if-changed=cpp/chrome_bridge.h");
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=QTDIR");

    let qt = env::var("QTDIR")
        .map(PathBuf::from)
        .ok()
        .filter(|path| path.exists())
        .or_else(|| {
            let candidates = [
                PathBuf::from(r"D:\Qt\5.15.2\msvc2019_64"),
                PathBuf::from(r"C:\Qt\5.15.2\msvc2019_64"),
            ];
            candidates.into_iter().find(|path| path.exists())
        })
        .expect("Qt 5.15.2 SDK not found; set QTDIR to the Qt 5.15.2 msvc2019_64 directory");

    let include = qt.join("include");
    let lib = qt.join("lib");
    let bin = qt.join("bin");

    let out_dir = PathBuf::from(env::var("OUT_DIR").expect("OUT_DIR not set"));
    let moc_out = out_dir.join("moc_chrome_bridge.cpp");
    let moc = bin.join("moc.exe");
    let status = Command::new(&moc)
        .arg("-I")
        .arg("cpp")
        .arg("cpp/chrome_bridge.h")
        .arg("-o")
        .arg(&moc_out)
        .status()
        .expect("failed to run Qt moc");
    if !status.success() {
        panic!("Qt moc failed with status {status}");
    }

    let mut build = cc::Build::new();
    build
        .cpp(true)
        .std("c++17")
        .file("cpp/qt_shell.cpp")
        .file(&moc_out)
        .include("cpp")
        .include(&include)
        .define("UNICODE", None)
        .define("_UNICODE", None)
        .define("NOMINMAX", None)
        .define("WIN32_LEAN_AND_MEAN", None)
        .define("QT_NO_DEBUG", None)
        .flag_if_supported("/utf-8")
        .flag_if_supported("/EHsc")
        .flag_if_supported("/permissive-");

    for module in [
        "QtCore",
        "QtGui",
        "QtWidgets",
        "QtNetwork",
        "QtWebChannel",
        "QtWebEngineCore",
        "QtWebEngineWidgets",
    ] {
        build.include(include.join(module));
    }

    build.compile("qt_shell");

    println!("cargo:rustc-link-search=native={}", lib.display());
    for library in [
        "Qt5WebEngineWidgets",
        "Qt5WebEngineCore",
        "Qt5WebChannel",
        "Qt5Widgets",
        "Qt5Gui",
        "Qt5Network",
        "Qt5Core",
    ] {
        println!("cargo:rustc-link-lib=dylib={library}");
    }
}
