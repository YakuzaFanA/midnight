//! phone_sync.py: the on-demand LAN server the phone syncs with, and the merge behind it.

use crate::datafile::{read_json_kept, write_private, write_text};
use crate::library::{path_key, read_roots, read_text, Result, Roots, Store};
use crate::scan;
use crate::taste::{song_key, Track};
use indexmap::{IndexMap, IndexSet};
use rustls::pki_types::pem::PemObject;
use rustls::pki_types::{CertificateDer, PrivateKeyDer};
use serde::Deserialize;
use serde_json::{json, Map, Value};
use sha2::{Digest, Sha256};
use std::collections::{HashMap, HashSet};
use std::io::{Read, Seek, SeekFrom, Write};
use std::net::{TcpListener, TcpStream, UdpSocket};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, UNIX_EPOCH};

const PORT: u16 = 47829;
const MAX_BODY: u64 = 64 * 1024 * 1024;
const MAX_SONG: u64 = 2 * 1024 * 1024 * 1024;
const KEEP_FREE: u64 = 1024 * 1024 * 1024;
const MAX_HEAD: usize = 64 * 1024;
const LETTERS: &[u8; 32] = b"23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
const CODE_TRIES: u32 = 5;
const IDLE: Duration = Duration::from_secs(300);
const CHUNK: usize = 256 * 1024;

fn hex(bytes: &[u8]) -> String {
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}

fn digest(value: &str) -> String {
    hex(&Sha256::digest(value.as_bytes()))
}

/// 64 lowercase hex digits: what the phone and this PC call a song or a play.
fn is_id(value: &str) -> bool {
    value.len() == 64 && value.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

fn random<const N: usize>() -> Result<[u8; N]> {
    let mut bytes = [0u8; N];
    getrandom::getrandom(&mut bytes).map_err(|e| e.to_string())?;
    Ok(bytes)
}

// ---------------------------------------------------------------- the library as the phone sees it

#[derive(Clone, Default)]
struct Info {
    title: String,
    artist: String,
    album: String,
    genre: String,
    duration: f64,
}

/// (name, kind, [(path, song)]) of a playlist file in Midnight's own format.
type Lists = Vec<(String, String, Vec<(String, Info)>)>;

fn playlists_from(path: &Path) -> Lists {
    let mut lists: Lists = Vec::new();
    let mut current = false;
    for line in read_text(path).split(['\n', '\r']) {
        let row: Vec<&str> = line.split('\t').collect();
        if row[0] == "P" {
            current = row.len() >= 3;
            if current {
                lists.push((row[1].to_string(), row[2].to_string(), Vec::new()));
            }
        } else if row[0] == "T" && row.len() >= 7 && current {
            let info = Info {
                title: row[2].to_string(),
                artist: row[3].to_string(),
                genre: row[4].to_string(),
                duration: row[6].trim().parse::<i64>().unwrap_or(0).max(0) as f64,
                album: row.get(8).unwrap_or(&"").to_string(),
            };
            if let Some(list) = lists.last_mut() {
                list.2.push((row[1].to_string(), info));
            }
        }
    }
    lists
}

/// A file as it was when offered to the phone.
#[derive(Clone)]
struct Served {
    path: PathBuf,
    size: u64,
    stamp: String,
}

fn stamp_of(info: &std::fs::Metadata) -> String {
    let nanos = |t: std::io::Result<std::time::SystemTime>| {
        t.ok().map_or(0, |t| match t.duration_since(UNIX_EPOCH) {
            Ok(after) => after.as_nanos() as i128,
            Err(before) => -(before.duration().as_nanos() as i128),
        })
    };
    #[cfg(unix)]
    let file = {
        use std::os::unix::fs::MetadataExt;
        format!("{}:{}", info.dev(), info.ino())
    };
    #[cfg(not(unix))]
    let file = nanos(info.created()).to_string();
    format!("{}:{}:{file}", info.len(), nanos(info.modified()))
}

/// The real place of a file (links followed), without Windows' \\?\ prefix.
fn resolve(path: &Path) -> Option<PathBuf> {
    let full = std::fs::canonicalize(path).ok()?;
    let text = full.to_string_lossy();
    Some(match (text.strip_prefix(r"\\?\UNC\"), text.strip_prefix(r"\\?\")) {
        (Some(share), _) => PathBuf::from(format!(r"\\{share}")),
        (None, Some(plain)) => PathBuf::from(plain),
        _ => full,
    })
}

struct Library {
    tracks: IndexMap<String, Info>,
    files: IndexMap<String, Served>,
    /// known to Midnight, outside the music folders
    outside: HashSet<String>,
}

fn database_rows(db: &Path) -> Result<Vec<(String, Info)>> {
    let flags = rusqlite::OpenFlags::SQLITE_OPEN_READ_ONLY;
    let connection = rusqlite::Connection::open_with_flags(db, flags).map_err(|e| e.to_string())?;
    connection.busy_timeout(Duration::from_secs(5)).map_err(|e| e.to_string())?;
    let mut query = connection
        .prepare("select id, title, artist, album, genre, duration from tracks")
        .map_err(|e| e.to_string())?;
    let rows = query
        .query_map([], |row| {
            let text = |n: usize| row.get::<_, Option<String>>(n).map(Option::unwrap_or_default);
            let info = Info {
                title: text(1)?,
                artist: text(2)?,
                album: text(3)?,
                genre: text(4)?,
                duration: row.get::<_, Option<f64>>(5)?.unwrap_or(0.0),
            };
            Ok((row.get::<_, String>(0)?, info))
        })
        .map_err(|e| e.to_string())?;
    rows.collect::<std::result::Result<_, _>>().map_err(|e| e.to_string())
}

fn read_library(folder: &Path) -> Result<Library> {
    let mut tracks: IndexMap<String, Info> = IndexMap::new();
    let (mut inside, mut elsewhere) = (HashSet::new(), HashSet::new());
    for source in ["home.tsv", "added_songs.tsv", "user_playlists.tsv"] {
        for (_, kind, rows) in playlists_from(&folder.join(source)) {
            let users = source == "user_playlists.tsv";
            if (kind == "library" && !users) || (kind == "user" && users) {
                inside.extend(rows.iter().map(|r| r.0.clone()));
            }
            tracks.extend(rows);
        }
    }
    for line in read_text(&folder.join("added_songs.tsv")).split(['\n', '\r']) {
        let row: Vec<&str> = line.split('\t').collect();
        if row.len() > 1 && row[0] == "T" && Path::new(row[1]).is_file() {
            inside.insert(row[1].to_string());
        }
    }
    let db = folder.join("taste.db");
    if db.is_file() {
        let roots = read_roots(folder);
        let holds = Roots::new(&roots);
        for (path, row) in database_rows(&db)? {
            let info = tracks.entry(path.clone()).or_default();
            for (into, from) in [
                (&mut info.title, row.title),
                (&mut info.artist, row.artist),
                (&mut info.album, row.album),
                (&mut info.genre, row.genre),
            ] {
                if !from.is_empty() {
                    *into = from;
                }
            }
            if row.duration != 0.0 {
                info.duration = row.duration;
            }
            if !roots.is_empty() {
                if holds.holds(&path) { &mut inside } else { &mut elsewhere }.insert(path);
            }
        }
    }
    let mut names: Vec<&String> = inside.union(&elsewhere).collect();
    names.sort();
    let mut files = IndexMap::new();
    for name in names {
        let path = Path::new(name);
        if !path.is_absolute() || !scan::is_song(path) {
            continue;
        }
        let Some(real) = resolve(path) else { continue };
        let Ok(info) = real.metadata() else { continue };
        if scan::is_song(&real) && info.is_file() && info.len() > 0 {
            files.insert(name.clone(), Served { path: real, size: info.len(), stamp: stamp_of(&info) });
        }
        tracks.entry(name.clone()).or_default();
    }
    let outside = elsewhere.difference(&inside).cloned().collect();
    Ok(Library { tracks, files, outside })
}

/// Where songs that are gone from their place may be now: the nearest folder above each that is still there.
fn moved_to<'a>(paths: impl Iterator<Item = &'a String>) -> Vec<String> {
    let home =
        std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" }).map(PathBuf::from).unwrap_or_default();
    let home = path_key(&home.to_string_lossy());
    let mut found = std::collections::BTreeSet::new();
    for path in paths.map(Path::new) {
        if path.is_absolute() && scan::is_song(path) && !path.exists() {
            if let Some(above) = path.ancestors().skip(1).find(|p| p.is_dir()) {
                let above_text = above.to_string_lossy().into_owned();
                // never a whole drive or user folder
                if above.parent().is_some() && !Roots::new(std::slice::from_ref(&above_text)).holds(&home) {
                    found.insert(above_text);
                }
            }
        }
    }
    found.into_iter().collect()
}

/// The first music folder the user chose: songs from the phone go into its "From phone" folder.
fn music_folder(folder: &Path) -> Option<String> {
    read_text(&folder.join("music_dirs.txt"))
        .split(['\n', '\r'])
        .map(str::trim)
        .find(|f| !f.is_empty() && !f.starts_with('#') && Path::new(f).is_dir())
        .map(String::from)
}

// ---------------------------------------------------------------- matching the phone's songs with this PC's

#[derive(Clone)]
struct Print {
    title: String,
    artist: String,
    album: String,
    duration_ms: i64,
    size: u64,
    name: String,
    extension: String,
}

impl Print {
    fn key(&self) -> Option<(String, String)> {
        song_key(&Track { title: Some(self.title.clone()), artist: Some(self.artist.clone()), ..Track::default() })
    }

    fn to_value(&self) -> Map<String, Value> {
        let value = json!({ "title": self.title, "artist": self.artist, "album": self.album, "durationMs": self.duration_ms,
            "size": self.size, "name": self.name });
        value.as_object().cloned().unwrap_or_default()
    }
}

fn file_name(path: &str) -> String {
    Path::new(path).file_name().map_or_else(String::new, |n| n.to_string_lossy().into_owned())
}

fn file_stem(path: &str) -> String {
    Path::new(path).file_stem().map_or_else(String::new, |n| n.to_string_lossy().into_owned())
}

fn print_of(info: &Info, path: &str, size: u64) -> Print {
    Print {
        title: if info.title.is_empty() { file_stem(path) } else { info.title.clone() },
        artist: info.artist.clone(),
        album: info.album.clone(),
        duration_ms: (info.duration * 1000.0).round_ties_even() as i64,
        size,
        name: file_name(path),
        extension: String::new(),
    }
}

fn same_length(a: &Print, b: &Print) -> bool {
    a.duration_ms == 0 || b.duration_ms == 0 || a.duration_ms.abs_diff(b.duration_ms) <= 1500
}

/// Equal size and length is as good as equal content, unless both are tagged with another title by another artist
/// (two CBR songs of one length can share a size). In WAV the length alone sets the size, so the name must match too.
fn same_file(a: &Print, phone: &Print) -> bool {
    let name = phone.name.to_lowercase();
    let other_song = matches!((a.key(), phone.key()), (Some(k), Some(o)) if !k.1.is_empty() && !o.1.is_empty() && k.0 != o.0 && k.1 != o.1);
    a.size == phone.size
        && !other_song
        && (phone.extension != "wav" || (!name.is_empty() && name == a.name.to_lowercase()))
        && (a.duration_ms == 0 || phone.duration_ms == 0 || a.duration_ms.abs_diff(phone.duration_ms) <= 500)
}

/// The same title and length where one artist name only adds words to the other, or one has none.
fn same_title(a: &Print, b: &Print) -> bool {
    if a.duration_ms == 0 || b.duration_ms == 0 || a.duration_ms.abs_diff(b.duration_ms) > 100 {
        return false;
    }
    let (Some(key), Some(other)) = (a.key(), b.key()) else { return false };
    if key.0 != other.0 {
        return false;
    }
    let (short, long) =
        if key.1.chars().count() <= other.1.chars().count() { (&key.1, &other.1) } else { (&other.1, &key.1) };
    short.is_empty() || format!("{long} ").starts_with(&format!("{short} "))
}

// ---------------------------------------------------------------- what the phone sent

struct PhonePlay {
    song: String,
    at: i64,
    listened: Value,
    duration: Value,
    id: String,
}

struct PhoneData {
    songs: IndexMap<String, Print>,
    liked: Vec<String>,
    playlists: Vec<(String, Vec<String>)>,
    plays: Vec<PhonePlay>,
}

/// The request as sent: a JSON value would sort the songs, and their order decides which of two copies is asked for.
#[derive(Deserialize)]
struct Body {
    version: f64,
    songs: IndexMap<String, Value>,
    liked: Value,
    playlists: Vec<Value>,
    plays: Vec<Value>,
}

fn phone_data(json: &[u8]) -> Option<PhoneData> {
    let body: Body = serde_json::from_slice(json).ok()?;
    if body.version != 1.0 {
        return None;
    }
    let text = |v: &Value| v.as_str().map(String::from);
    let list = |v: &Value| v.as_array()?.iter().map(text).collect::<Option<Vec<_>>>();
    let mut songs = IndexMap::new();
    for (id, fp) in &body.songs {
        let number = |k: &str| fp[k].as_u64().filter(|n| *n <= i64::MAX as u64);
        let loose = |k: &str| fp[k].as_str().unwrap_or("").to_string();
        let print = Print {
            title: text(&fp["title"])?,
            artist: text(&fp["artist"])?,
            album: text(&fp["album"])?,
            duration_ms: number("durationMs")? as i64,
            size: number("size")?,
            name: loose("name"),
            extension: loose("extension"),
        };
        songs.insert(id.clone(), print);
    }
    let mut playlists = Vec::new();
    for p in &body.playlists {
        let name = text(&p["name"])?;
        if name.trim().is_empty() || name.contains(['\t', '\r', '\n', '\0']) {
            return None;
        }
        playlists.push((name, list(&p["tracks"])?));
    }
    let mut plays = Vec::new();
    for p in &body.plays {
        let [song, at, listened, duration, id] = p.as_array()?.as_slice() else { return None };
        if ![listened, duration].iter().all(|v| v.as_f64().is_some_and(|n| n >= 0.0)) {
            return None;
        }
        plays.push(PhonePlay {
            song: text(song)?,
            at: at.as_u64().filter(|n| *n <= i64::MAX as u64)? as i64,
            listened: listened.clone(),
            duration: duration.clone(),
            id: text(id).filter(|i| is_id(i))?,
        });
    }
    Some(PhoneData { songs, liked: list(&body.liked)?, playlists, plays })
}

// ---------------------------------------------------------------- the play log

/// (path, song, [at, listened, duration, id]) for every whole, usable line of plays.jsonl.
fn play_rows(path: &Path) -> Result<Vec<(String, Info, [Value; 4])>> {
    let bytes = match std::fs::read(path) {
        Ok(bytes) => bytes,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(Vec::new()),
        Err(e) => return Err(e.to_string()),
    };
    let mut rows = Vec::new();
    let mut offset = 0;
    for line in bytes.split_inclusive(|b| *b == b'\n') {
        if !line.ends_with(b"\n") {
            break;
        }
        let mut legacy = Sha256::new();
        legacy.update(format!("{offset}:"));
        legacy.update(line);
        offset += line.len();
        let Ok(Value::Object(row)) = serde_json::from_slice::<Value>(line) else { continue };
        let id = match row.get("syncId") {
            None => hex(&legacy.finalize()),
            Some(Value::String(id)) => id.clone(),
            Some(_) => continue,
        };
        let number = |k: &str| {
            match row.get(k)? {
                Value::Number(n) => n.as_f64(),
                Value::String(s) => s.trim().parse().ok(),
                Value::Bool(b) => Some(f64::from(u8::from(*b))),
                _ => None,
            }
            .filter(|n: &f64| n.is_finite() && *n >= 0.0)
        };
        let (Some(song), Some(at), Some(listened), Some(duration)) =
            (row.get("path").and_then(Value::as_str), number("at"), number("listened"), number("duration"))
        else {
            continue;
        };
        if !is_id(&id) {
            continue;
        }
        let field = |k: &str| row.get(k).and_then(Value::as_str).unwrap_or("").to_string();
        let info = Info {
            title: field("title"),
            artist: field("artist"),
            album: field("album"),
            genre: field("genre"),
            duration,
        };
        rows.push((song.to_string(), info, [json!(at as i64), json!(listened), json!(duration), json!(id)]));
    }
    Ok(rows)
}

fn append_plays(path: &Path, lines: &[String]) -> Result<()> {
    if lines.is_empty() {
        return Ok(());
    }
    let fail = |e: std::io::Error| format!("{}: {e}", path.display());
    let existing = match std::fs::File::open(path) {
        Ok(file) => Some(file),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => None,
        Err(e) => return Err(fail(e)),
    };
    if let Some(mut existing) = existing {
        if existing.seek(SeekFrom::End(0)).map_err(fail)? > 0 {
            let mut last = [0u8; 1];
            existing.seek(SeekFrom::End(-1)).map_err(fail)?;
            existing.read_exact(&mut last).map_err(fail)?;
            if last != *b"\n" {
                return Err("the play log has an unfinished line".to_string());
            }
        }
    }
    let mut log = std::fs::OpenOptions::new().append(true).create(true).open(path).map_err(fail)?;
    for line in lines {
        log.write_all(format!("{line}\n").as_bytes()).map_err(fail)?;
    }
    log.sync_all().map_err(fail)
}

// ---------------------------------------------------------------- the merge

/// What Midnight has been asked to add: (batch, liked paths, {playlist name: paths}).
fn pending_merge(path: &Path) -> (String, Vec<String>, IndexMap<String, Vec<String>>) {
    let (mut batch, mut likes, mut lists) = (String::new(), Vec::new(), IndexMap::new());
    for (name, kind, rows) in playlists_from(path) {
        let paths = rows.into_iter().map(|r| r.0);
        match kind.as_str() {
            "id" => batch = name,
            "likes" => likes = paths.collect(),
            _ => {
                lists.insert(name, paths.collect());
            }
        }
    }
    (batch, likes, lists)
}

/// The request to Midnight, in the format of its own playlist files.
fn merge_text(
    batch: &str,
    likes: &[String],
    lists: &IndexMap<String, Vec<String>>,
    tracks: &IndexMap<String, Info>,
) -> String {
    let mut lines = vec![format!("P\t{batch}\tid")];
    let liked = [("Liked Songs", "likes", likes)];
    let users = lists.iter().map(|(name, paths)| (name.as_str(), "user", paths.as_slice()));
    let flat = |text: &str| text.replace(['\t', '\r', '\n'], " ");
    for (name, kind, paths) in liked.into_iter().chain(users) {
        lines.push(format!("P\t{name}\t{kind}"));
        for path in paths {
            let info = tracks.get(path).cloned().unwrap_or_default();
            let title = if info.title.is_empty() { file_stem(path) } else { flat(&info.title) };
            lines.push(format!(
                "T\t{path}\t{title}\t{}\t{}\t0\t{}\t\t{}",
                flat(&info.artist),
                flat(&info.genre),
                info.duration.round_ties_even() as i64,
                flat(&info.album)
            ));
        }
    }
    lines.join("\n") + "\n"
}

/// Where a song from the phone is put together, or None when it can't be taken. Nothing the phone wrote is in the name.
fn upload_path(root: Option<&str>, identity: &str, fp: &Print) -> Option<String> {
    let extension = fp.extension.as_str();
    if !is_id(identity) || fp.size == 0 || fp.size > MAX_SONG || !scan::EXTENSIONS.contains(&extension) {
        return None;
    }
    let name = format!("{}-{}.{extension}", &identity[..24], fp.size);
    Some(Path::new(root?).join("From phone").join(name).to_string_lossy().into_owned())
}

/// Where the songs sent earlier are, by their upload_path.
fn arrived(folder: &Path) -> Result<Map<String, Value>> {
    // a damaged file is moved aside; one that can't be read is an error, so it is never overwritten as if empty
    read_json_kept(&folder.join("phone_sync_files.json"))
}

/// A song the phone has and this PC wants: (the part file without ".part", its print).
type Wanted = IndexMap<String, (String, Print)>;

fn received(wanted: &Wanted, identity: &str) -> u64 {
    let Some((target, fp)) = wanted.get(identity) else { return 0 };
    let size = std::fs::metadata(format!("{target}.part")).map_or(0, |m| m.len());
    if size < fp.size {
        size
    } else {
        0
    } // whole, but never put in place: take it again
}

#[derive(Default)]
struct SyncData {
    folder: PathBuf,
    served: HashMap<String, Served>,
    wanted: Wanted,
}

enum Trouble {
    /// the phone sent something that makes no sense
    Request,
    /// this PC could not do it
    Here(String),
}

impl From<String> for Trouble {
    fn from(e: String) -> Trouble {
        Trouble::Here(e)
    }
}

fn unique(items: impl IntoIterator<Item = String>) -> IndexSet<String> {
    items.into_iter().collect()
}

impl SyncData {
    fn merge(&mut self, body: &[u8]) -> std::result::Result<Value, Trouble> {
        let phone = phone_data(body).ok_or(Trouble::Request)?;
        let folder = self.folder.clone();
        let Library { mut tracks, files, outside } = read_library(&folder)?;
        // Songs on disk by name and size: a damaged one is in no library, and the PC still has it
        let mut places = read_roots(&folder);
        places.extend(moved_to(tracks.keys()));
        let on_disk: HashSet<(String, u64)> = scan::audio_files(&places)
            .iter()
            .filter_map(|p| Some((file_name(p).to_lowercase(), std::fs::metadata(p).ok()?.len())))
            .collect();
        let log = folder.join("plays.jsonl");
        let desktop_likes: Vec<String> = unique(
            read_text(&folder.join("likes.txt")).split(['\n', '\r']).filter(|l| !l.is_empty()).map(String::from),
        )
        .into_iter()
        .collect();
        let mut desktop_lists: IndexMap<String, Vec<String>> = IndexMap::new();
        for (name, kind, rows) in playlists_from(&folder.join("user_playlists.tsv")) {
            if kind == "user" {
                desktop_lists.entry(name).or_default().extend(rows.into_iter().map(|r| r.0));
            }
        }
        let pending_path = folder.join("sync_merge.tsv");
        let (batch, mut old_likes, mut old_lists) = pending_merge(&pending_path);
        let seen_path = folder.join("phone_sync_seen.json");
        let before = read_json_kept(&seen_path)?;
        let mut had: IndexMap<String, Vec<String>> = before
            .get("had")
            .and_then(Value::as_object)
            .map(|o| {
                o.iter()
                    .map(|(k, v)| {
                        (
                            k.clone(),
                            v.as_array().into_iter().flatten().filter_map(Value::as_str).map(String::from).collect(),
                        )
                    })
                    .collect()
            })
            .unwrap_or_default();
        let batch = if batch == read_text(&folder.join("sync_merge.applied")).trim() {
            if Some(batch.as_str()) != before.get("batch").and_then(Value::as_str) {
                // Midnight has added these since the last sync
                had.entry(String::new()).or_default().extend(old_likes.iter().cloned());
                for (name, paths) in &old_lists {
                    had.entry(name.clone()).or_default().extend(paths.iter().cloned());
                }
            }
            old_likes.clear();
            old_lists.clear();
            json!(batch)
        } else {
            before.get("batch").cloned().unwrap_or(Value::Null)
        };
        let mut events = play_rows(&log)?;
        for (path, info, _) in &events {
            tracks.entry(path.clone()).or_insert_with(|| info.clone());
        }
        for path in desktop_likes.iter().chain(&old_likes).chain(old_lists.values().flatten()) {
            if !path.is_empty() {
                tracks.entry(path.clone()).or_default();
            }
        }

        let prints: IndexMap<String, Print> = tracks
            .iter()
            .map(|(path, info)| (path.clone(), print_of(info, path, files.get(path).map_or(0, |f| f.size))))
            .collect();
        let mut by_key: HashMap<Option<(String, String)>, Vec<&String>> = HashMap::new();
        let mut by_size: HashMap<u64, Vec<&String>> = HashMap::new();
        let mut by_title: HashMap<Option<String>, Vec<&String>> = HashMap::new();
        for (path, fp) in &prints {
            if files.contains_key(path) {
                let key = fp.key();
                by_title.entry(key.as_ref().map(|k| k.0.clone())).or_default().push(path);
                by_key.entry(key).or_default().push(path);
                by_size.entry(fp.size).or_default().push(path);
            }
        }
        let mut matched: HashMap<&String, String> = HashMap::new();
        let mut wanted = Wanted::new();
        let mut wanted_by_size: HashMap<u64, Vec<Print>> = HashMap::new();
        let mut wanted_by_key: HashMap<(String, String), Vec<Print>> = HashMap::new();
        let mut wanted_by_title: HashMap<String, Vec<Print>> = HashMap::new();
        let root = music_folder(&folder);
        let arrived = arrived(&folder)?;
        for (identity, fp) in &phone.songs {
            let target = upload_path(root.as_deref(), identity, fp);
            let kept = target.as_ref().and_then(|t| arrived.get(t)).and_then(Value::as_str);
            if let Some(kept) = kept.filter(|k| files.contains_key(*k)) {
                matched.insert(identity, kept.to_string()); // it came from this phone before, and may have new tags since
                continue;
            }
            // Title, artist and length decide; failing that, the same file, or same_title, is the same song
            let key = fp.key();
            let title = key.as_ref().map(|k| k.0.clone());
            let mut same: Vec<&String> = Vec::new();
            if key.is_some() {
                same.extend(by_key.get(&key).into_iter().flatten().filter(|p| same_length(&prints[**p], fp)));
            }
            same.extend(by_size.get(&fp.size).into_iter().flatten().filter(|p| same_file(&prints[**p], fp)));
            same.extend(by_title.get(&title).into_iter().flatten().filter(|p| same_title(&prints[**p], fp)));
            // the copy in the music folder first
            if let Some(best) = same.iter().min_by_key(|p| outside.contains(**p)) {
                matched.insert(identity, (*best).clone());
            } else if on_disk.contains(&(fp.name.to_lowercase(), fp.size)) {
                continue;
            } else if let Some(target) = target {
                let twice = wanted_by_size.get(&fp.size).into_iter().flatten().any(|other| same_file(other, fp))
                    || key
                        .as_ref()
                        .and_then(|k| wanted_by_key.get(k))
                        .into_iter()
                        .flatten()
                        .any(|other| same_length(other, fp))
                    || title
                        .as_ref()
                        .and_then(|k| wanted_by_title.get(k))
                        .into_iter()
                        .flatten()
                        .any(|other| same_title(other, fp));
                if !kept.is_some_and(|k| Path::new(k).exists()) && !twice {
                    wanted_by_size.entry(fp.size).or_default().push(fp.clone());
                    if let Some(key) = key.clone() {
                        wanted_by_title.entry(key.0.clone()).or_default().push(fp.clone());
                        wanted_by_key.entry(key).or_default().push(fp.clone());
                    }
                    wanted.insert(identity.clone(), (target, fp.clone()));
                }
            }
        }
        self.wanted = wanted;

        let paths = |ids: &[String]| ids.iter().filter_map(|i| matched.get(i).cloned()).collect::<Vec<_>>();
        // Likes are under "" here. What this PC had at an earlier sync and has no more was removed on it: it stays removed
        let mut here = IndexMap::from([(String::new(), desktop_likes.clone())]);
        here.extend(desktop_lists.clone());
        let mut theirs = IndexMap::from([(String::new(), paths(&phone.liked))]);
        for (name, ids) in &phone.playlists {
            theirs.entry(name.clone()).or_default().extend(paths(ids));
        }
        let holds = |map: &IndexMap<String, Vec<String>>, name: &str, path: &String| {
            map.get(name).is_some_and(|l| l.contains(path))
        };
        let mut seen: IndexMap<String, Vec<String>> = IndexMap::new();
        for name in unique(had.keys().chain(here.keys()).cloned()) {
            if here.contains_key(&name) || theirs.contains_key(&name) {
                let all = had.get(&name).into_iter().flatten().chain(here.get(&name).into_iter().flatten()).cloned();
                let kept = unique(all)
                    .into_iter()
                    .filter(|p| holds(&here, &name, p) || holds(&theirs, &name, p) || !files.contains_key(p))
                    .collect();
                seen.insert(name, kept);
            }
        }
        let now = json!({ "batch": batch, "had": seen });
        if now.as_object() != Some(&before) {
            write_text(&seen_path, &now.to_string())?;
        }

        let additions = |name: &str, old: &[String]| {
            let new = theirs.get(name).into_iter().flatten().filter(|p| !holds(&seen, name, p));
            unique(old.iter().chain(new).cloned()).into_iter().filter(|p| !holds(&here, name, p)).collect::<Vec<_>>()
        };
        let added_likes = additions("", &old_likes);
        let mut added_lists: IndexMap<String, Vec<String>> = IndexMap::new();
        for name in unique(old_lists.keys().chain(phone.playlists.iter().map(|p| &p.0)).cloned()) {
            let added = additions(&name, old_lists.get(&name).map_or(&[][..], Vec::as_slice));
            let wanted_list = if here.contains_key(&name) { !added.is_empty() } else { !seen.contains_key(&name) };
            if wanted_list {
                added_lists.insert(name, added);
            }
        }
        if added_likes != old_likes || added_lists != old_lists {
            write_text(&pending_path, &merge_text(&hex(&random::<16>()?), &added_likes, &added_lists, &tracks))?;
        }

        let mut known: HashSet<String> = events.iter().filter_map(|e| e.2[3].as_str().map(String::from)).collect();
        let mut lines = Vec::new();
        for play in &phone.plays {
            let Some(path) = matched.get(&play.song) else { continue };
            if known.contains(&play.id) {
                continue;
            }
            let info = tracks.get(path).cloned().unwrap_or_default();
            lines.push(json!({ "title": info.title, "artist": info.artist, "album": info.album, "genre": info.genre, "path": path,
                "at": play.at, "listened": play.listened, "duration": play.duration, "syncId": play.id }).to_string());
            known.insert(play.id.clone());
            events.push((
                path.clone(),
                info,
                [json!(play.at), play.listened.clone(), play.duration.clone(), json!(play.id)],
            ));
        }
        append_plays(&log, &lines)?;

        let ids: HashMap<&String, String> = tracks.keys().map(|p| (p, digest(p))).collect();
        let mut catalog = Vec::new();
        let mut served = HashMap::new();
        for (path, file) in &files {
            if outside.contains(path) {
                continue; // the phone is only offered what is in the library
            }
            let file_id = digest(&format!("{}{}", ids[path], file.stamp));
            let mut entry = prints[path].to_value();
            entry.insert("id".into(), json!(file_id));
            entry.insert("song".into(), json!(ids[path]));
            let extension = file.path.extension().map_or_else(String::new, |e| e.to_string_lossy().to_lowercase());
            entry.insert("extension".into(), json!(extension));
            entry.insert("genre".into(), json!(tracks[path].genre));
            catalog.push(Value::Object(entry));
            served.insert(file_id, file.clone());
        }
        self.served = served;
        for (name, entries) in &added_lists {
            desktop_lists.entry(name.clone()).or_default().extend(entries.iter().cloned());
        }
        let known_ids =
            |paths: &mut dyn Iterator<Item = &String>| paths.filter_map(|p| ids.get(p).cloned()).collect::<Vec<_>>();
        let playlists: Vec<Value> = desktop_lists
            .iter()
            .map(|(name, entries)| {
                let entries = unique(entries.iter().cloned());
                json!({ "id": digest(name), "name": name, "tracks": known_ids(&mut entries.iter()) })
            })
            .collect();
        let songs: Map<String, Value> =
            prints.iter().map(|(p, fp)| (ids[p].clone(), Value::Object(fp.to_value()))).collect();
        let plays: Vec<Value> =
            events.iter().filter_map(|(path, _, v)| Some(json!([ids.get(path)?, v[0], v[1], v[2], v[3]]))).collect();
        let want: Vec<Value> =
            self.wanted.keys().map(|i| json!({ "id": i, "offset": received(&self.wanted, i) })).collect();
        Ok(json!({ "version": 1, "songs": songs, "catalog": catalog,
            "liked": known_ids(&mut desktop_likes.iter().chain(&added_likes)), "playlists": playlists, "plays": plays,
            "wanted": want }))
    }

    /// A song has arrived whole: the phone's tags go into Midnight's library with it.
    fn keep(&mut self, identity: &str) -> Result<()> {
        let Some((part, fp)) = self.wanted.get(identity).cloned() else { return Ok(()) };
        let target = final_path(&part, &fp.name);
        std::fs::rename(format!("{part}.part"), &target).map_err(|e| e.to_string())?;
        self.wanted.shift_remove(identity);
        let mut all = arrived(&self.folder)?;
        all.insert(part, json!(target));
        write_text(&self.folder.join("phone_sync_files.json"), &Value::Object(all).to_string())?;
        let tags = scan::find_ffprobe().and_then(|p| scan::probe_tags(&p, &target));
        let mut store = Store::open(&self.folder.join("taste.db"))?;
        store.all_or_nothing(|store| {
            store.add_track(&target)?;
            for (field, value) in tags.iter().flat_map(|t| &t.text) {
                store.set_text(&target, field, value)?;
            }
            for (field, value) in [("title", &fp.title), ("artist", &fp.artist), ("album", &fp.album)] {
                if !value.is_empty() {
                    store.set_text(&target, field, value)?;
                }
            }
            let seconds = if fp.duration_ms > 0 {
                Some(fp.duration_ms as f64 / 1000.0)
            } else {
                tags.as_ref().map(|t| t.duration)
            };
            store.set_number(&target, "duration", seconds)
        })
    }
}

/// A name Windows cannot give a file.
fn is_reserved(name: &str) -> bool {
    if name.is_empty() || name.ends_with([' ', '.']) || name.chars().any(|c| c < ' ' || "<>:\"/\\|?*".contains(c)) {
        return true;
    }
    let base = name.split('.').next().unwrap_or("").trim_end_matches(' ').to_uppercase();
    let device = |prefix: &str| {
        base.strip_prefix(prefix)
            .is_some_and(|n| matches!(n, "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" | "¹" | "²" | "³"))
    };
    matches!(base.as_str(), "CON" | "PRN" | "AUX" | "NUL" | "CONIN$" | "CONOUT$") || device("COM") || device("LPT")
}

/// ("name", ".ext"), where dots at the start of a name do not begin an extension.
fn split_extension(name: &str) -> (&str, &str) {
    match name.rfind('.') {
        Some(at) if name[..at].chars().any(|c| c != '.') => name.split_at(at),
        _ => (name, ""),
    }
}

/// The song's own file name when Windows can take it, numbered when another file has it.
fn final_path(target: &str, name: &str) -> String {
    let coded = file_name(target);
    let folder = Path::new(target).parent().map(Path::to_path_buf).unwrap_or_default();
    let (mut stem, mut extension) = split_extension(name);
    let long = target.chars().count().saturating_sub(coded.chars().count()) + stem.chars().count() > 230;
    if is_reserved(&format!("{stem}{extension}")) || long || extension.to_lowercase() != split_extension(&coded).1 {
        (stem, extension) = split_extension(&coded);
    }
    let mut path = folder.join(format!("{stem}{extension}"));
    let mut number = 1;
    while path.exists() {
        number += 1;
        path = folder.join(format!("{stem} ({number}){extension}"));
    }
    path.to_string_lossy().into_owned()
}

/// Learns about songs put in the music folders since the last scan, so the phone does not send them again.
fn scan_folders(folder: &Path, stopping: &AtomicBool) -> Result<()> {
    let mut store = Store::open(&folder.join("taste.db"))?;
    scan::scan_until(&mut store, &read_roots(folder), usize::MAX, stopping)?;
    Ok(())
}

// ---------------------------------------------------------------- the server

/// This PC's address on the network it reaches others through. Connecting a UDP socket sends nothing.
fn lan_address() -> Option<std::net::Ipv4Addr> {
    let probe = UdpSocket::bind("0.0.0.0:0").ok()?;
    probe.connect("192.0.2.1:9").ok()?;
    match probe.local_addr().ok()?.ip() {
        std::net::IpAddr::V4(ip) => Some(ip),
        std::net::IpAddr::V6(_) => None,
    }
}

/// The 10 letters typed on the phone: the last half of this PC's address (the phone has the first half) and a secret.
fn new_code(address: std::net::Ipv4Addr) -> Result<String> {
    let parts = address.octets();
    let secret = u64::from_le_bytes(random::<8>()?) & ((1 << 34) - 1);
    let value = (u64::from(parts[2]) << 8 | u64::from(parts[3])) << 34 | secret;
    Ok((0..10).map(|i| LETTERS[(value >> (45 - 5 * i) & 31) as usize] as char).collect())
}

/// Shows that the sender knows the code, for this certificate only. Slow on purpose, so it can't be guessed in time.
fn code_proof(code: &str, pin: &[u8], message: &str) -> Result<String> {
    use hmac::{Hmac, Mac};
    let mut key = [0u8; 32];
    pbkdf2::pbkdf2_hmac::<Sha256>(code.as_bytes(), pin, 200_000, &mut key);
    let mut mac = Hmac::<Sha256>::new_from_slice(&key).map_err(|e| e.to_string())?;
    mac.update(message.as_bytes());
    Ok(hex(&mac.finalize().into_bytes()))
}

#[cfg(all(test, unix))]
#[test]
fn phone_keeps_its_private_certificate() {
    use std::os::unix::fs::PermissionsExt;
    let dir = std::env::temp_dir().join(format!("midnight-phone-test-{}", std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    let (_, fingerprint) = tls(&dir).unwrap();
    let pem = dir.join("phone_sync.pem");
    assert_eq!(std::fs::metadata(&pem).unwrap().permissions().mode() & 0o077, 0);
    assert_eq!(tls(&dir).unwrap().1, fingerprint);
    std::fs::remove_file(pem).unwrap();
    std::fs::remove_dir(dir).unwrap();
}

/// The server's TLS settings and the fingerprint of its certificate, which is made once and then kept.
fn tls(folder: &Path) -> Result<(Arc<rustls::ServerConfig>, Vec<u8>)> {
    let pem = folder.join("phone_sync.pem");
    if !pem.exists() {
        let made =
            rcgen::generate_simple_self_signed(vec!["Midnight Phone Sync".to_string()]).map_err(|e| e.to_string())?;
        write_private(&pem, &format!("{}{}", made.cert.pem(), made.key_pair.serialize_pem()))?;
    }
    let text = std::fs::read(&pem).map_err(|e| e.to_string())?;
    let certificate = CertificateDer::from_pem_slice(&text).map_err(|e| e.to_string())?;
    let key = PrivateKeyDer::from_pem_slice(&text).map_err(|e| e.to_string())?;
    let fingerprint = Sha256::digest(&certificate).to_vec();
    #[allow(deprecated)] // ring, as the web lookups use
    let provider = Arc::new(rustls::crypto::ring::default_provider());
    let config = rustls::ServerConfig::builder_with_provider(provider)
        .with_safe_default_protocol_versions()
        .map_err(|e| e.to_string())?
        .with_no_client_auth()
        .with_single_cert(vec![certificate], key)
        .map_err(|e| e.to_string())?;
    Ok((Arc::new(config), fingerprint))
}

/// A connection that gives up when the server is stopped, when nothing arrives for 8 s, or, until the headers are in,
/// 30 s after it was opened. The TLS handshake reads through this too.
struct Timed {
    socket: TcpStream,
    stopping: Arc<AtomicBool>,
    head_by: Option<Instant>,
}

impl Read for Timed {
    fn read(&mut self, buffer: &mut [u8]) -> std::io::Result<usize> {
        use std::io::ErrorKind::{Interrupted, TimedOut, WouldBlock};
        let quiet = Instant::now();
        loop {
            if self.stopping.load(Ordering::Relaxed)
                || self.head_by.is_some_and(|t| Instant::now() > t)
                || quiet.elapsed() > Duration::from_secs(8)
            {
                return Err(TimedOut.into());
            }
            match self.socket.read(buffer) {
                Err(e) if matches!(e.kind(), Interrupted | TimedOut | WouldBlock) => {}
                other => return other,
            }
        }
    }
}

impl Write for Timed {
    fn write(&mut self, data: &[u8]) -> std::io::Result<usize> {
        self.socket.write(data)
    }

    fn flush(&mut self) -> std::io::Result<()> {
        self.socket.flush()
    }
}

type Stream = rustls::StreamOwned<rustls::ServerConnection, Timed>;

struct Server {
    folder: PathBuf,
    code: String,
    fingerprint: Vec<u8>,
    pair_proof: String,
    secret: String,
    wrong_codes: u32,
    keep_free: Arc<AtomicU64>,
    last_use: Instant,
    data: SyncData,
    stopping: Arc<AtomicBool>,
    finished: Arc<AtomicBool>,
}

struct Head {
    method: String,
    path: String,
    headers: HashMap<String, String>,
    /// bytes of the body that came with the headers
    extra: Vec<u8>,
}

fn read_head(stream: &mut Stream) -> Option<Head> {
    let mut got = Vec::new();
    let mut piece = [0u8; 4096];
    let end = loop {
        if let Some(at) = got.windows(4).position(|w| w == b"\r\n\r\n") {
            break at;
        }
        if got.len() > MAX_HEAD {
            return None;
        }
        match stream.read(&mut piece) {
            Ok(0) | Err(_) => return None,
            Ok(n) => got.extend_from_slice(&piece[..n]),
        }
    };
    stream.sock.head_by = None;
    let extra = got.split_off(end + 4);
    let text = String::from_utf8_lossy(&got[..end]).into_owned();
    let mut lines = text.split("\r\n");
    let mut first = lines.next()?.split(' ');
    let (method, path) = (first.next()?.to_string(), first.next()?.to_string());
    let headers =
        lines.filter_map(|l| l.split_once(':')).map(|(k, v)| (k.trim().to_lowercase(), v.trim().to_string())).collect();
    Some(Head { method, path, headers, extra })
}

fn send_head(stream: &mut Stream, status: u16, kind: &str, length: u64, more: &str) -> std::io::Result<()> {
    write!(
        stream,
        "HTTP/1.1 {status} -\r\nContent-Type: {kind}\r\nContent-Length: {length}\r\n{more}Connection: close\r\n\r\n"
    )
}

fn reply(stream: &mut Stream, status: u16, data: Value) -> std::io::Result<()> {
    let body = data.to_string();
    send_head(stream, status, "application/json", body.len() as u64, "")?;
    stream.write_all(body.as_bytes())?;
    stream.flush()
}

/// The next piece of a request body: first what came with the headers, then from the connection.
fn body_piece(stream: &mut Stream, extra: &mut Vec<u8>, buffer: &mut [u8], most: u64) -> usize {
    let most = buffer.len().min(usize::try_from(most).unwrap_or(usize::MAX));
    if !extra.is_empty() {
        let n = extra.len().min(most);
        buffer[..n].copy_from_slice(&extra[..n]);
        extra.drain(..n);
        return n;
    }
    stream.read(&mut buffer[..most]).unwrap_or(0)
}

impl Server {
    fn authorized(&mut self, head: &Head, secret: &str) -> bool {
        let given = head.headers.get("authorization").map_or("", String::as_str);
        // compared by their hashes, so the time taken says nothing about the secret
        let yes = !secret.is_empty() && Sha256::digest(given) == Sha256::digest(format!("Bearer {secret}"));
        if yes {
            self.last_use = Instant::now();
        }
        yes
    }

    fn handle(&mut self, stream: &mut Stream, mut head: Head) -> std::io::Result<()> {
        match head.method.as_str() {
            "POST" => self.post(stream, &mut head),
            "PUT" => self.put(stream, &mut head),
            "GET" => self.get(stream, &head),
            _ => reply(stream, 501, json!({})),
        }
    }

    fn post(&mut self, stream: &mut Stream, head: &mut Head) -> std::io::Result<()> {
        if head.path == "/pair" {
            let proof = self.pair_proof.clone();
            if !self.authorized(head, &proof) {
                self.wrong_codes += 1;
                let last = !proof.is_empty() && self.wrong_codes >= CODE_TRIES;
                let sent = reply(stream, 401, json!({}));
                if last {
                    self.stopping.store(true, Ordering::Relaxed);
                }
                return sent;
            }
            let made = random::<32>().map(|b| hex(&b)).and_then(|secret| {
                write_private(&self.folder.join("phone_sync.secret"), &secret)?;
                let proof = code_proof(&self.code, &self.fingerprint, &format!("pc {secret}"))?;
                Ok((secret, proof))
            });
            let Ok((secret, proof)) = made else { return reply(stream, 503, json!({})) };
            self.secret = secret.clone();
            self.pair_proof.clear();
            return reply(stream, 200, json!({ "secret": secret, "proof": proof }));
        }
        let secret = self.secret.clone();
        if !self.authorized(head, &secret) {
            return reply(stream, 401, json!({}));
        }
        match head.path.as_str() {
            "/done" => {
                self.finished.store(true, Ordering::Relaxed);
                self.stopping.store(true, Ordering::Relaxed);
                reply(stream, 200, json!({}))
            }
            "/sync" => {
                let length = head
                    .headers
                    .get("content-length")
                    .and_then(|v| v.parse::<u64>().ok())
                    .filter(|n| (1..=MAX_BODY).contains(n));
                let Some(length) = length else { return reply(stream, 400, json!({})) };
                if scan_folders(&self.folder, &self.stopping).is_err() {
                    return reply(stream, 503, json!({}));
                }
                let mut body = Vec::new();
                let mut buffer = vec![0u8; CHUNK];
                while (body.len() as u64) < length && !self.stopping.load(Ordering::Relaxed) {
                    let n = body_piece(stream, &mut head.extra, &mut buffer, length - body.len() as u64);
                    if n == 0 {
                        return Ok(());
                    }
                    body.extend_from_slice(&buffer[..n]);
                    self.last_use = Instant::now();
                }
                if (body.len() as u64) < length || self.stopping.load(Ordering::Relaxed) {
                    return reply(stream, 503, json!({}));
                }
                match self.data.merge(&body) {
                    Ok(answer) => reply(stream, 200, answer),
                    Err(Trouble::Request) => reply(stream, 400, json!({})),
                    Err(Trouble::Here(_)) => reply(stream, 503, json!({})),
                }
            }
            _ => reply(stream, 404, json!({})),
        }
    }

    /// Takes the rest of a refused upload, so the phone gets to read the refusal.
    fn swallow(&mut self, stream: &mut Stream, head: &mut Head, mut left: u64) {
        let mut buffer = vec![0u8; CHUNK];
        while left > 0 && !self.stopping.load(Ordering::Relaxed) {
            let n = body_piece(stream, &mut head.extra, &mut buffer, left);
            if n == 0 {
                break;
            }
            left -= n as u64;
            self.last_use = Instant::now();
        }
    }

    fn put(&mut self, stream: &mut Stream, head: &mut Head) -> std::io::Result<()> {
        let secret = self.secret.clone();
        if !self.authorized(head, &secret) {
            return reply(stream, 401, json!({}));
        }
        let identity = head.path.strip_prefix("/song/").unwrap_or("").to_string();
        let Some((target, size)) = self.data.wanted.get(&identity).map(|(t, fp)| (t.clone(), fp.size)) else {
            return reply(stream, 404, json!({}));
        };
        let mut offset = received(&self.data.wanted, &identity);
        let range = head.headers.get("content-range").and_then(|v| {
            let (from, rest) = v.strip_prefix("bytes ")?.split_once('-')?;
            let (to, total) = rest.split_once('/')?;
            let number = |n: &str| {
                (n.len() <= 19 && n.bytes().all(|b| b.is_ascii_digit())).then(|| n.parse::<u64>().ok()).flatten()
            };
            Some((number(from)?, number(to)?, number(total)?))
        });
        let length = head.headers.get("content-length").cloned().unwrap_or_default();
        let from = match range {
            Some((from, to, total))
                if from <= size
                    && to.checked_add(1) == Some(size)
                    && total == size
                    && length == (size - from).to_string() =>
            {
                from
            }
            _ => return reply(stream, 400, json!({})),
        };
        if from != offset {
            return reply(stream, 409, json!({ "offset": offset }));
        }
        let folder = Path::new(&target).parent().map(Path::to_path_buf).unwrap_or_default();
        let free = std::fs::create_dir_all(&folder).and_then(|()| fs4::available_space(&folder));
        let Ok(free) = free else { return reply(stream, 503, json!({})) };
        let mut buffer = vec![0u8; CHUNK];
        if free < self.keep_free.load(Ordering::Relaxed).saturating_add(size - offset) {
            // The phone reads the answer only after sending: hang up with its bytes unread and it never gets it
            reply(stream, 507, json!({}))?;
            self.swallow(stream, head, size - offset);
            return Ok(());
        }
        let part = format!("{target}.part");
        let mut options = std::fs::OpenOptions::new();
        if offset > 0 {
            options.append(true)
        } else {
            options.write(true).create(true).truncate(true)
        };
        let Ok(mut out) = options.open(&part) else { return reply(stream, 503, json!({})) };
        while offset < size && !self.stopping.load(Ordering::Relaxed) {
            let n = body_piece(stream, &mut head.extra, &mut buffer, size - offset);
            if n == 0 {
                return Ok(()); // the phone went away: it carries on from here next time
            }
            if out.write_all(&buffer[..n]).is_err() {
                reply(stream, 503, json!({}))?;
                self.swallow(stream, head, size - offset - n as u64);
                return Ok(());
            }
            offset += n as u64;
            self.last_use = Instant::now();
        }
        if out.sync_all().is_err() {
            return reply(stream, 503, json!({}));
        }
        drop(out);
        if offset == size && self.data.keep(&identity).is_err() {
            return reply(stream, 503, json!({}));
        }
        reply(stream, if offset == size { 200 } else { 503 }, json!({}))
    }

    fn get(&mut self, stream: &mut Stream, head: &Head) -> std::io::Result<()> {
        let secret = self.secret.clone();
        if !self.authorized(head, &secret) {
            return reply(stream, 401, json!({}));
        }
        let item = head.path.strip_prefix("/song/").and_then(|id| self.data.served.get(id)).cloned();
        let file =
            item.as_ref().filter(|f| resolve(&f.path).as_ref() == Some(&f.path)).map(|f| std::fs::File::open(&f.path));
        let (Some(item), Some(Ok(mut file))) = (item, file) else { return reply(stream, 404, json!({})) };
        let unchanged = |file: &std::fs::File| file.metadata().is_ok_and(|m| stamp_of(&m) == item.stamp);
        if !unchanged(&file) {
            return reply(stream, 409, json!({}));
        }
        let size = item.size;
        let asked = head.headers.get("range");
        let from = asked.and_then(|r| {
            r.strip_prefix("bytes=")?
                .strip_suffix('-')
                .filter(|n| n.bytes().all(|b| b.is_ascii_digit()))?
                .parse::<u64>()
                .ok()
        });
        if asked.is_some() && from.is_none_or(|f| f >= size) {
            return reply(stream, 416, json!({}));
        }
        let offset = from.unwrap_or(0);
        let (status, more) = match asked {
            Some(_) => (206, format!("Content-Range: bytes {offset}-{}/{size}\r\n", size - 1)),
            None => (200, String::new()),
        };
        send_head(stream, status, "application/octet-stream", size - offset, &more)?;
        file.seek(SeekFrom::Start(offset))?;
        let mut left = size - offset;
        let mut buffer = vec![0u8; CHUNK];
        while left > 0 && !self.stopping.load(Ordering::Relaxed) {
            let most = buffer.len().min(usize::try_from(left).unwrap_or(usize::MAX));
            let n = file.read(&mut buffer[..most])?;
            if n == 0 {
                break;
            }
            left -= n as u64;
            if left == 0 && !unchanged(&file) {
                break;
            }
            stream.write_all(&buffer[..n])?;
            self.last_use = Instant::now();
        }
        stream.flush()
    }

    fn run(mut self, listener: TcpListener, config: Arc<rustls::ServerConfig>) {
        self.last_use = Instant::now();
        while !self.stopping.load(Ordering::Relaxed) && self.last_use.elapsed() < IDLE {
            let Ok((connection, _)) = listener.accept() else {
                std::thread::sleep(Duration::from_millis(50));
                continue;
            };
            if connection.set_nonblocking(false).is_err()
                || connection.set_read_timeout(Some(Duration::from_millis(200))).is_err()
                || connection.set_write_timeout(Some(Duration::from_secs(8))).is_err()
            {
                continue;
            }
            let Ok(tls) = rustls::ServerConnection::new(config.clone()) else { continue };
            let head_by = Some(Instant::now() + Duration::from_secs(30));
            let timed = Timed { socket: connection, stopping: self.stopping.clone(), head_by };
            let mut stream = rustls::StreamOwned::new(tls, timed);
            // one request that goes wrong must not end the server
            let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                if let Some(head) = read_head(&mut stream) {
                    let _ = self.handle(&mut stream, head);
                }
                stream.conn.send_close_notify();
                let _ = stream.flush();
                drain(&mut stream.sock.socket);
            }));
        }
    }
}

/// Reads a little of what the other side still sends: closing with bytes unread resets the connection, and the answer
/// is lost.
fn drain(connection: &mut TcpStream) {
    let _ = connection.shutdown(std::net::Shutdown::Write);
    let _ = connection.set_read_timeout(Some(Duration::from_millis(500)));
    let started = Instant::now();
    let mut buffer = [0u8; 4096];
    let mut left = 256 * 1024;
    while left > 0 && started.elapsed() < Duration::from_secs(2) {
        match connection.read(&mut buffer) {
            Ok(0) | Err(_) => break,
            Ok(n) => left -= n.min(left),
        }
    }
}

struct Running {
    stopping: Arc<AtomicBool>,
    finished: Arc<AtomicBool>,
    keep_free: Arc<AtomicU64>,
    /// None while the first folder scan runs
    thread: Option<std::thread::JoinHandle<()>>,
}

/// The one server this DLL runs, by data folder.
static SERVERS: Mutex<Option<HashMap<String, Running>>> = Mutex::new(None);
static STARTING: Mutex<()> = Mutex::new(());

fn server_key(folder: &Path) -> String {
    path_key(&folder.to_string_lossy())
}

fn lifecycle() -> std::sync::MutexGuard<'static, ()> {
    STARTING.lock().unwrap_or_else(std::sync::PoisonError::into_inner)
}

/// Tells the server, or the start still scanning, to give up.
fn ask_to_stop(folder: &Path) {
    if let Some(found) = SERVERS.lock().ok().as_ref().and_then(|s| s.as_ref()?.get(&server_key(folder))) {
        found.stopping.store(true, Ordering::Relaxed);
    }
}

/// Waits for the server to be gone, port and all. Only with the lifecycle lock held.
fn remove(folder: &Path) -> bool {
    let running = SERVERS.lock().ok().and_then(|mut s| s.as_mut()?.remove(&server_key(folder)));
    running.is_some_and(|r| {
        r.stopping.store(true, Ordering::Relaxed);
        if let Some(thread) = r.thread {
            let _ = thread.join();
        }
        r.finished.load(Ordering::Relaxed)
    })
}

fn stop(folder: &Path) -> bool {
    ask_to_stop(folder);
    let _one = lifecycle();
    remove(folder)
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    mode: String,
    /// for tests: listen here instead of on every address at the phone's port, and keep this much disk free
    bind: Option<String>,
    keep_free: Option<u64>,
    /// the phone's JSON, as text
    body: Option<String>,
    #[serde(default)]
    target: String,
    #[serde(default)]
    name: String,
}

fn listen(address: &str) -> Result<TcpListener> {
    let fail = |e: std::io::Error| format!("{address}: {e}");
    let at: std::net::SocketAddr = address.parse().map_err(|e| format!("{address}: {e}"))?;
    let socket = socket2::Socket::new(socket2::Domain::for_address(at), socket2::Type::STREAM, None).map_err(fail)?;
    #[cfg(windows)]
    {
        use std::os::windows::io::AsRawSocket;
        #[link(name = "ws2_32")]
        extern "system" {
            fn setsockopt(socket: usize, level: i32, name: i32, value: *const u8, length: i32) -> i32;
        }
        // SOL_SOCKET, SO_EXCLUSIVEADDRUSE
        let on = 1i32.to_ne_bytes();
        // SAFETY: the socket is open and on is the 4 bytes its length says
        if unsafe { setsockopt(socket.as_raw_socket() as usize, 0xffff, !4, on.as_ptr(), 4) } != 0 {
            return Err(fail(std::io::Error::last_os_error()));
        }
    }
    #[cfg(unix)]
    socket.set_reuse_address(true).map_err(fail)?;
    socket.bind(&at.into()).map_err(fail)?;
    socket.listen(8).map_err(fail)?;
    Ok(socket.into())
}

fn start(r: &Request) -> Result<Value> {
    ask_to_stop(&r.data_dir);
    let _one = lifecycle();
    let folder = r.data_dir.clone();
    remove(&folder);
    // listed before the slow work, so that a stop asked meanwhile is seen
    let (stopping, finished) = (Arc::new(AtomicBool::new(false)), Arc::new(AtomicBool::new(false)));
    let keep_free = Arc::new(AtomicU64::new(r.keep_free.unwrap_or(KEEP_FREE)));
    let entry =
        Running { stopping: stopping.clone(), finished: finished.clone(), keep_free: keep_free.clone(), thread: None };
    SERVERS.lock().map_err(|e| e.to_string())?.get_or_insert_with(HashMap::new).insert(server_key(&folder), entry);
    let started = launch(r, &folder, stopping, finished, keep_free);
    if started.is_err() {
        remove(&folder);
    }
    started
}

fn launch(
    r: &Request,
    folder: &Path,
    stopping: Arc<AtomicBool>,
    finished: Arc<AtomicBool>,
    keep_free: Arc<AtomicU64>,
) -> Result<Value> {
    let folder = folder.to_path_buf();
    std::fs::create_dir_all(&folder).map_err(|e| e.to_string())?;
    let address = r.bind.clone().unwrap_or_else(|| format!("0.0.0.0:{PORT}"));
    let listener = listen(&address)?;
    listener.set_nonblocking(true).map_err(|e| e.to_string())?;
    let port = listener.local_addr().map_err(|e| e.to_string())?.port();
    let (config, fingerprint) = tls(&folder)?;
    let code = new_code(lan_address().unwrap_or(std::net::Ipv4Addr::LOCALHOST))?;
    let server = Server {
        folder: folder.clone(),
        pair_proof: code_proof(&code, &fingerprint, "phone")?,
        code: code.clone(),
        fingerprint: fingerprint.clone(),
        secret: read_text(&folder.join("phone_sync.secret")).trim().to_string(),
        wrong_codes: 0,
        keep_free,
        last_use: Instant::now(),
        data: SyncData { folder: folder.clone(), ..SyncData::default() },
        stopping: stopping.clone(),
        finished,
    };
    scan_folders(&folder, &stopping)?;
    if stopping.load(Ordering::Relaxed) {
        return Err("stopped while starting".to_string());
    }
    let mut servers = SERVERS.lock().map_err(|e| e.to_string())?;
    let Some(running) = servers.as_mut().and_then(|s| s.get_mut(&server_key(&folder))) else {
        return Err("stopped while starting".to_string());
    };
    running.thread = Some(std::thread::spawn(move || server.run(listener, config)));
    Ok(json!({ "code": code, "port": port, "fingerprint": hex(&fingerprint) }))
}

/// Modes: start, status, stop. The rest are for tests: merge, scan, final_path, keep_free.
pub fn run(r: Request) -> Result<Value> {
    match r.mode.as_str() {
        "start" => start(&r),
        "status" => {
            let servers = SERVERS.lock().map_err(|e| e.to_string())?;
            let found = servers.as_ref().and_then(|s| s.get(&server_key(&r.data_dir)));
            Ok(json!({ "running": found.is_some_and(|f| !f.thread.as_ref().is_some_and(|t| t.is_finished())),
                "finished": found.is_some_and(|f| f.finished.load(Ordering::Relaxed)) }))
        }
        "keep_free" => {
            let servers = SERVERS.lock().map_err(|e| e.to_string())?;
            if let Some(found) = servers.as_ref().and_then(|s| s.get(&server_key(&r.data_dir))) {
                found.keep_free.store(r.keep_free.unwrap_or(KEEP_FREE), Ordering::Relaxed);
            }
            Ok(json!({}))
        }
        "stop" => Ok(json!({ "finished": stop(&r.data_dir) })),
        "merge" => {
            let mut data = SyncData { folder: r.data_dir.clone(), ..SyncData::default() };
            match data.merge(r.body.as_deref().unwrap_or("").as_bytes()) {
                Ok(answer) => Ok(answer),
                Err(Trouble::Request) => Err("invalid sync data".to_string()),
                Err(Trouble::Here(e)) => Err(e),
            }
        }
        "scan" => {
            scan_folders(&r.data_dir, &AtomicBool::new(false))?;
            Ok(json!({}))
        }
        "final_path" => Ok(json!({ "path": final_path(&r.target, &r.name) })),
        other => Err(format!("unknown mode: {other}")),
    }
}
