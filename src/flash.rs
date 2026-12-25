use std::collections::HashSet;
use std::env;
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

#[cfg(windows)]
use std::os::windows::ffi::OsStrExt;

pub const DEFAULT_FLASH_VERSION: &str = "32.0.0.465";
const MACHINE_X86: u16 = 0x014C;
const MACHINE_X64: u16 = 0x8664;

#[derive(Debug, Clone)]
pub struct FlashInstall {
    pub path: Option<PathBuf>,
    pub version: String,
    pub source: String,
    pub hint: String,
}

impl FlashInstall {
    pub fn available(&self) -> bool {
        self.path.is_some()
    }
}

fn pe_machine(path: &Path) -> Option<u16> {
    let mut file = File::open(path).ok()?;
    let mut header = [0u8; 2];
    file.read_exact(&mut header).ok()?;
    if &header != b"MZ" {
        return None;
    }
    file.seek(SeekFrom::Start(0x3C)).ok()?;
    let mut offset_bytes = [0u8; 4];
    file.read_exact(&mut offset_bytes).ok()?;
    let offset = u32::from_le_bytes(offset_bytes) as u64;
    file.seek(SeekFrom::Start(offset)).ok()?;
    let mut signature = [0u8; 4];
    file.read_exact(&mut signature).ok()?;
    if &signature != b"PE\0\0" {
        return None;
    }
    let mut machine_bytes = [0u8; 2];
    file.read_exact(&mut machine_bytes).ok()?;
    Some(u16::from_le_bytes(machine_bytes))
}

fn expected_machine() -> u16 {
    if std::mem::size_of::<usize>() == 8 {
        MACHINE_X64
    } else {
        MACHINE_X86
    }
}

fn is_flash_filename(name: &str) -> bool {
    let lower = name.to_ascii_lowercase();
    lower.starts_with("pepflashplayer") && lower.ends_with(".dll")
}

fn collect_recursive(dir: &Path, depth: usize, max_depth: Option<usize>, out: &mut Vec<PathBuf>) {
    if max_depth.is_some_and(|limit| depth > limit) {
        return;
    }
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        let Ok(file_type) = entry.file_type() else {
            continue;
        };
        if file_type.is_dir() {
            collect_recursive(&path, depth + 1, max_depth, out);
        } else if file_type.is_file() {
            if let Some(name) = path.file_name().and_then(|n| n.to_str()) {
                if is_flash_filename(name) {
                    out.push(path);
                }
            }
        }
    }
}

fn glob_candidates(
    base: Option<&Path>,
    source: &str,
    depth: Option<(usize, usize)>,
    recursive: bool,
) -> Vec<(PathBuf, String)> {
    let Some(base) = base else {
        return Vec::new();
    };
    if !base.exists() {
        return Vec::new();
    }
    let mut found = Vec::new();
    if recursive {
        collect_recursive(base, 0, None, &mut found);
    } else if let Some((min_depth, max_depth)) = depth {
        if min_depth == 0 && max_depth == 0 {
            if let Ok(entries) = fs::read_dir(base) {
                for entry in entries.flatten() {
                    let path = entry.path();
                    if path.is_file() {
                        if let Some(name) = path.file_name().and_then(|n| n.to_str()) {
                            if is_flash_filename(name) {
                                found.push(path);
                            }
                        }
                    }
                }
            }
        } else {
            collect_exact_depth(base, 0, min_depth, max_depth, &mut found);
        }
    }
    found.sort_by(|a, b| {
        b.to_string_lossy()
            .to_lowercase()
            .cmp(&a.to_string_lossy().to_lowercase())
    });
    found
        .into_iter()
        .map(|path| (path, source.to_string()))
        .collect()
}

fn collect_exact_depth(
    dir: &Path,
    depth: usize,
    min_depth: usize,
    max_depth: usize,
    out: &mut Vec<PathBuf>,
) {
    if depth > max_depth {
        return;
    }
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        let Ok(file_type) = entry.file_type() else {
            continue;
        };
        if file_type.is_dir() {
            collect_exact_depth(&path, depth + 1, min_depth, max_depth, out);
        } else if file_type.is_file() && depth >= min_depth {
            if let Some(name) = path.file_name().and_then(|n| n.to_str()) {
                if is_flash_filename(name) {
                    out.push(path);
                }
            }
        }
    }
}

fn parse_four_groups_at(bytes: &[u8], start: usize) -> Option<String> {
    let mut groups = Vec::with_capacity(4);
    let mut index = start;
    for group in 0..4 {
        if group > 0 {
            if index >= bytes.len() || bytes[index] != b'_' {
                return None;
            }
            index += 1;
        }
        let begin = index;
        while index < bytes.len() && bytes[index].is_ascii_digit() {
            index += 1;
        }
        if index == begin {
            return None;
        }
        groups.push(String::from_utf8_lossy(&bytes[begin..index]).to_string());
    }
    Some(groups.join("."))
}

fn parse_pepflash_version(name_lower: &str) -> Option<String> {
    let marker = "pepflashplayer";
    let index = name_lower.find(marker)?;
    let mut rest = &name_lower[index + marker.len()..];
    if let Some(after) = rest.strip_prefix("64") {
        rest = after;
    }
    let rest = rest.strip_prefix('_')?;
    let bytes = rest.as_bytes();
    parse_four_groups_at(bytes, 0)
}

fn find_version_in_text(text: &str) -> Option<String> {
    let bytes = text.as_bytes();
    for start in 0..bytes.len() {
        if !bytes[start].is_ascii_digit() {
            continue;
        }
        if start > 0 && bytes[start - 1].is_ascii_digit() {
            continue;
        }
        if let Some(version) = parse_four_groups_at(bytes, start) {
            return Some(version);
        }
    }
    None
}

fn version_from(path: &Path) -> String {
    let name = path
        .file_name()
        .and_then(|name| name.to_str())
        .unwrap_or("");
    let lower = name.to_ascii_lowercase();
    if let Some(version) = parse_pepflash_version(&lower) {
        return version;
    }
    if let Some(version) = find_version_in_text(&path.to_string_lossy()) {
        return version;
    }
    DEFAULT_FLASH_VERSION.to_string()
}

fn push_glob(out: &mut Vec<(PathBuf, String)>, base: Option<&Path>, source: &str, recursive: bool) {
    out.extend(glob_candidates(base, source, None, recursive));
}

fn push_depths(
    out: &mut Vec<(PathBuf, String)>,
    base: Option<&Path>,
    source: &str,
    min_depth: usize,
    max_depth: usize,
) {
    out.extend(glob_candidates(
        base,
        source,
        Some((min_depth, max_depth)),
        false,
    ));
}

fn candidates(app_root: &Path) -> Vec<(PathBuf, String)> {
    let mut out = Vec::new();
    if let Some(override_path) = env::var_os("FLASH_PEPPER_DLL") {
        out.push((
            PathBuf::from(override_path),
            "环境变量 FLASH_PEPPER_DLL".to_string(),
        ));
    }

    push_glob(&mut out, Some(&app_root.join("pepperflash")), "程序目录 pepperflash", true);
    push_depths(&mut out, Some(app_root), "程序目录", 0, 0);

    let local = env::var_os("LOCALAPPDATA").map(PathBuf::from);
    let program_files = env::var_os("PROGRAMFILES").map(PathBuf::from);
    let program_files_x86 = env::var_os("PROGRAMFILES(X86)").map(PathBuf::from);
    let windir = env::var_os("WINDIR").map(PathBuf::from);
    let appdata = env::var_os("APPDATA").map(PathBuf::from);

    let chrome_roots = [
        local.as_ref().map(|p| p.join("Google/Chrome/Application")),
        program_files
            .as_ref()
            .map(|p| p.join("Google/Chrome/Application")),
        program_files_x86
            .as_ref()
            .map(|p| p.join("Google/Chrome/Application")),
    ];
    for root in &chrome_roots {
        push_glob(&mut out, root.as_deref(), "Google Chrome", true);
    }

    let chromium_roots = [
        local.as_ref().map(|p| p.join("Chromium/Application")),
        appdata.as_ref().map(|p| p.join("../Local/Chromium/Application")),
    ];
    for root in &chromium_roots {
        push_glob(&mut out, root.as_deref(), "Chromium", true);
    }

    let edge_roots = [
        program_files
            .as_ref()
            .map(|p| p.join("Microsoft/Edge/Application")),
        program_files_x86
            .as_ref()
            .map(|p| p.join("Microsoft/Edge/Application")),
    ];
    for root in &edge_roots {
        push_glob(&mut out, root.as_deref(), "Microsoft Edge", true);
    }

    let flash_roots = [
        windir.as_ref().map(|p| p.join("System32/Macromed/Flash")),
        windir.as_ref().map(|p| p.join("SysWOW64/Macromed/Flash")),
    ];
    for root in &flash_roots {
        push_depths(&mut out, root.as_deref(), "Adobe Flash Player", 0, 0);
    }

    let adobe_roots = [
        program_files.as_ref().map(|p| p.join("Adobe/Flash Player")),
        program_files_x86
            .as_ref()
            .map(|p| p.join("Adobe/Flash Player")),
    ];
    for root in &adobe_roots {
        push_glob(&mut out, root.as_deref(), "Adobe Flash Player", true);
    }

    let broad_roots = [
        appdata.as_ref().map(|p| (p.as_path(), "用户程序目录")),
        local.as_ref().map(|p| (p.as_path(), "用户程序目录")),
        program_files
            .as_ref()
            .map(|p| (p.as_path(), "Program Files")),
        program_files_x86
            .as_ref()
            .map(|p| (p.as_path(), "Program Files (x86)")),
    ];
    for item in &broad_roots {
        if let Some((root, label)) = item {
            push_depths(&mut out, Some(*root), label, 2, 2);
            push_depths(&mut out, Some(*root), label, 3, 3);
        }
    }

    out
}

pub fn find_pepper_flash(app_root: &Path) -> FlashInstall {
    let expected = expected_machine();
    let mut seen: HashSet<String> = HashSet::new();
    let mut hint = String::new();
    for (path, source) in candidates(app_root) {
        let key = path.to_string_lossy().to_lowercase();
        if !seen.insert(key) {
            continue;
        }
        match fs::metadata(&path) {
            Ok(meta) if meta.len() >= 500_000 => {}
            _ => continue,
        }
        let Some(machine) = pe_machine(&path) else {
            continue;
        };
        if machine != expected {
            if hint.is_empty() {
                let bits = if machine == MACHINE_X64 { "64" } else { "32" };
                let need = if expected == MACHINE_X64 { "64" } else { "32" };
                let name = path
                    .file_name()
                    .and_then(|n| n.to_str())
                    .unwrap_or_default();
                hint = format!("发现 {bits} 位 Flash（{name}），当前程序需要 {need} 位版本。");
            }
            continue;
        }
        return FlashInstall {
            version: version_from(&path),
            path: Some(path),
            source,
            hint: String::new(),
        };
    }
    FlashInstall {
        path: None,
        version: DEFAULT_FLASH_VERSION.to_string(),
        source: "未找到".to_string(),
        hint,
    }
}

#[cfg(windows)]
fn short_path(path: &str) -> String {
    extern "system" {
        fn GetShortPathNameW(
            long_path: *const u16,
            short_path: *mut u16,
            buffer_length: u32,
        ) -> u32;
    }
    let wide: Vec<u16> = std::ffi::OsStr::new(path)
        .encode_wide()
        .chain(std::iter::once(0))
        .collect();
    let mut buffer = vec![0u16; 32768];
    let length = unsafe { GetShortPathNameW(wide.as_ptr(), buffer.as_mut_ptr(), 32768) };
    if length == 0 {
        return path.to_string();
    }
    let end = buffer.iter().position(|&c| c == 0).unwrap_or(length as usize);
    String::from_utf16_lossy(&buffer[..end])
}

#[cfg(not(windows))]
fn short_path(path: &str) -> String {
    path.to_string()
}

fn space_free_path(path: &Path) -> String {
    let text = path.to_string_lossy().to_string();
    if !text.contains(' ') {
        return text;
    }
    short_path(&text)
}

pub fn chromium_flags(flash: &FlashInstall) -> Vec<String> {
    let Some(path) = &flash.path else {
        return Vec::new();
    };
    let mut text = space_free_path(path);
    if text.contains(' ') {
        text = format!("\"{text}\"");
    }
    vec![
        format!("--ppapi-flash-path={text}"),
        format!("--ppapi-flash-version={}", flash.version),
        "--allow-outdated-plugins".to_string(),
        "--disable-features=FlashDeprecationWarning".to_string(),
    ]
}

pub fn configure_environment(flash: &FlashInstall) {
    let mut parts = Vec::new();
    if let Ok(existing) = env::var("QTWEBENGINE_CHROMIUM_FLAGS") {
        let trimmed = existing.trim().to_string();
        if !trimmed.is_empty() {
            parts.push(trimmed);
        }
    }
    parts.extend(chromium_flags(flash));
    if !parts.is_empty() {
        env::set_var("QTWEBENGINE_CHROMIUM_FLAGS", parts.join(" "));
    }
}
