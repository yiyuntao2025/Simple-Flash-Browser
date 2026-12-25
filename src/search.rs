use std::ffi::{c_char, CStr, CString};

pub const DEFAULT_SEARCH_ENGINE: &str = "bing";

pub fn normalize_engine(name: Option<&str>) -> &'static str {
    match name {
        Some("baidu") => "baidu",
        Some("google") => "google",
        Some("bing") => "bing",
        _ => DEFAULT_SEARCH_ENGINE,
    }
}

#[cfg(test)]
pub fn engine_label(name: Option<&str>) -> &'static str {
    match normalize_engine(name) {
        "baidu" => "百度",
        "google" => "Google",
        _ => "Bing",
    }
}

fn search_template(engine: &str) -> &'static str {
    match normalize_engine(Some(engine)) {
        "baidu" => "https://www.baidu.com/s?wd={query}",
        "google" => "https://www.google.com/search?q={query}",
        _ => "https://www.bing.com/search?q={query}",
    }
}

fn quote_plus(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for byte in text.as_bytes() {
        match *byte {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'_' | b'.' | b'-' | b'~' => {
                out.push(*byte as char);
            }
            b' ' => out.push('+'),
            other => {
                out.push('%');
                out.push_str(&format!("{:02X}", other));
            }
        }
    }
    out
}

pub fn build_search_url(query: &str, engine: &str) -> String {
    search_template(engine).replace("{query}", &quote_plus(query.trim()))
}

pub fn is_windows_path(text: &str) -> bool {
    let bytes = text.as_bytes();
    if bytes.len() >= 3
        && bytes[0].is_ascii_alphabetic()
        && bytes[1] == b':'
        && (bytes[2] == b'\\' || bytes[2] == b'/')
    {
        return true;
    }
    text.starts_with("\\\\")
}

fn is_ipv4(host: &str) -> bool {
    let candidate = host.split(':').next().unwrap_or("");
    let parts: Vec<&str> = candidate.split('.').collect();
    if parts.len() != 4 {
        return false;
    }
    parts.iter().all(|part| {
        !part.is_empty()
            && part.bytes().all(|b| b.is_ascii_digit())
            && part.parse::<u32>().is_ok_and(|value| value <= 255)
    })
}

fn has_scheme_prefix(value: &str) -> bool {
    let Some(index) = value.find("://") else {
        return false;
    };
    let scheme = &value[..index];
    let mut chars = scheme.chars();
    match chars.next() {
        Some(first) if first.is_ascii_alphabetic() => {}
        _ => return false,
    }
    chars.all(|c| c.is_ascii_alphanumeric() || c == '+' || c == '-' || c == '.')
}

fn has_named_scheme(value: &str) -> bool {
    let Some(index) = value.find(':') else {
        return false;
    };
    let scheme = value[..index].to_ascii_lowercase();
    matches!(
        scheme.as_str(),
        "http" | "https" | "ftp" | "file" | "about" | "data" | "mailto" | "view-source"
    )
}

fn is_localhost(host: &str) -> bool {
    let lower = host.to_ascii_lowercase();
    if lower == "localhost" {
        return true;
    }
    lower
        .strip_prefix("localhost:")
        .is_some_and(|port| !port.is_empty() && port.bytes().all(|b| b.is_ascii_digit()))
}

fn is_host_port(host: &str) -> bool {
    let Some((name, port)) = host.split_once(':') else {
        return false;
    };
    !name.is_empty()
        && !name
            .chars()
            .any(|c| c.is_whitespace() || c == '/' || c == ':')
        && !port.is_empty()
        && port.bytes().all(|b| b.is_ascii_digit())
}

fn is_numeric_host(host: &str) -> bool {
    let parts: Vec<&str> = host.split('.').collect();
    !parts.is_empty()
        && parts
            .iter()
            .all(|part| !part.is_empty() && part.bytes().all(|b| b.is_ascii_digit()))
}

fn is_domain_host(host: &str) -> bool {
    let trimmed = host.strip_suffix('.').unwrap_or(host);
    let parts: Vec<&str> = trimmed.split('.').collect();
    if parts.len() < 2 {
        return false;
    }
    parts.iter().all(|part| {
        !part.is_empty()
            && !part
                .chars()
                .any(|c| c.is_whitespace() || c == '/' || c == ':')
    })
}

pub fn looks_like_url(text: &str) -> bool {
    let value = text.trim();
    if value.is_empty() {
        return false;
    }
    if has_scheme_prefix(value) {
        return true;
    }
    if has_named_scheme(value) {
        return true;
    }
    if is_windows_path(value) {
        return true;
    }

    let host_part = value
        .split(|c| c == '/' || c == '?' || c == '#' || c == '\\')
        .next()
        .unwrap_or("");
    let host = match host_part.rsplit_once('@') {
        Some((_, after)) => after,
        None => host_part,
    };
    if host.is_empty() {
        return false;
    }
    if host.starts_with('[') {
        return true;
    }
    if is_localhost(host) {
        return true;
    }
    if is_ipv4(host) {
        return true;
    }
    if is_host_port(host) {
        return true;
    }
    if is_numeric_host(host) {
        return false;
    }
    is_domain_host(host)
}

fn c_str_to_string(ptr: *const c_char) -> String {
    if ptr.is_null() {
        return String::new();
    }
    unsafe { CStr::from_ptr(ptr) }
        .to_str()
        .unwrap_or("")
        .to_string()
}

#[no_mangle]
pub extern "C" fn fb_build_search_url(query: *const c_char, engine: *const c_char) -> *mut c_char {
    let query = c_str_to_string(query);
    let engine = c_str_to_string(engine);
    let url = build_search_url(&query, &engine);
    CString::new(url)
        .unwrap_or_else(|_| CString::new("").unwrap())
        .into_raw()
}

#[no_mangle]
pub extern "C" fn fb_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        unsafe {
            drop(CString::from_raw(ptr));
        }
    }
}

#[no_mangle]
pub extern "C" fn fb_looks_like_url(text: *const c_char) -> i32 {
    i32::from(looks_like_url(&c_str_to_string(text)))
}

#[no_mangle]
pub extern "C" fn fb_is_windows_path(text: *const c_char) -> i32 {
    i32::from(is_windows_path(&c_str_to_string(text)))
}

static ENGINE_BING: &[u8] = b"bing\0";
static ENGINE_BAIDU: &[u8] = b"baidu\0";
static ENGINE_GOOGLE: &[u8] = b"google\0";
static LABEL_BING: &[u8] = b"Bing\0";
static LABEL_BAIDU: &[u8] = b"\xe7\x99\xbe\xe5\xba\xa6\0";
static LABEL_GOOGLE: &[u8] = b"Google\0";

#[no_mangle]
pub extern "C" fn fb_normalize_engine(name: *const c_char) -> *const c_char {
    let raw = c_str_to_string(name);
    match normalize_engine(Some(&raw)) {
        "baidu" => ENGINE_BAIDU.as_ptr() as *const c_char,
        "google" => ENGINE_GOOGLE.as_ptr() as *const c_char,
        _ => ENGINE_BING.as_ptr() as *const c_char,
    }
}

#[no_mangle]
pub extern "C" fn fb_engine_label(name: *const c_char) -> *const c_char {
    let raw = c_str_to_string(name);
    match normalize_engine(Some(&raw)) {
        "baidu" => LABEL_BAIDU.as_ptr() as *const c_char,
        "google" => LABEL_GOOGLE.as_ptr() as *const c_char,
        _ => LABEL_BING.as_ptr() as *const c_char,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_default_engine() {
        assert_eq!(DEFAULT_SEARCH_ENGINE, "bing");
        assert_eq!(normalize_engine(None), "bing");
        assert_eq!(normalize_engine(Some("unknown")), "bing");
        assert_eq!(normalize_engine(Some("baidu")), "baidu");
    }

    #[test]
    fn test_labels() {
        assert_eq!(engine_label(Some("bing")), "Bing");
        assert_eq!(engine_label(Some("baidu")), "百度");
        assert_eq!(engine_label(Some("google")), "Google");
    }

    #[test]
    fn test_build_search_url() {
        assert_eq!(
            build_search_url("hello world", "bing"),
            "https://www.bing.com/search?q=hello+world"
        );
        assert_eq!(
            build_search_url("a&b c", "baidu"),
            "https://www.baidu.com/s?wd=a%26b+c"
        );
        assert_eq!(
            build_search_url("猫咪", "google"),
            "https://www.google.com/search?q=%E7%8C%AB%E5%92%AA"
        );
    }

    #[test]
    fn test_schemes() {
        for value in [
            "https://example.com",
            "http://example.com/a b",
            "file:///C:/game.swf",
            "about:blank",
            "data:text/html,hi",
            "mailto:a@b.com",
            "ftp://example.com/file",
        ] {
            assert!(looks_like_url(value), "{value}");
        }
    }

    #[test]
    fn test_domains_and_hosts() {
        for value in [
            "example.com",
            "www.example.com/path?q=1",
            "example.com:8080",
            "localhost",
            "localhost:3000",
            "127.0.0.1",
            "127.0.0.1:8080",
            "192.168.0.1/path",
            "foo:8080",
            "中文.com",
            "example.com.",
        ] {
            assert!(looks_like_url(value), "{value}");
        }
    }

    #[test]
    fn test_windows_paths() {
        assert!(is_windows_path(r"C:\games\a.swf"));
        assert!(is_windows_path("D:/games/a.swf"));
        assert!(is_windows_path(r"\\server\share\a.swf"));
        assert!(!is_windows_path("C:games"));
        assert!(looks_like_url(r"C:\games\a.swf"));
    }

    #[test]
    fn test_search_queries() {
        for value in [
            "python",
            "python tutorial",
            "how to build a flash game",
            "3.14",
            "1.2.3.4.5",
            "999.999.999.999",
            "foo:bar",
            "flash player",
            "flash-player",
        ] {
            assert!(!looks_like_url(value), "{value}");
        }
    }

    #[test]
    fn test_empty() {
        assert!(!looks_like_url(""));
        assert!(!looks_like_url("   "));
    }
}
