//! Every request the engine makes. A request can carry "canned" answers instead: then nothing leaves the PC,
//! which is how the lookups are tested against the Python.

use serde::Deserialize;
use serde_json::Value;
use std::collections::HashMap;
use std::io::Read;
use std::net::{IpAddr, ToSocketAddrs};
use std::sync::Mutex;
use std::time::{Duration, Instant};

pub const USER_AGENT: &str = "MidnightDJ/0.1 (local music player)";

#[derive(Deserialize, Clone)]
pub struct Canned {
    status: u16,
    #[serde(default)]
    body: String,
    #[serde(default)]
    content_type: String,
    #[serde(default)]
    location: Option<String>,
    /// stands in for the picture at this address
    #[serde(default)]
    file: Option<String>,
    #[serde(default)]
    headers: HashMap<String, String>,
    /// answers for the first requests to this address; after them, this one
    #[serde(default)]
    first: Vec<Canned>,
}

/// "host:port", or the https (else http) entry of "http=a:1;https=b:2".
fn pick_proxy(setting: &str) -> Option<String> {
    let entry = |scheme: &str| setting.split(';').find_map(|p| p.trim().strip_prefix(scheme));
    let found = match setting.contains('=') {
        true => entry("https=").or_else(|| entry("http="))?,
        false => setting.trim(),
    };
    let found = found.trim_start_matches("http://").trim_start_matches("https://").trim_end_matches('/');
    (!found.is_empty()).then(|| found.to_string())
}

/// The proxy set in Windows' Internet settings.
#[cfg(windows)]
fn windows_proxy() -> Option<String> {
    #[link(name = "advapi32")]
    extern "system" {
        fn RegGetValueW(
            key: isize,
            path: *const u16,
            name: *const u16,
            flags: u32,
            kind: *mut u32,
            data: *mut u8,
            size: *mut u32,
        ) -> i32;
    }
    const CURRENT_USER: isize = 0x8000_0001u32 as i32 as isize;
    const PATH: &str = "Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
    let wide = |text: &str| text.encode_utf16().chain([0]).collect::<Vec<u16>>();
    let read = |name: &str, flags: u32| {
        let mut data = [0u8; 1024];
        let mut size = data.len() as u32;
        // SAFETY: both strings end in NUL and data is as long as size says
        let code = unsafe {
            RegGetValueW(
                CURRENT_USER,
                wide(PATH).as_ptr(),
                wide(name).as_ptr(),
                flags,
                std::ptr::null_mut(),
                data.as_mut_ptr(),
                &mut size,
            )
        };
        (code == 0).then(|| data[..size as usize].to_vec())
    };
    if read("ProxyEnable", 0x10)?.first() != Some(&1) {
        return None;
    }
    let text: Vec<u16> = read("ProxyServer", 0x2)?
        .chunks(2)
        .map(|b| u16::from_le_bytes([b[0], *b.get(1).unwrap_or(&0)]))
        .take_while(|&c| c != 0)
        .collect();
    pick_proxy(&String::from_utf16_lossy(&text))
}

#[cfg(not(windows))]
fn windows_proxy() -> Option<String> {
    None
}

/// An address on this computer: a proxy must not see what is sent there.
fn local(url: &str) -> bool {
    url::Url::parse(url).ok().is_some_and(|u| match u.host() {
        Some(url::Host::Domain(name)) => name.trim_end_matches('.') == "localhost",
        Some(url::Host::Ipv4(ip)) => ip.is_loopback(),
        Some(url::Host::Ipv6(ip)) => ip.is_loopback() || ip.to_ipv4_mapped().is_some_and(|v4| v4.is_loopback()),
        None => false,
    })
}

/// Every live request starts from this: the proxy from HTTPS_PROXY, else from Windows' settings.
fn agent(url: &str) -> ureq::AgentBuilder {
    if local(url) {
        return ureq::AgentBuilder::new().redirects(0);
    }
    let from_env =
        ["https_proxy", "HTTPS_PROXY"].iter().find_map(|n| std::env::var(n).ok()).and_then(|v| pick_proxy(&v));
    let builder = ureq::AgentBuilder::new().redirects(0);
    match from_env.or_else(windows_proxy).and_then(|p| ureq::Proxy::new(p).ok()) {
        Some(proxy) => builder.proxy(proxy),
        None => builder,
    }
}

pub struct Answer {
    pub status: u16,
    pub content_type: String,
    pub location: Option<String>,
    pub retry_after: u64,
    pub body: Vec<u8>,
}

pub struct Web {
    canned: Option<HashMap<String, Canned>>,
    /// every request made, as "METHOD address"
    seen: Mutex<Vec<String>>,
}

pub struct Reply {
    pub status: u16,
    pub body: Vec<u8>,
    headers: HashMap<String, String>,
}

impl Reply {
    pub fn number(&self, header: &str) -> Option<i64> {
        self.headers.get(header)?.trim().parse().ok()
    }
}

impl Web {
    /// A call to an API with headers of its own. Redirects are not followed, so a token never goes elsewhere.
    pub fn api(
        &self,
        method: &str,
        url: &str,
        headers: &[(&str, &str)],
        body: Option<&str>,
        timeout: u64,
    ) -> Result<Reply, String> {
        let asked = match body {
            Some(body) => format!("{method} {url} {body}"),
            None => format!("{method} {url}"),
        };
        let before = self.seen.lock().map_or(0, |mut seen| {
            let before = seen.iter().filter(|s| s.split(' ').nth(1) == Some(url)).count();
            seen.push(asked);
            before
        });
        if let Some(canned) = &self.canned {
            let found = canned.get(url).map(|c| c.first.get(before).unwrap_or(c));
            let status = found.map_or(404, |c| c.status);
            if status == 0 {
                return Err("no answer".to_string());
            }
            let body = found.map(|c| c.body.clone().into_bytes()).unwrap_or_default();
            let headers = found.map(|c| c.headers.iter().map(|(k, v)| (k.to_lowercase(), v.clone())).collect());
            return Ok(Reply { status, body, headers: headers.unwrap_or_default() });
        }
        let agent = agent(url).timeout(Duration::from_secs(timeout)).build();
        let mut request = agent.request(method, url).set("User-Agent", USER_AGENT);
        for (name, value) in headers {
            request = request.set(name, value);
        }
        let sent = match body {
            Some(body) => request.send_string(body),
            None => request.call(),
        };
        let response = match sent {
            Ok(response) | Err(ureq::Error::Status(_, response)) => response,
            Err(e) => return Err(e.to_string()),
        };
        let status = response.status();
        let headers = response
            .headers_names()
            .iter()
            .filter_map(|n| Some((n.to_lowercase(), response.header(n)?.to_string())))
            .collect();
        let mut body = Vec::new();
        response.into_reader().take(2_000_000).read_to_end(&mut body).map_err(|e| e.to_string())?;
        Ok(Reply { status, body, headers })
    }

    pub fn new(canned: Option<HashMap<String, Canned>>) -> Web {
        Web { canned, seen: Mutex::new(Vec::new()) }
    }

    pub fn seen(&self) -> Vec<String> {
        self.seen.lock().map(|s| s.clone()).unwrap_or_default()
    }

    pub fn count(&self) -> usize {
        self.seen.lock().map_or(0, |s| s.len())
    }

    /// Politeness pauses between requests; none when nothing really goes out.
    pub fn pause(&self, seconds: f64) {
        if self.canned.is_none() {
            std::thread::sleep(Duration::from_secs_f64(seconds));
        }
    }

    /// Where ffmpeg reads the picture at this address: the address itself, or in canned mode its stand-in file.
    pub fn picture(&self, url: &str) -> Option<String> {
        match &self.canned {
            Some(canned) => canned.get(url)?.file.clone(),
            None => Some(url.to_string()),
        }
    }

    /// One request, without following redirects. Err only when no answer came.
    pub fn send(&self, method: &str, url: &str, limit: u64, timeout: u64) -> Result<Answer, String> {
        if let Ok(mut seen) = self.seen.lock() {
            seen.push(format!("{method} {url}"));
        }
        if let Some(canned) = &self.canned {
            let found = canned.get(url);
            let status = found.map_or(404, |c| c.status);
            if status == 0 {
                return Err("no answer".to_string());
            }
            return Ok(Answer {
                status,
                content_type: found.map(|c| c.content_type.clone()).unwrap_or_default(),
                location: found.and_then(|c| c.location.clone()),
                retry_after: 0,
                body: found.map(|c| c.body.bytes().take(limit as usize).collect()).unwrap_or_default(),
            });
        }
        let agent =
            agent(url).timeout_connect(Duration::from_secs(timeout)).timeout_read(Duration::from_secs(timeout)).build();
        let started = Instant::now();
        let response = match agent.request(method, url).set("User-Agent", USER_AGENT).call() {
            Ok(response) | Err(ureq::Error::Status(_, response)) => response,
            Err(e) => return Err(e.to_string()),
        };
        let header = |name: &str| response.header(name).map(String::from);
        let (status, location) = (response.status(), header("location"));
        let content_type = header("content-type").unwrap_or_default();
        let retry_after = header("retry-after").and_then(|v| v.parse().ok()).unwrap_or(0).min(60);
        let mut body = Vec::new();
        let mut reader = response.into_reader().take(limit);
        let mut chunk = [0u8; 16384];
        // a limit for the whole body: the socket's own timeout starts again with every byte
        while started.elapsed() < Duration::from_secs(timeout + 15) {
            match reader.read(&mut chunk) {
                Ok(0) => break,
                Ok(n) => body.extend_from_slice(&chunk[..n]),
                Err(e) => return Err(e.to_string()),
            }
        }
        Ok(Answer { status, content_type, location, retry_after, body })
    }

    /// A POST with a JSON body. Err only when no answer came.
    pub fn post(&self, url: &str, headers: &[(&str, &str)], body: &str, timeout: u64) -> Result<Answer, String> {
        if let Ok(mut seen) = self.seen.lock() {
            seen.push(format!("POST {url} {body}"));
        }
        let plain = |status, body| Answer { status, content_type: String::new(), location: None, retry_after: 0, body };
        if let Some(canned) = &self.canned {
            let found = canned.get(url);
            let status = found.map_or(404, |c| c.status);
            if status == 0 {
                return Err("no answer".to_string());
            }
            return Ok(plain(status, found.map(|c| c.body.clone().into_bytes()).unwrap_or_default()));
        }
        let agent = agent(url).timeout(Duration::from_secs(timeout)).build();
        let mut request = agent.post(url);
        for (name, value) in headers {
            request = request.set(name, value);
        }
        let response = match request.send_string(body) {
            Ok(response) | Err(ureq::Error::Status(_, response)) => response,
            Err(e) => return Err(e.to_string()),
        };
        let status = response.status();
        let mut answer = Vec::new();
        response.into_reader().take(2_000_000).read_to_end(&mut answer).map_err(|e| e.to_string())?;
        Ok(plain(status, answer))
    }

    /// A request that follows redirects, each only to an address allowed() accepts.
    pub fn follow(
        &self,
        method: &str,
        url: &str,
        limit: u64,
        timeout: u64,
        allowed: impl Fn(&str) -> bool,
    ) -> Result<Answer, String> {
        let mut url = url.to_string();
        for _ in 0..10 {
            let answer = self.send(method, &url, limit, timeout)?;
            if !matches!(answer.status, 301 | 302 | 303 | 307 | 308) {
                return Ok(answer);
            }
            let next = answer.location.as_deref().and_then(|to| url::Url::parse(&url).ok()?.join(to).ok());
            match next {
                Some(next) if allowed(next.as_str()) => url = next.to_string(),
                _ => return Ok(answer),
            }
        }
        Err("too many redirects".to_string())
    }

    /// A JSON answer: None on 404, Err on any other failure; busy answers are asked again after a wait.
    pub fn json(&self, url: &str, busy: &[u16], limit: u64) -> Result<Option<Value>, String> {
        let mut asked = 0;
        let mut last = 0;
        for wait in [0, 4, 10] {
            if wait > 0 {
                self.pause(wait.max(asked) as f64);
            }
            let answer = self.follow("GET", url, limit, 20, |_| true)?;
            match answer.status {
                200..=299 => return serde_json::from_slice(&answer.body).map(Some).map_err(|e| e.to_string()),
                404 => return Ok(None),
                code if busy.contains(&code) => {
                    last = code;
                    asked = answer.retry_after;
                }
                code => return Err(format!("HTTP {code}")),
            }
        }
        Err(format!("HTTP {last}"))
    }

    /// True for an https address on the public internet. Anyone can edit the links in MusicBrainz, so one must never
    /// reach this PC or the home network.
    pub fn public(&self, url: &str) -> bool {
        let Ok(parts) = url::Url::parse(url) else { return false };
        let Some(host) = parts.host_str() else { return false };
        if parts.scheme() != "https" {
            return false;
        }
        if self.canned.is_some() {
            return !host.starts_with("private");
        }
        // shortcut: the name is resolved again when fetched; pin the address if this ever reads more than a description
        (host.trim_matches(['[', ']']), 443).to_socket_addrs().is_ok_and(|found| {
            let all: Vec<_> = found.collect();
            !all.is_empty() && all.iter().all(|a| global(a.ip()))
        })
    }
}

fn global(ip: IpAddr) -> bool {
    match ip {
        IpAddr::V4(v4) => {
            let [a, b, c, _] = v4.octets();
            !(a == 0
                || a == 10
                || a == 127
                || a >= 224
                || (a == 100 && (64..128).contains(&b))
                || (a == 169 && b == 254)
                || (a == 172 && (16..32).contains(&b))
                || (a == 192 && b == 0 && (c == 0 || c == 2))
                || (a == 192 && b == 168)
                || (a == 198 && (b == 18 || b == 19))
                || (a == 198 && b == 51 && c == 100)
                || (a == 203 && b == 0 && c == 113))
        }
        IpAddr::V6(v6) => match v6.to_ipv4_mapped() {
            Some(v4) => global(IpAddr::V4(v4)),
            None => {
                let s = v6.segments();
                // ordinary addresses only (2000::/3), without the special blocks inside it
                (s[0] & 0xe000) == 0x2000
                    && !(s[0] == 0x2001 && (s[1] < 0x200 || s[1] == 0xdb8))
                    && s[0] != 0x2002
                    && s[0] != 0x3fff
            }
        },
    }
}

/// urllib.parse.urlencode: letters, digits and _.-~ stay, a space is +.
pub fn query(pairs: &[(&str, &str)]) -> String {
    let encode = |text: &str| -> String {
        text.bytes()
            .map(|b| match b {
                b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'_' | b'.' | b'-' | b'~' => (b as char).to_string(),
                b' ' => "+".to_string(),
                _ => format!("%{b:02X}"),
            })
            .collect()
    };
    pairs.iter().map(|(k, v)| format!("{}={}", encode(k), encode(v))).collect::<Vec<_>>().join("&")
}

#[cfg(test)]
mod tests {
    #[test]
    fn this_computer_needs_no_proxy() {
        for url in ["http://127.0.0.1:8000/1", "http://localhost/x", "http://[::1]:9/"] {
            assert!(super::local(url), "{url}");
        }
        assert!(!super::local("https://api.listenbrainz.org/1") && !super::local("http://127.0.0.1.example.com/"));
    }

    #[test]
    fn proxy_settings() {
        for (setting, wanted) in [
            ("proxy.test:8080", Some("proxy.test:8080")),
            ("http://proxy.test:8080/", Some("proxy.test:8080")),
            ("http=a:1;https=b:2", Some("b:2")),
            ("http=a:1", Some("a:1")),
            ("ftp=c:3", None),
            ("", None),
        ] {
            assert_eq!(super::pick_proxy(setting).as_deref(), wanted, "{setting}");
        }
    }

    #[test]
    fn canned_pictures_stay_offline() {
        let web = super::Web::new(Some(Default::default()));
        assert_eq!(web.picture("https://img.test/a.jpg"), None);
    }

    #[test]
    fn home_network_is_not_public() {
        for ip in [
            "127.0.0.1",
            "192.168.1.1",
            "10.0.0.1",
            "172.20.0.1",
            "169.254.1.1",
            "100.100.0.1",
            "0.0.0.0",
            "::1",
            "fe80::1",
            "fd00::1",
            "::ffff:192.168.0.1",
            "2001:db8::1",
        ] {
            assert!(!super::global(ip.parse().unwrap()), "{ip}");
        }
        for ip in ["8.8.8.8", "93.184.216.34", "2606:4700::1111"] {
            assert!(super::global(ip.parse().unwrap()), "{ip}");
        }
    }
}
