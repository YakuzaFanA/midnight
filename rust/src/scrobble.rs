//! engine/scrobble.py: opt-in scrobbling to ListenBrainz. Only artist, title, album, duration and the time listened
//! leave the PC, and the token only ever goes in the Authorization header.

use crate::datafile::{self, online, read_json, read_json_kept, write_json};
use crate::library::{Result, Store};
use crate::web::{Canned, Web};
use serde::Deserialize;
use serde_json::{json, Map, Value};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

const SERVICE: &str = "listenbrainz";
const API_BASE: &str = "https://api.listenbrainz.org";
const SUBMIT: &str = "/1/submit-listens";
const VALIDATE: &str = "/1/validate-token";
const TIMEOUT: u64 = 10;
const MAX_RATE_WAIT: i64 = 5;
const MAX_QUEUE: usize = 500;
const MAX_RECENT: usize = 200;
const MAX_ERROR_LEN: usize = 200;
const LAST_DAY: f64 = 32503680000.0;

struct Settings {
    enabled: bool,
    token: String,
    user: String,
    playing_now: bool,
    auth_error: bool,
    last_error: Option<String>,
}

impl Settings {
    fn to_map(&self) -> Map<String, Value> {
        let value = json!({ "service": SERVICE, "enabled": self.enabled, "token": self.token, "user": self.user,
            "playing_now": self.playing_now, "auth_error": self.auth_error, "last_error": self.last_error });
        value.as_object().cloned().unwrap_or_default()
    }

    fn auth_message(&self) -> String {
        self.last_error.clone().unwrap_or_else(|| "HTTP 401: invalid ListenBrainz token".to_string())
    }
}

fn clean(value: Option<&Value>) -> String {
    value.and_then(Value::as_str).unwrap_or("").trim().to_string()
}

fn known_service(value: &Value) -> bool {
    value.as_str().is_some_and(|s| s.trim().to_lowercase() == SERVICE)
}

fn redacted(text: &str, token: &str) -> String {
    if token.is_empty() {
        text.to_string()
    } else {
        text.replace(token, "[redacted]")
    }
}

fn clean_error(message: Option<&str>, token: &str) -> Option<String> {
    let text = redacted(message?, token).split_whitespace().collect::<Vec<_>>().join(" ");
    if text.is_empty() {
        return None;
    }
    if text.chars().count() <= MAX_ERROR_LEN {
        return Some(text);
    }
    Some(text.chars().take(MAX_ERROR_LEN - 3).collect::<String>() + "...")
}

fn parse_settings(mut raw: Map<String, Value>) -> Settings {
    if raw.get("service").is_some_and(|s| !s.is_null() && !known_service(s)) {
        // account details and errors can belong to a retired service
        raw.retain(|k, _| k == "enabled" || k == "playing_now");
    }
    let flag = |name: &str| raw.get(name).and_then(Value::as_bool).unwrap_or(false);
    let token = clean(raw.get("token"));
    let error = match raw.get("last_error") {
        None | Some(Value::Null) => None,
        Some(Value::String(s)) => Some(s.clone()),
        Some(other) => Some(other.to_string()),
    };
    let last_error = clean_error(error.as_deref(), &token);
    Settings {
        enabled: flag("enabled"),
        user: clean(raw.get("user")),
        playing_now: flag("playing_now"),
        auth_error: flag("auth_error"),
        token,
        last_error,
    }
}

fn load_settings(dir: &Path) -> Settings {
    parse_settings(read_json(&dir.join("scrobble.json")))
}

#[derive(Default)]
struct Change<'a> {
    enabled: Option<bool>,
    token: Option<&'a str>,
    user: Option<&'a str>,
    auth_error: Option<bool>,
    last_error: Option<Option<&'a str>>,
}

fn save_settings(dir: &Path, change: Change) -> Result<()> {
    let path = dir.join("scrobble.json");
    let mut current = parse_settings(read_json_kept(&path)?);
    if let Some(on) = change.enabled {
        current.enabled = on;
    }
    if let Some(token) = change.token {
        current.token = token.trim().to_string();
        current.auth_error = false;
        current.last_error = None;
    }
    if let Some(user) = change.user {
        current.user = user.trim().to_string();
    }
    if let Some(flag) = change.auth_error {
        current.auth_error = flag;
    }
    let error = match change.last_error {
        Some(new) => new.map(String::from),
        None => current.last_error.take(),
    };
    current.last_error = clean_error(error.as_deref(), &current.token);
    datafile::write_private(&path, &serde_json::to_string(&current.to_map()).map_err(|e| e.to_string())?)
}

fn record_error(dir: &Path, message: Option<&str>) {
    let current = load_settings(dir);
    if current.last_error != clean_error(message, &current.token) {
        let _ = save_settings(dir, Change { last_error: Some(message), ..Change::default() });
    }
}

fn mark_auth_error(dir: &Path, message: &str) {
    let _ = save_settings(dir, Change { auth_error: Some(true), last_error: Some(Some(message)), ..Change::default() });
}

/// (time, artist, title): the same play is never sent twice.
type Key = (i64, String, String);

fn fold(text: &str) -> String {
    caseless::default_case_fold_str(text)
}

fn stamp(value: &Value) -> Option<i64> {
    let number = value.as_f64().filter(|n| n.is_finite())?.trunc();
    (number > 0.0 && number < LAST_DAY).then_some(number as i64)
}

struct Item {
    at: i64,
    meta: Value,
}

impl Item {
    fn key(&self) -> Key {
        let name = |n: &str| fold(self.meta[n].as_str().unwrap_or(""));
        (self.at, name("artist_name"), name("track_name"))
    }

    fn to_value(&self) -> Value {
        json!({ "service": SERVICE, "listened_at": self.at, "track_metadata": self.meta })
    }
}

/// The fields a listen may carry, or nothing without artist and title.
fn metadata(artist: &str, title: &str, album: &str, duration_ms: Option<i64>) -> Option<Value> {
    let (artist, title, album) = (artist.trim(), title.trim(), album.trim());
    if artist.is_empty() || title.is_empty() {
        return None;
    }
    let mut meta = json!({ "artist_name": artist, "track_name": title });
    if !album.is_empty() {
        meta["release_name"] = json!(album);
    }
    if let Some(ms) = duration_ms.filter(|ms| *ms > 0) {
        meta["additional_info"] = json!({ "duration_ms": ms });
    }
    Some(meta)
}

fn normalize(raw: &Value) -> Option<Item> {
    let raw = raw.as_object()?;
    if raw.get("service").is_some_and(|s| !s.is_null() && !known_service(s)) {
        return None;
    }
    let at = stamp(raw.get("listened_at")?)?;
    let meta = raw.get("track_metadata")?.as_object()?;
    let name = |n: &str| clean(meta.get(n));
    let duration = meta.get("additional_info").and_then(|i| i["duration_ms"].as_i64());
    Some(Item { at, meta: metadata(&name("artist_name"), &name("track_name"), &name("release_name"), duration)? })
}

struct Queue {
    items: Vec<Item>,
    recent: Vec<Key>,
}

fn keep_last<T>(mut entries: Vec<T>, limit: usize) -> Vec<T> {
    entries.drain(..entries.len().saturating_sub(limit));
    entries
}

fn parse_queue(raw: &Map<String, Value>) -> Queue {
    let list = |n: &str| raw.get(n).and_then(Value::as_array).map(Vec::as_slice).unwrap_or_default();
    let mut seen = HashSet::new();
    let items: Vec<Item> = list("items").iter().filter_map(normalize).filter(|i| seen.insert(i.key())).collect();
    let mut seen = HashSet::new();
    let recent: Vec<Key> = list("recent")
        .iter()
        .filter_map(|entry| {
            let parts = entry.as_array()?;
            let parts = match parts.as_slice() {
                [service, rest @ ..] if rest.len() == 3 && service == SERVICE => rest,
                other if other.len() == 3 => other,
                _ => return None,
            };
            Some((parts[0].as_i64()?, parts[1].as_str()?.to_string(), parts[2].as_str()?.to_string()))
        })
        .filter(|k| seen.insert(k.clone()))
        .collect();
    Queue { items: keep_last(items, MAX_QUEUE), recent: keep_last(recent, MAX_RECENT) }
}

fn load_queue(dir: &Path) -> Queue {
    parse_queue(&read_json(&dir.join("scrobble_queue.json")))
}

fn queued(dir: &Path) -> usize {
    load_queue(dir).items.len()
}

/// Reads the queue again under its lock, so plays added while something was being sent are never lost.
fn change_queue<T>(dir: &Path, change: impl FnOnce(&mut Queue) -> T) -> Result<(T, usize)> {
    datafile::locked(&dir.join("scrobble_queue.lock"), 2.0, || {
        let path = dir.join("scrobble_queue.json");
        let mut queue = parse_queue(&read_json_kept(&path)?);
        let out = change(&mut queue);
        queue.items = keep_last(queue.items, MAX_QUEUE);
        queue.recent = keep_last(queue.recent, MAX_RECENT);
        let count = queue.items.len();
        let items: Vec<Value> = queue.items.iter().map(Item::to_value).collect();
        let recent: Vec<Value> = queue.recent.iter().map(|k| json!([SERVICE, k.0, k.1, k.2])).collect();
        let doc = json!({ "version": 1, "items": items, "recent": recent });
        write_json(&path, doc.as_object().ok_or("not an object")?)?;
        Ok((out, count))
    })
}

fn pop(dir: &Path, key: &Key, sent: bool) -> Result<usize> {
    change_queue(dir, |queue| {
        queue.items.retain(|i| i.key() != *key);
        if sent && !queue.recent.contains(key) {
            queue.recent.push(key.clone());
        }
    })
    .map(|(_, count)| count)
}

fn status(dir: &Path) -> Value {
    let settings = load_settings(dir);
    let error = settings.last_error.clone().or_else(|| settings.auth_error.then(|| settings.auth_message()));
    json!({ "service": SERVICE, "enabled": settings.enabled, "connected": !settings.token.is_empty(),
        "user": settings.user, "queued": queued(dir), "last_error": clean_error(error.as_deref(), &settings.token) })
}

struct Reply {
    status: Option<u16>,
    data: Value,
    remaining: Option<i64>,
    reset_in: Option<i64>,
    error: Option<String>,
}

struct Client {
    web: Web,
    base: String,
}

impl Client {
    fn request(&self, method: &str, path: &str, token: &str, body: Option<&Value>) -> Reply {
        let auth = format!("Token {token}");
        let mut headers = vec![("Authorization", auth.as_str()), ("Accept", "application/json")];
        if body.is_some() {
            headers.push(("Content-Type", "application/json"));
        }
        let failed = |error: String| Reply {
            status: None,
            data: Value::Null,
            remaining: None,
            reset_in: None,
            error: Some(redacted(&error, token)),
        };
        let text = body.map(Value::to_string);
        let url = format!("{}{path}", self.base);
        let answer = match self.web.api(method, &url, &headers, text.as_deref(), TIMEOUT) {
            Ok(answer) => answer,
            Err(error) => return failed(error),
        };
        let code = answer.status;
        let mut reply = Reply {
            status: Some(code),
            data: json!({}),
            remaining: answer.number("x-ratelimit-remaining"),
            reset_in: answer.number("x-ratelimit-reset-in"),
            error: None,
        };
        let parsed: Option<Value> = serde_json::from_slice(&answer.body).ok();
        if (200..300).contains(&code) {
            match parsed {
                Some(value) if value.is_object() => reply.data = value,
                Some(_) => {}
                None if answer.body.is_empty() => {}
                None => return failed("the answer was not JSON".to_string()),
            }
        } else {
            let detail = parsed.as_ref().and_then(|p| p["error"].as_str()).filter(|d| !d.is_empty());
            let message = match detail {
                Some(detail) => format!("HTTP {code}: {detail}"),
                None => format!("HTTP {code}"),
            };
            reply.error = Some(redacted(&message, token));
        }
        reply
    }

    fn check_token(&self, dir: &Path, token: &str) -> Value {
        let out = |ok: bool, valid: Option<bool>, user: Option<String>, error: Option<String>| json!({ "ok": ok, "valid": valid, "user_name": user, "error": error });
        if !online(dir) {
            return out(false, None, None, Some("online lookups are off".into()));
        }
        let token = token.trim();
        if token.is_empty() {
            return out(true, Some(false), None, Some("empty token".into()));
        }
        let reply = self.request("GET", VALIDATE, token, None);
        match reply.status {
            Some(200) => match reply.data["valid"].as_bool() {
                Some(true) => out(true, Some(true), Some(clean(reply.data.get("user_name"))), None),
                Some(false) => out(true, Some(false), None, Some("invalid token".into())),
                None => out(false, None, None, Some("unexpected response".into())),
            },
            Some(401) => out(true, Some(false), None, Some("invalid token".into())),
            Some(400) => out(false, Some(false), None, Some(reply.error.unwrap_or_else(|| "HTTP 400".into()))),
            _ => out(false, None, None, Some(reply.error.unwrap_or_else(|| "request failed".into()))),
        }
    }

    fn playing_now(&self, dir: &Path, meta: Option<Value>) -> Value {
        let out = |ok: bool, status: &str, auth: bool, error: Option<String>| json!({ "ok": ok, "status": status, "auth_error": auth, "error": error });
        let settings = load_settings(dir);
        if !(settings.enabled && !settings.token.is_empty() && settings.playing_now) {
            return out(false, "disabled", false, None);
        }
        if settings.auth_error {
            return out(false, "auth_error", true, Some(settings.auth_message()));
        }
        let Some(meta) = meta else {
            return out(false, "invalid_track", false, Some("missing artist or title".into()));
        };
        let body = json!({ "listen_type": "playing_now", "payload": [{ "track_metadata": meta }] });
        let reply = self.request("POST", SUBMIT, &settings.token, Some(&body));
        match reply.status {
            Some(200) => {
                if settings.last_error.is_some() {
                    record_error(dir, None);
                }
                out(true, "sent", false, None)
            }
            Some(401) => {
                let message = reply.error.unwrap_or_else(|| "HTTP 401".into());
                mark_auth_error(dir, &message);
                out(false, "auth_error", true, Some(message))
            }
            code => {
                let fallback = if code == Some(429) { "HTTP 429" } else { "request failed" };
                let message = reply.error.unwrap_or_else(|| fallback.into());
                record_error(dir, Some(&message));
                out(false, if code == Some(429) { "rate_limited" } else { "error" }, false, Some(message))
            }
        }
    }

    fn send_queue(&self, dir: &Path, settings: &Settings, lock: &Path) -> Result<Value> {
        let (mut sent, mut dropped) = (0, 0);
        let mut last_error = None;
        let out = |ok: bool, status: &str, sent: usize, queued: usize, auth: bool, error: Option<String>| json!({ "ok": ok, "status": status, "sent": sent, "queued": queued, "auth_error": auth, "error": error });
        // a long send keeps saying it is alive, so no one else takes the lock
        let touch = || {
            if let Ok(file) = std::fs::File::options().write(true).open(lock) {
                let _ = file.set_modified(std::time::SystemTime::now());
            }
        };
        loop {
            touch();
            if !online(dir) {
                return Ok(out(false, "offline", sent, queued(dir), false, Some("online lookups are off".into())));
            }
            let Some(item) = load_queue(dir).items.into_iter().next() else {
                if sent > 0 && dropped == 0 && settings.last_error.is_some() {
                    record_error(dir, None);
                }
                let label = if sent > 0 {
                    "sent"
                } else if dropped > 0 {
                    "dropped"
                } else {
                    "empty"
                };
                return Ok(out(dropped == 0, label, sent, 0, false, last_error));
            };
            let listen = json!({ "listened_at": item.at, "track_metadata": item.meta });
            let body = json!({ "listen_type": "single", "payload": [listen] });
            let reply = self.request("POST", SUBMIT, &settings.token, Some(&body));
            touch();
            match reply.status {
                Some(200) => {
                    let remaining = pop(dir, &item.key(), true)?;
                    sent += 1;
                    if remaining == 0 {
                        continue;
                    }
                    let mut wait = 1.0;
                    if reply.remaining == Some(0) {
                        if let Some(reset) = reply.reset_in {
                            if reset > MAX_RATE_WAIT {
                                record_error(dir, Some("rate limit reached"));
                                let error = Some("rate limit reached".into());
                                return Ok(out(false, "rate_limited", sent, remaining, false, error));
                            }
                            wait = f64::max(wait, reset.max(0) as f64);
                        }
                    }
                    self.web.pause(wait);
                }
                Some(401) => {
                    let message = reply.error.unwrap_or_else(|| "HTTP 401".into());
                    mark_auth_error(dir, &message);
                    return Ok(out(false, "auth_error", sent, queued(dir), true, Some(message)));
                }
                Some(400) => {
                    pop(dir, &item.key(), false)?;
                    dropped += 1;
                    let message = reply.error.unwrap_or_else(|| "HTTP 400".into());
                    record_error(dir, Some(&message));
                    last_error = Some(message);
                }
                code => {
                    let (label, fallback) =
                        if code == Some(429) { ("rate_limited", "HTTP 429") } else { ("queued", "request failed") };
                    let message = reply.error.unwrap_or_else(|| fallback.into());
                    record_error(dir, Some(&message));
                    return Ok(out(false, label, sent, queued(dir), false, Some(message)));
                }
            }
        }
    }

    /// The answer when nothing may be sent right now.
    fn stopped(dir: &Path, status: &str, ok: bool, auth: bool, error: Option<String>) -> Value {
        json!({ "ok": ok, "status": status, "sent": 0, "queued": queued(dir), "auth_error": auth, "error": error })
    }

    fn flush(&self, dir: &Path) -> Result<Value> {
        let settings = load_settings(dir);
        if !online(dir) {
            return Ok(Self::stopped(dir, "offline", false, false, Some("online lookups are off".into())));
        }
        if !(settings.enabled && !settings.token.is_empty()) {
            return Ok(Self::stopped(dir, "disabled", false, false, None));
        }
        if settings.auth_error {
            return Ok(Self::stopped(dir, "auth_error", false, true, Some(settings.auth_message())));
        }
        let lock = dir.join("scrobble_flush.lock");
        match datafile::locked(&lock, 0.0, || self.send_queue(dir, &settings, &lock)) {
            Err(e) if e.starts_with("lock timed out") => Ok(Self::stopped(dir, "busy", true, false, None)),
            other => other,
        }
    }

    fn listen(&self, dir: &Path, meta: Option<Value>, request: &Request) -> Result<Value> {
        let settings = load_settings(dir);
        let ignored = |status: &str| Ok(Self::stopped(dir, status, true, false, None));
        if request.skipped {
            return ignored("ignored");
        }
        if let Some(played) = request.played {
            let threshold = request.duration_of.filter(|d| *d > 0.0).map_or(240.0, |d| f64::min(d / 2.0, 240.0));
            if !(played > 0.0 && played >= threshold.max(30.0)) {
                return ignored("ignored");
            }
        }
        let Some(meta) = meta else {
            return Ok(Self::stopped(dir, "invalid_track", false, false, Some("missing artist or title".into())));
        };
        let at = match request.at {
            None => Some(datafile::now() as i64),
            Some(at) => stamp(&json!(at)),
        };
        let Some(at) = at else {
            let error = Some("invalid listened_at timestamp".into());
            return Ok(Self::stopped(dir, "invalid_timestamp", false, false, error));
        };
        let item = Item { at, meta };
        let (state, count) = change_queue(dir, |queue| {
            let key = item.key();
            if queue.recent.contains(&key) {
                "duplicate"
            } else if queue.items.iter().any(|i| i.key() == key) {
                "already_queued"
            } else {
                queue.items.push(item);
                "queued"
            }
        })?;
        if state == "duplicate" {
            return Ok(json!({ "ok": true, "status": "duplicate", "sent": 0, "queued": count, "auth_error": false,
                "error": null }));
        }
        if settings.auth_error {
            return Ok(json!({ "ok": false, "status": "auth_error", "sent": 0, "queued": count, "auth_error": true,
                "error": settings.auth_message() }));
        }
        self.flush(dir)
    }
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    /// status, set_enabled, disconnect, login, check_token, flush, playing_now or listen
    mode: String,
    token: Option<String>,
    on: Option<bool>,
    song: Option<String>,
    artist: Option<String>,
    title: Option<String>,
    album: Option<String>,
    duration: Option<f64>,
    played: Option<f64>,
    at: Option<f64>,
    #[serde(default)]
    skipped: bool,
    api_base: Option<String>,
    canned: Option<HashMap<String, Canned>>,
    #[serde(skip)]
    duration_of: Option<f64>,
}

/// HTTPS only; plain HTTP just for this PC.
fn api_base(given: Option<&str>) -> Result<String> {
    let text = given.unwrap_or(API_BASE).trim();
    let parsed = url::Url::parse(text).map_err(|_| "invalid API base URL".to_string())?;
    let local = matches!(parsed.host_str(), Some("127.0.0.1" | "localhost" | "[::1]"));
    if parsed.host_str().is_some() && (parsed.scheme() == "https" || (parsed.scheme() == "http" && local)) {
        return Ok(text.trim_end_matches('/').to_string());
    }
    Err("HTTPS is required for scrobble API".to_string())
}

/// The song given by name, else found by its path. Returns what may be sent, and the length.
fn track(dir: &Path, r: &Request) -> Result<(Option<Value>, Option<f64>)> {
    let named = |v: &Option<String>| v.clone().unwrap_or_default();
    let (artist, title, album, duration) = if !named(&r.artist).is_empty() || !named(&r.title).is_empty() {
        (named(&r.artist), named(&r.title), named(&r.album), r.duration)
    } else {
        let Some(song) = r.song.as_deref().filter(|s| !s.is_empty()) else { return Ok((None, None)) };
        let store = Store::open(&dir.join("taste.db"))?;
        let Some(t) = crate::lyrics::track_for(&store, song)? else { return Ok((None, None)) };
        (t.artist.unwrap_or_default(), t.title.unwrap_or_default(), t.album.unwrap_or_default(), t.duration)
    };
    let ms = duration.filter(|d| d.is_finite() && *d > 0.0).map(|d| (d * 1000.0).round_ties_even() as i64);
    Ok((metadata(&artist, &title, &album, ms), duration))
}

pub fn run(mut r: Request) -> Result<Value> {
    let dir = r.data_dir.clone();
    let dir = dir.as_path();
    let client = Client { web: Web::new(r.canned.take()), base: api_base(r.api_base.as_deref())? };
    let token = r.token.clone().unwrap_or_default();
    let mut answer = match r.mode.as_str() {
        "status" => status(dir),
        "set_enabled" => {
            save_settings(dir, Change { enabled: Some(r.on.ok_or("on or off?")?), ..Change::default() })?;
            status(dir)
        }
        "disconnect" => {
            save_settings(
                dir,
                Change {
                    enabled: Some(false),
                    token: Some(""),
                    user: Some(""),
                    auth_error: Some(false),
                    last_error: Some(None),
                },
            )?;
            change_queue(dir, |queue| queue.items.clear())?;
            status(dir)
        }
        "login" => {
            let checked = client.check_token(dir, &token);
            if checked["ok"] == true && checked["valid"] == true {
                let user = checked["user_name"].as_str().unwrap_or("");
                save_settings(
                    dir,
                    Change {
                        enabled: Some(true),
                        token: Some(&token),
                        user: Some(user),
                        auth_error: Some(false),
                        last_error: Some(None),
                    },
                )?;
                json!({ "ok": true, "user_name": user, "error": null })
            } else {
                let error = checked["error"].as_str().filter(|e| !e.is_empty()).unwrap_or("invalid token");
                json!({ "ok": false, "user_name": null, "error": error })
            }
        }
        "check_token" => {
            let token = r.token.clone().unwrap_or_else(|| load_settings(dir).token);
            client.check_token(dir, &token)
        }
        "flush" => client.flush(dir)?,
        mode @ ("playing_now" | "listen") => {
            let settings = load_settings(dir);
            let playing = mode == "playing_now";
            if !(online(dir) && settings.enabled && !settings.token.is_empty()) {
                let (status, error) =
                    if online(dir) { ("disabled", None) } else { ("offline", Some("online lookups are off")) };
                let mut out = json!({ "ok": false, "status": status, "auth_error": false, "error": error });
                if !playing {
                    out["sent"] = json!(0);
                    out["queued"] = json!(queued(dir));
                }
                out
            } else {
                let (meta, duration) = track(dir, &r)?;
                r.duration_of = duration;
                if playing {
                    client.playing_now(dir, meta)
                } else {
                    client.listen(dir, meta, &r)?
                }
            }
        }
        other => return Err(format!("unknown mode: {other}")),
    };
    answer["asked"] = json!(client.web.seen());
    Ok(answer)
}

#[cfg(test)]
mod tests {
    use std::io::{Read, Write};

    /// A real request over HTTP to this computer: what the made-up answers of scrobble_compare.py cannot show.
    #[test]
    fn the_token_really_is_sent() {
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let base = format!("http://{}", listener.local_addr().unwrap());
        let server = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut got = Vec::new();
            let mut piece = [0u8; 1024];
            while !got.windows(4).any(|w| w == b"\r\n\r\n") {
                match stream.read(&mut piece).unwrap() {
                    0 => break,
                    n => got.extend_from_slice(&piece[..n]),
                }
            }
            let body = r#"{"valid": true, "user_name": "Ana"}"#;
            let reply = format!("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}", body.len());
            stream.write_all(reply.as_bytes()).unwrap();
            String::from_utf8_lossy(&got).to_lowercase()
        });
        let dir = std::env::temp_dir().join(format!("midnight-test-token-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let request =
            serde_json::json!({ "data_dir": dir, "mode": "check_token", "token": "secret-abc", "api_base": base });
        let answer = super::run(serde_json::from_value(request).unwrap()).unwrap();
        let sent = server.join().unwrap();
        std::fs::remove_dir_all(dir).unwrap();
        assert_eq!(answer["valid"], true, "{answer}");
        assert!(sent.contains("authorization: token secret-abc") && sent.contains("user-agent: "), "{sent}");
    }
}
