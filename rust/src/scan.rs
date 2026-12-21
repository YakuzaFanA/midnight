//! engine/ingest.py, likes.py, the folder scan in library.py and the tempo measuring in bpm.py.

use crate::library::{normcase, path_key, read_roots, read_text, text_lines, Result, Store};
use crate::taste::Track;
use regex::Regex;
use serde::Deserialize;
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::LazyLock;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const OFFSET_KEY: &str = "plays_offset";
const TAIL_KEY: &str = "plays_tail";
const TAIL_BYTES: usize = 4096;
const LIKES_KEY: &str = "likes_offset";
const STAMP_PREFIX: &str = "scanned:";
const TRIED_PREFIX: &str = "bpm_tried:";
const SCAN_LIMIT: usize = 400;
const SCAN_BATCH: usize = 120;
pub const EXTENSIONS: [&str; 12] =
    ["flac", "mp3", "m4a", "aac", "ogg", "opus", "wav", "wma", "ape", "wv", "alac", "aiff"];

const RATE: f64 = 11025.0;
const HOP: usize = 128;
const FPS: f64 = RATE / HOP as f64;
const SMOOTH_FRAMES: usize = 43;

fn tail_digest(data: &[u8], end: usize) -> String {
    Sha256::digest(&data[end.saturating_sub(TAIL_BYTES)..end]).iter().map(|b| format!("{b:02x}")).collect()
}

/// The finished lines of data: a half-written last one is left for the next call.
fn complete(data: &[u8]) -> &[u8] {
    &data[..data.iter().rposition(|&b| b == b'\n').map_or(0, |i| i + 1)]
}

fn lines(data: &[u8]) -> impl Iterator<Item = &[u8]> {
    data.split(|&b| b == b'\n' || b == b'\r').filter(|l| !l.is_empty())
}

/// Stands in for half a UTF-16 pair from a damaged line: text holding it is dropped, as Python drops what it cannot store.
const DAMAGED: char = '\u{ffff}';

fn storable(text: &str) -> bool {
    !text.contains(DAMAGED)
}

/// One log line as Python's json reads it: a BOM, NaN, Infinity, huge numbers and lone surrogates do not lose the line.
fn parse_line(line: &[u8]) -> Option<Value> {
    let line = line.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(line);
    if let Ok(value) = serde_json::from_slice(line) {
        return Some(value);
    }
    serde_json::from_str(&lenient(std::str::from_utf8(line).ok()?)).ok()
}

fn lenient(line: &str) -> String {
    static PART: LazyLock<Regex> = LazyLock::new(|| {
        Regex::new(concat!(
        r#"(?P<pair>\\u[dD][89abAB][0-9a-fA-F]{2}\\u[dD][c-fC-F][0-9a-fA-F]{2})|(?P<lone>\\u[dD][89a-fA-F][0-9a-fA-F]{2})|(?P<escape>\\.)"#,
        r#"|(?P<quote>")|(?P<number>-?Infinity|NaN|-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)"#)).unwrap()
    });
    let mut inside = false;
    PART.replace_all(line, |found: &regex::Captures| {
        let all = found[0].to_string();
        if found.name("lone").is_some() {
            return r"\uffff".to_string();
        }
        if found.name("quote").is_some() {
            inside = !inside;
        }
        match found.name("number") {
            // {"$nf": "nan"} is read by float() below and is never taken for text
            Some(n) if !inside && !n.as_str().parse::<f64>().is_ok_and(f64::is_finite) => {
                format!(
                    r#"{{"$nf":"{}"}}"#,
                    n.as_str().parse::<f64>().map_or_else(|_| "nan".to_string(), |v| v.to_string())
                )
            }
            _ => all,
        }
    })
    .into_owned()
}

/// float() of number text, underscores between digits included.
fn number_text(text: &str) -> Option<f64> {
    let text = text.trim();
    let digits: Vec<char> = text.chars().collect();
    let joined =
        |i: usize| i > 0 && digits[i - 1].is_ascii_digit() && digits.get(i + 1).is_some_and(char::is_ascii_digit);
    if (0..digits.len()).any(|i| digits[i] == '_' && !joined(i)) {
        return None;
    }
    text.replace('_', "").parse().ok()
}

/// float(value) as Python reads it from JSON: numbers, number text and true/false.
fn float(value: &Value) -> Option<f64> {
    match value {
        Value::Number(n) => n.as_f64(),
        Value::String(s) => number_text(s),
        Value::Object(o) => o.get("$nf")?.as_str()?.parse().ok(),
        Value::Bool(b) => Some(f64::from(u8::from(*b))),
        _ => None,
    }
}

/// Imports the plays added to plays.jsonl since the last call.
pub fn ingest(store: &mut Store, path: &Path) -> Result<usize> {
    if !path.exists() {
        return Ok(0);
    }
    // the log is read inside the lock: another import can finish, and the log grow, while this one waits for it
    store.all_or_nothing(|store| {
        let data = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
        let mut offset: usize = store.get_meta(OFFSET_KEY)?.and_then(|v| v.parse().ok()).unwrap_or(0);
        let saved = store.get_meta(TAIL_KEY)?;
        if offset > data.len() || (offset > 0 && saved.is_some_and(|s| tail_digest(&data, offset) != s)) {
            offset = 0; // another log: read it from the start
        }
        let fresh = complete(&data[offset..]);
        store.set_meta(TAIL_KEY, &tail_digest(&data, offset + fresh.len()))?;
        let mut added = 0;
        for line in lines(fresh) {
            let Some(play) = parse_line(line) else { continue };
            let Some(id) = play["path"].as_str().filter(|p| !p.trim().is_empty() && storable(p)) else { continue };
            let (Some(listened), Some(duration)) = (float(&play["listened"]), float(&play["duration"])) else {
                continue;
            };
            if !(listened.is_finite() && duration.is_finite()) || listened < 0.0 || duration < 0.0 {
                continue;
            }
            store.add_track(id)?;
            for field in ["title", "artist", "album", "genre"] {
                if let Some(text) = play[field].as_str().filter(|t| !t.is_empty() && storable(t)) {
                    store.set_text(id, field, text)?;
                }
            }
            if let Some(bpm) = float(&play["bpm"]).filter(|b| b.is_finite() && *b > 0.0) {
                store.set_number(id, "bpm", Some(bpm))?;
            }
            if duration > 0.0 {
                store.set_number(id, "duration", Some(duration))?;
            }
            let at = float(&play["at"]).filter(|a| a.is_finite() && (0.0..32_503_680_000.0).contains(a));
            let at =
                at.unwrap_or_else(|| SystemTime::now().duration_since(UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64()));
            store.record_play(id, at, listened, duration)?;
            added += 1;
        }
        store.set_meta(OFFSET_KEY, &(offset + fresh.len()).to_string())?;
        Ok(added)
    })
}

/// Imports the like and unlike events added to likes.jsonl; rating <= 0 clears the rating.
pub fn ingest_likes(store: &mut Store, path: &Path) -> Result<usize> {
    if !path.exists() {
        return Ok(0);
    }
    store.all_or_nothing(|store| {
        let data = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
        let mut offset: usize = store.get_meta(LIKES_KEY)?.and_then(|v| v.parse().ok()).unwrap_or(0);
        if offset > data.len() {
            offset = 0;
        }
        let fresh = complete(&data[offset..]);
        let mut applied = 0;
        for line in lines(fresh) {
            let Some(event) = parse_line(line) else { continue };
            let Some(id) = event["path"].as_str().filter(|p| !p.is_empty() && storable(p)) else { continue };
            let Some(raw) = event.get("rating") else { continue };
            let rating = if raw.is_null() {
                None
            } else {
                let Some(value) = float(raw) else { continue };
                if value <= 0.0 {
                    None
                } else if value.is_finite() {
                    Some(value)
                } else {
                    continue;
                }
            };
            store.add_track(id)?;
            store.set_number(id, "rating", rating)?;
            applied += 1;
        }
        store.set_meta(LIKES_KEY, &(offset + fresh.len()).to_string())?;
        Ok(applied)
    })
}

/// Rates every song with a heart (likes.txt) as liked.
pub fn apply_hearts(store: &mut Store, path: &Path) -> Result<()> {
    if !path.is_file() {
        return Ok(());
    }
    let liked: HashSet<String> = text_lines(&read_text(path)).map(normcase).collect();
    store.all_or_nothing(|store| {
        for t in store.tracks()? {
            if t.rating != Some(5.0) && liked.contains(&normcase(&t.id)) {
                store.set_number(&t.id, "rating", Some(5.0))?;
            }
        }
        Ok(())
    })
}

pub fn is_song(path: &Path) -> bool {
    path.extension().and_then(|e| e.to_str()).is_some_and(|e| EXTENSIONS.contains(&e.to_lowercase().as_str()))
}

/// A Windows folder junction (mklink /J): the usual way to keep Music on another drive.
#[cfg(windows)]
fn is_junction(path: &Path) -> bool {
    use std::os::windows::ffi::OsStrExt;
    #[repr(C)]
    struct FindData {
        attributes: u32,
        times_and_size: [u32; 8],
        reparse_tag: u32,
        reserved: u32,
        name: [u16; 260],
        short_name: [u16; 14],
    }
    extern "system" {
        fn FindFirstFileW(name: *const u16, data: *mut FindData) -> isize;
        fn FindClose(handle: isize) -> i32;
    }
    let wide: Vec<u16> = path.as_os_str().encode_wide().chain([0]).collect();
    // SAFETY: FindData matches WIN32_FIND_DATAW, and the name is NUL-terminated
    unsafe {
        let mut data: FindData = std::mem::zeroed();
        let handle = FindFirstFileW(wide.as_ptr(), &mut data);
        if handle == -1 {
            return false;
        }
        FindClose(handle);
        data.reparse_tag == 0xA000_0003 && path.is_dir()
    }
}

#[cfg(not(windows))]
fn is_junction(_: &Path) -> bool {
    false
}

/// os.walk: a folder's own files (sorted), then its sub-folders in the order the system lists them. Links to folders
/// are not followed.
fn walk(folder: &Path, out: &mut Vec<PathBuf>, depth: usize) {
    if depth > 64 {
        return; // a junction pointing back up
    }
    let Ok(entries) = std::fs::read_dir(folder) else { return };
    let (mut files, mut folders) = (Vec::new(), Vec::new());
    for entry in entries.flatten() {
        let Ok(kind) = entry.file_type() else { continue };
        if kind.is_dir() || (kind.is_symlink() && is_junction(&entry.path())) {
            folders.push(entry.path());
        } else if kind.is_file() || entry.path().is_file() {
            files.push(entry.path());
        }
    }
    files.sort_by_key(|p| p.file_name().map(|n| n.to_string_lossy().into_owned()));
    out.extend(files.into_iter().filter(|p| is_song(p)));
    for sub in folders {
        walk(&sub, out, depth + 1);
    }
}

pub fn audio_files(roots: &[String]) -> Vec<String> {
    let mut seen = HashSet::new();
    let mut found = Vec::new();
    for root in roots {
        if !seen.insert(path_key(root)) {
            continue;
        }
        let path = Path::new(root);
        if path.is_file() {
            if is_song(path) {
                found.push(root.clone());
            }
            continue;
        }
        let mut under = Vec::new();
        walk(path, &mut under, 0);
        found.extend(under.into_iter().map(|p| p.to_string_lossy().into_owned()));
    }
    found
}

fn file_stamp(path: &str) -> Option<String> {
    let info = std::fs::metadata(path).ok()?;
    let changed = match info.modified().ok()?.duration_since(UNIX_EPOCH) {
        Ok(after) => after.as_nanos() as i128,
        Err(before) => -(before.duration().as_nanos() as i128),
    };
    Some(format!("{}:{changed}", info.len()))
}

/// Runs a tool with a time limit and no window of its own, and returns what it printed.
pub fn output(program: &Path, args: &[&str], limit: Duration) -> Option<(bool, Vec<u8>)> {
    let mut command = Command::new(program);
    command.args(args).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null());
    #[cfg(windows)]
    std::os::windows::process::CommandExt::creation_flags(&mut command, 0x0800_0000); // CREATE_NO_WINDOW
    let mut child = command.spawn().ok()?;
    let mut pipe = child.stdout.take()?;
    let reader = std::thread::spawn(move || {
        let mut data = Vec::new();
        let _ = std::io::Read::read_to_end(&mut pipe, &mut data);
        data
    });
    let start = Instant::now();
    loop {
        match child.try_wait().ok()? {
            Some(status) => return Some((status.success(), reader.join().ok()?)),
            None if start.elapsed() > limit => {
                let _ = child.kill();
                let _ = child.wait();
                return None;
            }
            None => std::thread::sleep(Duration::from_millis(5)),
        }
    }
}

fn on_path(name: &str) -> Option<PathBuf> {
    let name =
        if cfg!(windows) && !name.to_lowercase().ends_with(".exe") { format!("{name}.exe") } else { name.to_string() };
    if name.contains(['/', '\\']) {
        return Some(PathBuf::from(&name)).filter(|p| p.is_file());
    }
    std::env::split_paths(&std::env::var_os("PATH")?).map(|d| d.join(&name)).find(|p| p.is_file())
}

pub fn find_ffmpeg() -> Option<PathBuf> {
    on_path(&std::env::var("FFMPEG").ok().filter(|v| !v.is_empty()).unwrap_or_else(|| "ffmpeg".to_string()))
}

pub fn find_ffprobe() -> Option<PathBuf> {
    on_path("ffprobe").or_else(|| Some(find_ffmpeg()?.with_file_name("ffprobe.exe")).filter(|p| p.is_file()))
}

pub struct Tags {
    pub duration: f64,
    pub text: Vec<(&'static str, String)>,
}

/// Title, artist, album, genre and length of a song, or None when it cannot be read.
pub fn probe_tags(probe: &Path, path: &str) -> Option<Tags> {
    let args = ["-v", "error", "-show_entries", "format=duration:format_tags", "-of", "json", path];
    let (ok, out) = output(probe, &args, Duration::from_secs(30))?;
    if !ok {
        return None;
    }
    let data: Value = serde_json::from_str(&String::from_utf8_lossy(&out)).ok()?;
    let format = data.get("format")?;
    let tags: HashMap<String, String> = format["tags"]
        .as_object()
        .map(|o| o.iter().filter_map(|(k, v)| Some((k.to_lowercase(), v.as_str()?.to_string()))).collect())
        .unwrap_or_default();
    let duration = float(&format["duration"]).filter(|d| *d > 0.0)?;
    let text = ["title", "artist", "album", "genre"]
        .into_iter()
        .filter_map(|f| tags.get(f).filter(|v| !v.is_empty()).map(|v| (f, v.trim().to_string())))
        .collect();
    Some(Tags { duration, text })
}

/// Adds songs the engine does not know, rereads songs whose file changed, and fills in songs known only by a like.
pub fn scan(store: &mut Store, roots: &[String]) -> Result<usize> {
    scan_until(store, roots, SCAN_LIMIT, &AtomicBool::new(false))
}

pub fn scan_until(store: &mut Store, roots: &[String], limit: usize, stopping: &AtomicBool) -> Result<usize> {
    let mut known: HashMap<String, Track> = store.tracks()?.into_iter().map(|t| (path_key(&t.id), t)).collect();
    let probe = find_ffprobe();
    let mut added = 0;
    let mut stamps: Vec<(String, String)> = Vec::new();
    for path in audio_files(roots) {
        let key = path_key(&path);
        let row = known.get(&key);
        let stamp = file_stamp(&path);
        let has_title = |t: &Track| t.title.as_deref().is_some_and(|t| !t.is_empty());
        if let Some(row) = row.filter(|r| has_title(r)) {
            let saved = store.get_meta(&format!("{STAMP_PREFIX}{}", row.id))?;
            if saved.is_none() || saved == stamp {
                if let (None, Some(stamp)) = (saved, stamp) {
                    stamps.push((row.id.clone(), stamp)); // known from before stamps were kept: counts as read
                }
                continue;
            }
        }
        if added >= limit || stopping.load(Ordering::Relaxed) {
            break;
        }
        let Some(tags) = probe.as_deref().and_then(|p| probe_tags(p, &path)) else { continue };
        let id = row.map_or_else(|| path.clone(), |r| r.id.clone());
        let fill_only = row.filter(|r| !has_title(r)).cloned();
        let missing = |field: &str| {
            fill_only.as_ref().is_none_or(|r| {
                let value = match field {
                    "title" => &r.title,
                    "artist" => &r.artist,
                    "album" => &r.album,
                    _ => &r.genre,
                };
                value.as_deref().is_none_or(str::is_empty)
            })
        };
        let mut text = tags.text;
        if !text.iter().any(|(f, _)| *f == "title") {
            let stem = Path::new(&path).file_stem().map_or_else(String::new, |s| s.to_string_lossy().into_owned());
            text.push(("title", stem));
        }
        store.add_track(&id)?;
        for (field, value) in &text {
            if missing(field) {
                store.set_text(&id, field, value)?;
            }
        }
        if fill_only.as_ref().is_none_or(|r| r.duration.is_none_or(|d| d == 0.0)) {
            store.set_number(&id, "duration", Some(tags.duration))?;
        }
        let title = text.iter().find(|(f, _)| *f == "title").map(|(_, v)| v.clone());
        known.insert(key, Track { id: id.clone(), title, ..Track::default() });
        if let Some(stamp) = stamp {
            stamps.push((id, stamp));
        }
        added += 1;
    }
    if !stamps.is_empty() {
        store.all_or_nothing(|store| {
            for (id, stamp) in &stamps {
                store.set_meta(&format!("{STAMP_PREFIX}{id}"), stamp)?;
            }
            Ok(())
        })?;
    }
    Ok(added)
}

fn prior(bpm: f64) -> f64 {
    (-0.5 * ((bpm / 120.0).log2() / 0.9).powi(2)).exp()
}

/// Tempo in whole BPM from mono 16-bit PCM at RATE, or None when there is no steady beat to find.
pub fn estimate(pcm: &[u8]) -> Option<f64> {
    if (pcm.len() as f64) / 2.0 / RATE < 8.0 {
        return None;
    }
    let samples: Vec<i64> = pcm.as_chunks::<2>().0.iter().map(|b| i64::from(i16::from_le_bytes(*b))).collect();
    let frames = samples.len() / HOP;
    let energy: Vec<f64> = (0..frames)
        .map(|i| {
            let sum: i64 = samples[i * HOP..(i + 1) * HOP].iter().map(|x| x * x).sum();
            (sum as f64 / HOP as f64).ln_1p()
        })
        .collect();
    let flux: Vec<f64> =
        std::iter::once(0.0).chain((1..frames).map(|i| (energy[i] - energy[i - 1]).max(0.0))).collect();
    let mut running = vec![0.0];
    for value in &flux {
        running.push(running[running.len() - 1] + value);
    }
    let onsets: Vec<f64> = flux
        .iter()
        .enumerate()
        .map(|(i, value)| {
            let (low, high) = (i.saturating_sub(SMOOTH_FRAMES), frames.min(i + SMOOTH_FRAMES));
            (value - (running[high] - running[low]) / (high - low) as f64).max(0.0)
        })
        .collect();
    let mut padded = vec![0.0, 0.0];
    padded.extend(&onsets);
    padded.extend([0.0, 0.0]);
    let kernel = [1.0, 2.0, 3.0, 2.0, 1.0];
    let onsets: Vec<f64> = (0..onsets.len())
        .map(|i| crate::taste::python_sum(kernel.iter().enumerate().map(|(j, k)| k * padded[i + j])) / 9.0)
        .collect();
    if onsets.iter().copied().fold(0.0, f64::max) <= 0.0 {
        return None;
    }
    let (first, last) = ((FPS * 60.0 / 200.0) as usize, (FPS * 60.0 / 60.0) as usize);
    let longest = (2 * last).min(onsets.len() / 2);
    let ac: HashMap<usize, f64> = (first - 1..longest + 2)
        .map(|lag| {
            let products = onsets.iter().zip(&onsets[lag.min(onsets.len())..]).map(|(a, b)| a * b);
            (lag, crate::taste::python_sum(products) / (onsets.len() - lag) as f64)
        })
        .collect();
    let (mut best, mut best_score) = (None, 0.0);
    for lag in first..=last {
        let score = (ac[&lag] + 0.5 * ac.get(&(2 * lag)).copied().unwrap_or(0.0)) * prior(FPS * 60.0 / lag as f64);
        if score > best_score {
            best = Some(lag);
            best_score = score;
        }
    }
    let best = best?;
    let (left, mid, right) = (ac[&(best - 1)], ac[&best], ac[&(best + 1)]);
    let curve = left - 2.0 * mid + right;
    let shift = if curve < 0.0 { 0.5 * (left - right) / curve } else { 0.0 };
    Some((FPS * 60.0 / (best as f64 + shift.clamp(-1.0, 1.0))).round_ties_even())
}

fn decode(ffmpeg: &Path, path: &str) -> Vec<u8> {
    for offset in ["20", "0"] {
        let args =
            ["-v", "error", "-ss", offset, "-t", "90", "-i", path, "-ac", "1", "-ar", "11025", "-f", "s16le", "-"];
        let Some((_, pcm)) = output(ffmpeg, &args, Duration::from_secs(120)) else { return Vec::new() };
        if pcm.len() as f64 / 2.0 / RATE >= 8.0 {
            return pcm;
        }
    }
    Vec::new()
}

/// Fills in the tempo of songs that have none; each is tried once.
pub fn measure_tempos(store: &mut Store, limit: usize) -> Result<usize> {
    let Some(ffmpeg) = find_ffmpeg() else { return Ok(0) };
    let (mut found, mut tried) = (0, 0);
    for t in store.tracks()? {
        if tried >= limit {
            break;
        }
        let key = format!("{TRIED_PREFIX}{}", t.id);
        if t.bpm.is_some_and(|b| b != 0.0)
            || store.get_meta(&key)?.is_some_and(|v| !v.is_empty())
            || !Path::new(&t.id).exists()
        {
            continue;
        }
        tried += 1;
        let bpm = estimate(&decode(&ffmpeg, &t.id));
        store.set_meta(&key, "1")?;
        if let Some(bpm) = bpm.filter(|b| *b != 0.0) {
            store.set_number(&t.id, "bpm", Some(bpm))?;
            found += 1;
        }
    }
    Ok(found)
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
}

/// sync.sync: new plays and likes, songs from the music folders, tempos and covers.
pub fn run(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    let mut store = Store::open(&dir.join("taste.db"))?;
    let plays = ingest(&mut store, &dir.join("plays.jsonl"))?;
    let likes = ingest_likes(&mut store, &dir.join("likes.jsonl"))?;
    let songs = scan(&mut store, &read_roots(dir))?;
    apply_hearts(&mut store, &dir.join("likes.txt"))?;
    let tempos = measure_tempos(&mut store, SCAN_BATCH)?;
    let covers = crate::art::scan(&mut store, &dir.join("art"), SCAN_BATCH)?;
    Ok(json!({ "plays": plays, "likes": likes, "songs": songs, "tempos": tempos, "covers": covers }))
}
