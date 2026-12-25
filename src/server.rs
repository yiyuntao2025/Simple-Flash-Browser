use std::collections::HashMap;
use std::fs;
use std::hash::{BuildHasher, Hasher};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::thread::{self, JoinHandle};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

const ALLOWED_PROXY_SUFFIXES: [&str; 2] = [".swf", ".flv"];
const MAX_PROXY_BYTES: u64 = 64 * 1024 * 1024;
const USER_AGENT: &str = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/87.0.4280.141 Safari/537.36";

struct ServerState {
    assets_dir: PathBuf,
    ui_dir: PathBuf,
    ruffle_files: HashMap<String, PathBuf>,
    token: String,
    agent: ureq::Agent,
}

pub struct AssetServer {
    port: u16,
    token: String,
    stop: Arc<AtomicBool>,
    thread: Option<JoinHandle<()>>,
}

fn make_token() -> String {
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_nanos())
        .unwrap_or(0);
    let mut first = std::collections::hash_map::RandomState::new().build_hasher();
    first.write_u128(now);
    first.write_u32(std::process::id());
    first.write_usize(&first as *const _ as usize);
    let mut second = std::collections::hash_map::RandomState::new().build_hasher();
    second.write_u64(first.finish());
    second.write_u128(now);
    format!("{:016x}{:016x}", first.finish(), second.finish())
}

impl AssetServer {
    pub fn new(assets_dir: &Path) -> std::io::Result<Self> {
        let assets_dir = fs::canonicalize(assets_dir).unwrap_or_else(|_| assets_dir.to_path_buf());
        let ui_dir = assets_dir.join("ui");
        let mut ruffle_files = HashMap::new();
        if let Ok(entries) = fs::read_dir(assets_dir.join("ruffle")) {
            for entry in entries.flatten() {
                let path = entry.path();
                if path.is_file() {
                    if let Some(name) = path.file_name().and_then(|n| n.to_str()) {
                        ruffle_files.insert(name.to_string(), path);
                    }
                }
            }
        }

        let token = make_token();
        let agent = ureq::AgentBuilder::new()
            .timeout(Duration::from_secs(30))
            .user_agent(USER_AGENT)
            .build();
        let state = Arc::new(ServerState {
            assets_dir,
            ui_dir,
            ruffle_files,
            token: token.clone(),
            agent,
        });

        let listener = TcpListener::bind("127.0.0.1:0")?;
        listener.set_nonblocking(true)?;
        let port = listener.local_addr()?.port();
        let stop = Arc::new(AtomicBool::new(false));
        let stop_thread = stop.clone();
        let thread = thread::spawn(move || {
            while !stop_thread.load(Ordering::SeqCst) {
                match listener.accept() {
                    Ok((stream, _)) => {
                        let state = state.clone();
                        thread::spawn(move || {
                            let _ = handle_connection(stream, state);
                        });
                    }
                    Err(error) if error.kind() == std::io::ErrorKind::WouldBlock => {
                        thread::sleep(Duration::from_millis(10));
                    }
                    Err(_) => break,
                }
            }
        });

        Ok(Self {
            port,
            token,
            stop,
            thread: Some(thread),
        })
    }

    pub fn port(&self) -> u16 {
        self.port
    }

    pub fn token(&self) -> &str {
        &self.token
    }

    pub fn base(&self) -> String {
        format!("http://127.0.0.1:{}", self.port)
    }

    pub fn stop(&mut self) {
        self.stop.store(true, Ordering::SeqCst);
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

impl Drop for AssetServer {
    fn drop(&mut self) {
        self.stop();
    }
}

fn percent_decode(input: &str, plus_as_space: bool) -> Vec<u8> {
    let bytes = input.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut index = 0;
    while index < bytes.len() {
        match bytes[index] {
            b'+' if plus_as_space => {
                out.push(b' ');
                index += 1;
            }
            b'%' if index + 2 < bytes.len() => {
                let high = hex_value(bytes[index + 1]);
                let low = hex_value(bytes[index + 2]);
                if let (Some(high), Some(low)) = (high, low) {
                    out.push((high << 4) | low);
                    index += 3;
                } else {
                    out.push(bytes[index]);
                    index += 1;
                }
            }
            other => {
                out.push(other);
                index += 1;
            }
        }
    }
    out
}

fn hex_value(byte: u8) -> Option<u8> {
    match byte {
        b'0'..=b'9' => Some(byte - b'0'),
        b'a'..=b'f' => Some(byte - b'a' + 10),
        b'A'..=b'F' => Some(byte - b'A' + 10),
        _ => None,
    }
}

fn parse_query(query: &str) -> Vec<(String, String)> {
    let mut pairs = Vec::new();
    for item in query.split('&') {
        if item.is_empty() {
            continue;
        }
        let (raw_key, raw_value) = match item.split_once('=') {
            Some((key, value)) => (key, value),
            None => (item, ""),
        };
        if raw_value.is_empty() {
            continue;
        }
        let key = String::from_utf8_lossy(&percent_decode(raw_key, true)).to_string();
        let value = String::from_utf8_lossy(&percent_decode(raw_value, true)).to_string();
        pairs.push((key, value));
    }
    pairs
}

fn query_value(pairs: &[(String, String)], key: &str) -> Option<String> {
    pairs
        .iter()
        .find(|(name, _)| name == key)
        .map(|(_, value)| value.clone())
}

fn content_type_for(path: &Path) -> &'static str {
    let extension = path
        .extension()
        .and_then(|ext| ext.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    match extension.as_str() {
        "html" | "htm" | "xhtml" => "text/html; charset=utf-8",
        "css" => "text/css; charset=utf-8",
        "js" => "application/javascript; charset=utf-8",
        "json" => "application/json; charset=utf-8",
        "map" => "application/json; charset=utf-8",
        "wasm" => "application/wasm",
        "swf" | "flv" => "application/x-shockwave-flash",
        "png" => "image/png",
        "svg" => "image/svg+xml",
        "txt" | "md" => "text/plain; charset=utf-8",
        "ico" => "image/x-icon",
        _ => "application/octet-stream",
    }
}

fn reason_for(status: u16) -> &'static str {
    match status {
        200 => "OK",
        204 => "No Content",
        400 => "Bad Request",
        403 => "Forbidden",
        404 => "Not Found",
        415 => "Unsupported Media Type",
        500 => "Internal Server Error",
        502 => "Bad Gateway",
        _ => "OK",
    }
}

fn send_response(
    stream: &mut TcpStream,
    status: u16,
    content_type: &str,
    data: &[u8],
) -> std::io::Result<()> {
    let header = format!(
        "HTTP/1.1 {} {}\r\nContent-Type: {}\r\nContent-Length: {}\r\nCache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
        status,
        reason_for(status),
        content_type,
        data.len()
    );
    stream.write_all(header.as_bytes())?;
    if !data.is_empty() {
        stream.write_all(data)?;
    }
    stream.flush()
}

fn send_text(stream: &mut TcpStream, status: u16, text: &str) {
    let _ = send_response(stream, status, "text/plain; charset=utf-8", text.as_bytes());
}

fn send_file_or_404(stream: &mut TcpStream, path: &Path) {
    match fs::read(path) {
        Ok(data) => {
            let content_type = content_type_for(path);
            let _ = send_response(stream, 200, content_type, &data);
        }
        Err(_) => send_text(stream, 404, "not found"),
    }
}

fn handle_connection(mut stream: TcpStream, state: Arc<ServerState>) -> std::io::Result<()> {
    let _ = stream.set_read_timeout(Some(Duration::from_secs(10)));
    let mut reader = BufReader::new(stream.try_clone()?);
    let mut request_line = String::new();
    if reader.read_line(&mut request_line)? == 0 {
        return Ok(());
    }
    loop {
        let mut header = String::new();
        let read = reader.read_line(&mut header)?;
        if read == 0 || header == "\r\n" || header == "\n" {
            break;
        }
    }
    let mut parts = request_line.split_whitespace();
    let method = parts.next().unwrap_or("");
    let target = parts.next().unwrap_or("/");
    if method != "GET" {
        send_text(&mut stream, 404, "not found");
        return Ok(());
    }

    let (raw_path, query) = match target.split_once('?') {
        Some((path, query)) => (path, query),
        None => (target, ""),
    };

    if raw_path == "/" || raw_path == "/home" {
        send_file_or_404(&mut stream, &state.assets_dir.join("home.html"));
        return Ok(());
    }
    if raw_path == "/viewer" {
        send_file_or_404(&mut stream, &state.assets_dir.join("viewer.html"));
        return Ok(());
    }
    if raw_path == "/chrome" || raw_path == "/chrome/" {
        send_file_or_404(&mut stream, &state.ui_dir.join("chrome.html"));
        return Ok(());
    }
    if let Some(raw_name) = raw_path.strip_prefix("/ui/") {
        let name = String::from_utf8_lossy(&percent_decode(raw_name, false)).to_string();
        if name.is_empty()
            || name.contains('/')
            || name.contains('\\')
            || name.contains("..")
        {
            send_text(&mut stream, 404, "not found");
            return Ok(());
        }
        send_file_or_404(&mut stream, &state.ui_dir.join(name));
        return Ok(());
    }
    if raw_path == "/qwebchannel.js" {
        send_file_or_404(&mut stream, &state.assets_dir.join("qwebchannel.js"));
        return Ok(());
    }
    if let Some(raw_name) = raw_path.strip_prefix("/ruffle/") {
        let name = String::from_utf8_lossy(&percent_decode(raw_name, false)).to_string();
        match state.ruffle_files.get(&name) {
            Some(path) => send_file_or_404(&mut stream, path),
            None => send_text(&mut stream, 404, "not found"),
        }
        return Ok(());
    }
    if raw_path == "/proxy" {
        serve_proxy(&mut stream, &state, query);
        return Ok(());
    }
    if raw_path == "/favicon.ico" {
        let _ = send_response(&mut stream, 204, "image/x-icon", &[]);
        return Ok(());
    }
    send_text(&mut stream, 404, "not found");
    Ok(())
}

fn url_path(url: &str) -> String {
    let Some(index) = url.find("://") else {
        return String::new();
    };
    let rest = &url[index + 3..];
    let path_start = rest.find('/').map(|offset| index + 3 + offset);
    let Some(path_start) = path_start else {
        return String::new();
    };
    let rest = &url[path_start..];
    let end = rest
        .find(|c| c == '?' || c == '#')
        .unwrap_or(rest.len());
    rest[..end].to_string()
}

fn serve_proxy(stream: &mut TcpStream, state: &ServerState, query: &str) {
    let pairs = parse_query(query);
    if query_value(&pairs, "t").as_deref() != Some(state.token.as_str()) {
        send_text(stream, 403, "forbidden");
        return;
    }
    if let Some(raw_file) = query_value(&pairs, "file") {
        let target = PathBuf::from(&raw_file);
        let extension = target
            .extension()
            .and_then(|ext| ext.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        if !ALLOWED_PROXY_SUFFIXES.contains(&format!(".{extension}").as_str())
            || !target.is_file()
        {
            send_text(stream, 404, "not found");
            return;
        }
        match fs::read(&target) {
            Ok(data) => {
                let _ = send_response(stream, 200, "application/x-shockwave-flash", &data);
            }
            Err(_) => send_text(stream, 500, "read failed"),
        }
        return;
    }

    let Some(url) = query_value(&pairs, "url") else {
        send_text(stream, 404, "not found");
        return;
    };
    let scheme_ok = if let Some(index) = url.find("://") {
        matches!(
            url[..index].to_ascii_lowercase().as_str(),
            "http" | "https"
        )
    } else {
        false
    };
    if !scheme_ok {
        send_text(stream, 400, "bad url");
        return;
    }
    let path = url_path(&url).to_ascii_lowercase();
    if !ALLOWED_PROXY_SUFFIXES
        .iter()
        .any(|suffix| path.ends_with(suffix))
    {
        send_text(stream, 415, "unsupported");
        return;
    }

    match state
        .agent
        .get(&url)
        .set("Accept", "*/*")
        .set("Accept-Encoding", "identity")
        .call()
    {
        Ok(response) => {
            let mut data = Vec::new();
            let mut reader = response.into_reader().take(MAX_PROXY_BYTES);
            match reader.read_to_end(&mut data) {
                Ok(_) => {
                    let _ = send_response(stream, 200, "application/x-shockwave-flash", &data);
                }
                Err(error) => {
                    send_text(stream, 502, &format!("proxy failed: {error}"));
                }
            }
        }
        Err(error) => {
            send_text(stream, 502, &format!("proxy failed: {error}"));
        }
    }
}
