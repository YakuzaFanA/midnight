//! engine/lyrics.py: the words in the song's own tags, else LRCLIB; kept in the lyrics folder with an index.

use crate::datafile::{self, modified, moved, online, read_json, write_json, write_text};
use crate::library::{normcase, path_key, text_lines, Result, Store};
use crate::scan::{find_ffprobe, output, probe_tags};
use crate::taste::Track;
use crate::web::{self, Canned, Web};
use indexmap::IndexMap;
use regex::Regex;
use serde::Deserialize;
use serde_json::{json, Value};
use sha1::{Digest, Sha1};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::LazyLock;
use std::time::Duration;

const RETRY_DAYS: f64 = 30.0;
const DURATION_SLACK: f64 = 2.0;
const API: &str = "https://lrclib.net/api/";

macro_rules! regex {
    ($pattern:expr) => {{
        static RE: LazyLock<Regex> = LazyLock::new(|| Regex::new($pattern).unwrap());
        &*RE
    }};
}

pub fn is_timed(text: &str) -> bool {
    let line = regex!(r"(?m)^\s*\[([0-9]{1,3}):([0-9]{2})(?:[.:]([0-9]{1,3}))?\][ \t]*");
    line.find_iter(text).count() >= 3
}

fn fits_duration(text: &str, duration: Option<f64>) -> bool {
    let Some(duration) = duration.filter(|d| *d > 0.0 && is_timed(text)) else { return true };
    let stamp = regex!(r"^\[([0-9]{1,3}):([0-9]{2})(?:[.:]([0-9]{1,3}))?\][ \t]*");
    let shift = regex!(r"(?i)^\[offset:[ \t]*([+-]?[0-9]+)[ \t]*\]");
    let breaks = ['\n', '\r', '\x0b', '\x0c', '\x1c', '\x1d', '\x1e', '\u{85}', '\u{2028}', '\u{2029}'];
    let (mut last, mut offset) = (-1i64, 0i64);
    for line in text.trim_start_matches('\u{feff}').split(breaks) {
        let mut rest = line.trim_start_matches([' ', '\t']);
        if let Some(found) = shift.captures(rest) {
            if let Ok(value) = found[1].parse::<i32>() {
                offset = value.into();
            }
            continue;
        }
        while let Some(found) = stamp.captures(rest) {
            let number = |i: usize| found[i].parse::<i64>().unwrap_or(0);
            if number(2) >= 60 {
                break;
            }
            let fraction = found.get(3).map_or(0, |f| format!("{:0<3}", f.as_str()).parse().unwrap_or(0));
            last = last.max((number(1) * 60 + number(2)) * 1000 + fraction);
            rest = &rest[found[0].len()..];
        }
    }
    last < 0 || (last + offset) as f64 <= (duration + 5.0) * 1000.0
}

fn folder_of(data_dir: &Path) -> PathBuf {
    data_dir.join("lyrics")
}

fn read_index(data_dir: &Path) -> IndexMap<String, (String, String)> {
    let bytes = std::fs::read(folder_of(data_dir).join("index.tsv")).unwrap_or_default();
    let mut found = IndexMap::new();
    for line in text_lines(&String::from_utf8_lossy(&bytes)) {
        if let Some((song, file)) = line.split_once('\t') {
            if !song.is_empty() && !file.is_empty() {
                found.insert(normcase(song), (song.to_string(), file.to_string()));
            }
        }
    }
    found
}

fn known(data_dir: &Path, path: &str) -> Option<String> {
    let entry = read_index(data_dir).get(&normcase(path))?.1.clone();
    Some(moved(&entry, &folder_of(data_dir))).filter(|f| Path::new(f).is_file())
}

fn save(data_dir: &Path, path: &str, text: &str) -> Result<String> {
    let extension = if is_timed(text) { ".lrc" } else { ".txt" };
    let hash: String = Sha1::digest(path_key(path).as_bytes()).iter().map(|b| format!("{b:02x}")).collect();
    let file = folder_of(data_dir).join(format!("{}{extension}", &hash[..16]));
    write_text(&file, &format!("{}\n", text.trim()))?;
    let file = file.to_string_lossy().into_owned();
    datafile::locked(&folder_of(data_dir).join("index.lock"), 10.0, || {
        let mut index = read_index(data_dir);
        index.insert(normcase(path), (path.to_string(), file.clone()));
        let rows: String = index.values().map(|(s, f)| format!("{s}\t{f}\n")).collect();
        write_text(&folder_of(data_dir).join("index.tsv"), &rows)
    })?;
    Ok(file)
}

/// Lyrics in the song's own tags.
fn embedded(path: &str) -> Option<String> {
    let probe = find_ffprobe()?;
    if !Path::new(path).is_file() {
        return None;
    }
    let args = ["-v", "error", "-show_entries", "format_tags:stream_tags", "-of", "json", path];
    let (_, out) = output(&probe, &args, Duration::from_secs(30))?;
    let data: Value = serde_json::from_str(&String::from_utf8_lossy(&out)).ok()?;
    let streams = data["streams"].as_array().map(Vec::as_slice).unwrap_or_default();
    std::iter::once(&data["format"]).chain(streams).filter_map(|s| s["tags"].as_object()).flatten().find_map(
        |(name, value)| {
            let value = value.as_str()?;
            (name.to_lowercase().contains("lyric") && value.trim().chars().count() > 20)
                .then(|| value.replace("\r\n", "\n").trim().to_string())
        },
    )
}

/// Timed lyrics when there are some, else plain ones, else a note for an instrumental.
fn pick(record: &Value) -> Option<String> {
    let record = record.as_object()?;
    if record.get("instrumental").is_some_and(|v| v.as_bool() == Some(true)) {
        return Some("Instrumental".to_string());
    }
    let text = |name: &str| record.get(name).and_then(Value::as_str).filter(|s| !s.is_empty());
    let words = text("syncedLyrics").or_else(|| text("plainLyrics")).unwrap_or("").trim();
    (!words.is_empty()).then(|| words.to_string())
}

fn words(text: &str) -> Vec<String> {
    let lower = text.to_lowercase().replace('’', "'");
    regex!(r"[^a-z0-9' ]+").replace_all(&lower, " ").split_whitespace().map(String::from).collect()
}

/// "(Remix)", "- 2012 Remastered" and "[Demo]" dropped.
fn without_extras(title: &str) -> String {
    let extras = regex!(r"(?i)\s*(?:[(\[][^)\]]*[)\]]|-\s*\d{4}\s*remaster(?:ed)?.*|-\s*remaster(?:ed)?.*)\s*$");
    extras.replace_all(title, "").into_owned()
}

fn without_subtitle(title: &str) -> String {
    regex!(r"\s+-[^-]+-\s*$").replace_all(title, "").into_owned()
}

fn sings_title(lyrics: &str, title: &str) -> bool {
    let wanted = words(&without_extras(&without_subtitle(title)));
    if wanted.is_empty() {
        return true;
    }
    let said = words(&regex!(r"\[[^\]]*\]").replace_all(lyrics, " "));
    said.windows(wanted.len()).any(|w| w == wanted.as_slice())
}

/// The search result closest in length: ones that sing the title first, then timed ones.
fn best_match<'a>(results: &'a [Value], duration: Option<f64>, title: &str) -> Option<&'a Value> {
    let length = |r: &Value| r["duration"].as_f64().unwrap_or(0.0);
    let duration = duration.filter(|d| *d != 0.0);
    let mut fitting: Vec<(bool, bool, f64, &Value)> = results
        .iter()
        .filter(|r| r.is_object() && duration.is_none_or(|d| (length(r) - d).abs() <= DURATION_SLACK))
        .filter_map(|r| {
            let text = pick(r)?;
            let timed = r["syncedLyrics"].as_str().is_some_and(|s| !s.is_empty());
            let other_words = !title.is_empty() && !sings_title(&text, title);
            Some((other_words, !timed, (length(r) - duration.unwrap_or(0.0)).abs(), r))
        })
        .collect();
    fitting.sort_by(|a, b| (a.0, a.1).cmp(&(b.0, b.1)).then(a.2.total_cmp(&b.2)));
    fitting.first().map(|f| f.3)
}

fn get(web: &Web, endpoint: &str, query: &[(&str, &str)]) -> Result<Option<Value>> {
    let used: Vec<(&str, &str)> = query.iter().copied().filter(|(_, v)| !v.is_empty()).collect();
    web.json(&format!("{API}{endpoint}?{}", web::query(&used)), &[429, 500, 502, 503], 2_000_000)
}

/// The exact recording first, then a search, then a search without the "(Remix)"-style extras.
fn lrclib(web: &Web, t: &Track) -> Result<Option<String>> {
    let (artist, title) = (t.artist.as_deref().unwrap_or(""), t.title.as_deref().unwrap_or(""));
    if artist.is_empty() || title.is_empty() {
        return Ok(None);
    }
    let duration = t.duration.filter(|d| *d != 0.0);
    let seconds =
        duration.map(|d| d.round_ties_even() as i64).filter(|s| *s != 0).map(|s| s.to_string()).unwrap_or_default();
    let album = t.album.as_deref().unwrap_or("");
    let asked = [("artist_name", artist), ("track_name", title), ("album_name", album), ("duration", seconds.as_str())];
    let exact = get(web, "get", &asked)?.and_then(|r| pick(&r));
    if exact.as_deref().is_some_and(|found| found == "Instrumental" || sings_title(found, title)) {
        return Ok(exact);
    }
    let loose = without_subtitle(&without_extras(title)).trim().to_string();
    let first = regex!(r"(?i)\s*(?:;|,|&|\bfeat\.?|\bft\.)\s*").split(artist).next().unwrap_or("").trim().to_string();
    let mut fallback = exact;
    let mut tried: Vec<(&str, &str)> = Vec::new();
    for (who, name) in [(artist, title), (artist, loose.as_str()), (first.as_str(), loose.as_str())] {
        if tried.contains(&(who, name)) {
            continue;
        }
        tried.push((who, name));
        if who.is_empty() || name.is_empty() {
            continue;
        }
        let answer = get(web, "search", &[("artist_name", who), ("track_name", name)])?.unwrap_or_default();
        let results = answer.as_array().map(Vec::as_slice).unwrap_or_default();
        if let Some(found) = best_match(results, duration, title).and_then(pick) {
            if sings_title(&found, title) {
                return Ok(Some(found));
            }
            fallback = fallback.or(Some(found));
        }
    }
    Ok(fallback)
}

/// The lyrics file for a song, fetched when needed. None when there are none, or it was tried lately without luck.
fn find(web: Option<&Web>, data_dir: &Path, t: &Track, now: f64) -> Result<Option<String>> {
    let path = &t.id;
    if let Some(saved) = known(data_dir, path) {
        return Ok(Some(saved));
    }
    let misses_path = folder_of(data_dir).join("misses.json");
    let mut misses = read_json(&misses_path);
    if let Some(missed) = misses.get(path).and_then(Value::as_f64).filter(|m| now - m < RETRY_DAYS * 86400.0) {
        // words may have been put in the file since: read them, ask no one
        let changed = modified(Path::new(path)).is_some_and(|m| m > missed);
        let text = if changed { embedded(path) } else { None };
        return match text.filter(|x| fits_duration(x, t.duration)) {
            Some(text) => save(data_dir, path, &text).map(Some),
            None => Ok(None),
        };
    }
    let title = t.title.as_deref().unwrap_or("");
    let mut text = embedded(path).filter(|x| fits_duration(x, t.duration));
    let mut failed = false;
    if text.as_deref().is_none_or(|x| !sings_title(x, title)) {
        // tags can hold another version's words: one that sings the title wins
        let found = match web.map(|w| lrclib(w, t)) {
            Some(Ok(found)) => found,
            Some(Err(_)) => {
                failed = true;
                None
            }
            None => None,
        };
        if let Some(found) = found.filter(|f| fits_duration(f, t.duration) && (text.is_none() || sings_title(f, title)))
        {
            text = Some(found);
        }
    }
    if let Some(text) = text {
        return save(data_dir, path, &text).map(Some);
    }
    if web.is_none() || failed {
        return Ok(None); // lookups are off or the service failed: try again next time
    }
    misses.insert(path.clone(), json!(now));
    write_json(&misses_path, &misses)?;
    Ok(None)
}

/// The store row for a song, else its tags read from the file.
pub fn track_for(store: &Store, path: &str) -> Result<Option<Track>> {
    let wanted = normcase(path);
    let row = store.tracks()?.into_iter().find(|t| normcase(&t.id) == wanted);
    let named = |v: &Option<String>| v.as_deref().is_some_and(|s| !s.is_empty());
    if let Some(row) = row.filter(|r| named(&r.title) && named(&r.artist)) {
        return Ok(Some(row));
    }
    Ok(find_ffprobe().and_then(|probe| probe_tags(&probe, path)).map(|tags| {
        let mut t = Track { id: path.to_string(), duration: Some(tags.duration), ..Track::default() };
        for (field, value) in tags.text {
            match field {
                "title" => t.title = Some(value),
                "artist" => t.artist = Some(value),
                "album" => t.album = Some(value),
                "genre" => t.genre = Some(value),
                _ => {}
            }
        }
        t
    }))
}

fn fill_library(web: &Web, data_dir: &Path, tracks: &[Track], now: f64) -> Result<usize> {
    let index = read_index(data_dir);
    let mut found = 0;
    for t in tracks.iter().filter(|t| !index.contains_key(&normcase(&t.id))) {
        if !online(data_dir) {
            break;
        }
        let before = web.count();
        if find(Some(web), data_dir, t, now)?.is_some() {
            found += 1;
        }
        if web.count() != before {
            web.pause(1.0);
        }
    }
    Ok(found)
}

/// Swaps saved lyrics that never sing the song's title for LRCLIB's that do. Returns (looked at, replaced).
fn recheck(web: &Web, data_dir: &Path, tracks: &[Track]) -> Result<(usize, usize)> {
    let by_path: HashMap<String, &Track> = tracks.iter().map(|t| (normcase(&t.id), t)).collect();
    let (mut looked, mut replaced) = (0, 0);
    for (key, (song, file)) in read_index(data_dir) {
        let file = moved(&file, &folder_of(data_dir));
        let Ok(bytes) = std::fs::read(&file) else { continue };
        let text = String::from_utf8_lossy(&bytes).into_owned();
        let Some(t) = by_path.get(&key) else { continue };
        let title = t.title.as_deref().unwrap_or("");
        if title.is_empty() || text.trim() == "Instrumental" || sings_title(&text, title) {
            continue;
        }
        if !online(data_dir) {
            break;
        }
        looked += 1;
        let fetched = lrclib(web, t).ok().flatten();
        let better =
            fetched.filter(|f| fits_duration(f, t.duration) && sings_title(f, title) && f.trim() != text.trim());
        if let Some(new) = better {
            let new_file = save(data_dir, &song, &new)?;
            if normcase(&new_file) != normcase(&file) {
                std::fs::remove_file(&file).map_err(|e| e.to_string())?;
            }
            replaced += 1;
        }
        web.pause(1.0);
    }
    Ok((looked, replaced))
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    /// song, library or recheck
    mode: String,
    song: Option<String>,
    now: Option<f64>,
    canned: Option<HashMap<String, Canned>>,
}

pub fn run(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    let web = Web::new(r.canned);
    let now = r.now.unwrap_or_else(datafile::now);
    let store = Store::open(&dir.join("taste.db"))?;
    let mut answer = match r.mode.as_str() {
        "song" => {
            let song = r.song.ok_or("no song")?;
            let file = match track_for(&store, &song)? {
                Some(t) => {
                    let on = online(dir);
                    if on {
                        // first: the Discord status shows the cover as soon as it is there
                        crate::covers::find(&web, dir, &t, now, None)?;
                    }
                    find(on.then_some(&web), dir, &t, now)?
                }
                None => None,
            };
            json!({ "file": file })
        }
        "library" | "recheck" if !online(dir) => json!({ "offline": true }),
        "recheck" => {
            let (looked, replaced) = recheck(&web, dir, &store.tracks()?)?;
            json!({ "looked": looked, "replaced": replaced })
        }
        "library" => {
            let lock = folder_of(dir).join("filling.lock");
            match datafile::claim(&lock, 6.0 * 3600.0)? {
                None => json!({ "busy": true }),
                Some(_held) => json!({ "found": fill_library(&web, dir, &store.tracks()?, now)? }),
            }
        }
        other => return Err(format!("unknown mode: {other}")),
    };
    answer["asked"] = json!(web.seen());
    Ok(answer)
}
