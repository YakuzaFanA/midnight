//! engine/covers.py: cover links for the Discord status, and web covers for songs without one of their own.

use crate::art;
use crate::datafile::{self, online, read_json, write_json, write_text};
use crate::library::{normcase, text_lines, Result, Store};
use crate::musicfacts::{key, list, musicbrainz_get, quoted, text};
use crate::scan::find_ffmpeg;
use crate::taste::Track;
use crate::web::{self, Canned, Web};
use indexmap::IndexMap;
use regex::Regex;
use serde::Deserialize;
use serde_json::{json, Map, Value};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::LazyLock;

const RETRY_DAYS: f64 = 30.0;
const MIN_SCORE: f64 = 95.0;
const GAP: f64 = 3.0;

fn album_key(artist: &str, album: &str) -> String {
    format!("{}|{}", key(artist), key(album))
}

fn words_only(text: &str) -> String {
    static OTHER: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[^\p{L}\p{N}_]+").unwrap());
    OTHER.replace_all(text, " ").trim().to_string()
}

fn plain_name(text: &str) -> String {
    static NOTE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*[(\[][^)\]]*[)\]]").unwrap());
    static KIND: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+-\s+(single|ep)$").unwrap());
    let text = key(text);
    let text = NOTE.replace_all(&text, "");
    words_only(&KIND.replace(&text, ""))
}

/// Ok(None) on 404: no such thing. Err when the service could not say.
fn itunes_get(web: &Web, term: &str, entity: &str) -> Result<Option<Value>> {
    let asked = web::query(&[("term", term), ("entity", entity), ("limit", "10")]);
    let answer = web.follow("GET", &format!("https://itunes.apple.com/search?{asked}"), 1_000_000, 15, |_| true)?;
    match answer.status {
        200..=299 => serde_json::from_slice(&answer.body).map(Some).map_err(|e| e.to_string()),
        404 => Ok(None),
        code => Err(format!("HTTP {code}")),
    }
}

fn itunes(web: &Web, artist: &str, album: &str) -> Result<String> {
    let (want_artist, want_album) = (plain_name(artist), plain_name(album));
    let answer = itunes_get(web, &format!("{artist} {album}"), "album")?;
    Ok(list(&answer, "/results")
        .iter()
        .find(|r| {
            plain_name(text(r, "artistName")).contains(&want_artist)
                && plain_name(text(r, "collectionName")) == want_album
                && text(r, "artworkUrl100").starts_with("https://")
        })
        .map(|r| text(r, "artworkUrl100").replace("100x100bb", "512x512bb"))
        .unwrap_or_default())
}

/// For songs whose tags name no album: the release a song with this artist and title is on.
fn itunes_song(web: &Web, artist: &str, title: &str) -> Result<String> {
    let (want_artist, want_title) = (plain_name(artist), plain_name(title));
    if want_artist.is_empty() || want_title.is_empty() {
        return Ok(String::new());
    }
    let whole = |t: &str| words_only(&key(t));
    let answer = itunes_get(web, &format!("{artist} {title}"), "song")?;
    let fitting: Vec<&Value> = list(&answer, "/results")
        .iter()
        .filter(|r| {
            plain_name(text(r, "artistName")).contains(&want_artist) && text(r, "artworkUrl100").starts_with("https://")
        })
        .collect();
    // the exact title first, so "Megalovania" never takes the cover of its remix
    let found = fitting
        .iter()
        .find(|r| whole(text(r, "trackName")) == whole(title))
        .or_else(|| fitting.iter().find(|r| plain_name(text(r, "trackName")) == want_title));
    Ok(found.map(|r| text(r, "artworkUrl100").replace("100x100bb", "512x512bb")).unwrap_or_default())
}

fn musicbrainz(web: &Web, artist: &str, album: &str) -> Result<String> {
    let query = format!("releasegroup:\"{}\" AND artist:\"{}\"", quoted(album), quoted(artist));
    let answer = musicbrainz_get(web, "release-group", &[("query", &query), ("limit", "3")])?;
    let Some(first) = answer.as_ref().and_then(|a| a["release-groups"].get(0)) else { return Ok(String::new()) };
    if first["score"].as_f64().unwrap_or(0.0) < MIN_SCORE {
        return Ok(String::new());
    }
    let link = format!("https://coverartarchive.org/release-group/{}/front-250", text(first, "id"));
    // the link itself is kept, not the storage server it leads to: those addresses change
    match web.follow("HEAD", &link, 0, 15, |_| true)?.status {
        200 => Ok(link),
        201..=299 | 404 => Ok(String::new()),
        code => Err(format!("HTTP {code}")),
    }
}

fn lookup(web: &Web, artist: &str, album: &str) -> Result<String> {
    let link = match itunes(web, artist, album) {
        Ok(link) => link,
        Err(error) => {
            let link = musicbrainz(web, artist, album)?;
            if link.is_empty() {
                return Err(error); // iTunes may still have it: not a miss
            }
            link
        }
    };
    if link.is_empty() {
        musicbrainz(web, artist, album)
    } else {
        Ok(link)
    }
}

fn read_index(data_dir: &Path) -> IndexMap<String, (String, String)> {
    let bytes = std::fs::read(data_dir.join("covers.tsv")).unwrap_or_default();
    let mut links = IndexMap::new();
    for line in text_lines(&String::from_utf8_lossy(&bytes)) {
        if let Some((song, url)) = line.split_once('\t') {
            if !song.is_empty() && !url.is_empty() {
                links.insert(normcase(song), (song.to_string(), url.to_string()));
            }
        }
    }
    links
}

/// The link kept in covers.json under this key, asking look() when it is new or an old miss.
fn cached(
    data_dir: &Path,
    key: &str,
    now: f64,
    cache: &mut Option<&mut Map<String, Value>>,
    look: impl FnOnce() -> Result<String>,
) -> Result<String> {
    let path = data_dir.join("covers.json");
    let entry = match cache {
        Some(cache) => cache.get(key).cloned(),
        None => read_json(&path).get(key).cloned(),
    };
    if let Some(entry) = entry {
        let url = text(&entry, "url");
        if !url.is_empty() || now - entry["at"].as_f64().unwrap_or(0.0) < RETRY_DAYS * 86400.0 {
            return Ok(url.to_string());
        }
    }
    let url = look()?;
    let entry = json!({ "url": url, "at": now });
    let mut saved = read_json(&path); // read again: another run may have added albums
    saved.insert(key.to_string(), entry.clone());
    write_json(&path, &saved)?;
    if let Some(cache) = cache {
        cache.insert(key.to_string(), entry);
    }
    Ok(url)
}

fn first_artist(t: &Track) -> &str {
    t.artist.as_deref().unwrap_or("").split(';').next().unwrap_or("").trim()
}

/// The album's cover, else (no album, or nothing for it) the release the song is on. Err when a service failed.
fn web_cover(
    web: &Web,
    data_dir: &Path,
    t: &Track,
    now: f64,
    cache: &mut Option<&mut Map<String, Value>>,
) -> Result<String> {
    let artist = first_artist(t);
    let album = t.album.as_deref().unwrap_or("");
    if !album.is_empty() && !artist.is_empty() {
        let link = cached(data_dir, &album_key(artist, album), now, cache, || lookup(web, artist, album))?;
        if !link.is_empty() {
            return Ok(link);
        }
    }
    let title = t.title.as_deref().unwrap_or("");
    if artist.is_empty() || title.is_empty() {
        return Ok(String::new());
    }
    cached(data_dir, &format!("song:{}", album_key(artist, title)), now, cache, || itunes_song(web, artist, title))
}

/// The cover link for a song, for the Discord status.
pub fn find(
    web: &Web,
    data_dir: &Path,
    t: &Track,
    now: f64,
    mut cache: Option<&mut Map<String, Value>>,
) -> Result<Option<String>> {
    if let Some((_, url)) = read_index(data_dir).get(&normcase(&t.id)) {
        return Ok(Some(url.clone()));
    }
    let link = web_cover(web, data_dir, t, now, &mut cache).unwrap_or_default();
    if link.is_empty() {
        return Ok(None);
    }
    datafile::locked(&data_dir.join("covers.lock"), 10.0, || {
        let mut links = read_index(data_dir);
        links.insert(normcase(&t.id), (t.id.clone(), link.clone()));
        let rows: String = links.values().map(|(s, u)| format!("{s}\t{u}\n")).collect();
        write_text(&data_dir.join("covers.tsv"), &rows)
    })?;
    Ok(Some(link))
}

/// Folder or web art for songs already checked for a picture of their own. Returns how many got one.
fn fill_art(web: &Web, store: &mut Store, data_dir: &Path, now: f64) -> Result<usize> {
    let cache = data_dir.join("art");
    let mut folders = HashMap::new();
    let ffmpeg = find_ffmpeg();
    let mut found = 0;
    for t in store.tracks()? {
        let song = &t.id;
        let checked = store.get_meta(&format!("{}{song}", art::TRIED_PREFIX))?.filter(|v| !v.is_empty());
        if t.art.as_deref().is_some_and(|a| !a.is_empty()) || checked.is_none() {
            continue;
        }
        if Path::new(song).is_file() {
            if checked != art::cache_name(song) {
                continue;
            }
            if let Some(image) = art::folder_thumbnail(store, ffmpeg.as_deref(), song, &cache, &mut folders)? {
                found += usize::from(store.set_art_if_missing(song, &image)?);
                continue;
            }
        }
        let tried_key = format!("{}{song}", art::WEB_TRIED);
        let tried = store.get_meta(&tried_key)?.and_then(|v| v.parse::<f64>().ok());
        if tried.is_some_and(|at| now - at < RETRY_DAYS * 86400.0) {
            continue;
        }
        if !online(data_dir) {
            break;
        }
        let before = web.count();
        let link = web_cover(web, data_dir, &t, now, &mut None);
        let looked = web.count() != before;
        if let Ok(link) = link {
            let image = (!link.is_empty()).then(|| art::web_thumbnail(web, ffmpeg.as_deref(), &link, &cache)).flatten();
            let saved = match &image {
                Some(image) => store.set_art_if_missing(song, image)?,
                None => false,
            };
            found += usize::from(saved);
            if saved || link.is_empty() {
                store.set_meta(&tried_key, &format!("{now:?}"))?; // a picture that would not download is tried again
            }
        }
        if looked {
            web.pause(GAP);
        }
    }
    Ok(found)
}

/// Every song's Discord cover found ahead of time.
fn prefill(web: &Web, data_dir: &Path, tracks: &[Track], now: f64) -> Result<usize> {
    let mut cache = read_json(&data_dir.join("covers.json"));
    let mut found = 0;
    for t in tracks {
        if !online(data_dir) {
            break;
        }
        let artist = first_artist(t);
        let album = t.album.as_deref().unwrap_or("");
        let name = if album.is_empty() { t.title.as_deref().unwrap_or("") } else { album };
        let plain_key = album_key(artist, name);
        let cache_key = if album.is_empty() { format!("song:{plain_key}") } else { plain_key };
        let fresh = !artist.is_empty() && !name.is_empty() && !cache.contains_key(&cache_key);
        if find(web, data_dir, t, now, Some(&mut cache))?.is_some() {
            found += 1;
        }
        if fresh {
            web.pause(GAP);
        }
    }
    Ok(found)
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    now: Option<f64>,
    canned: Option<HashMap<String, Canned>>,
}

/// covers.py --library: web covers for songs without one, then every song's Discord cover.
pub fn run(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    if !online(dir) {
        return Ok(json!({ "offline": true }));
    }
    let lock = dir.join("covers_filling.lock");
    let Some(held) = datafile::claim(&lock, 6.0 * 3600.0)? else { return Ok(json!({ "busy": true })) };
    let web = Web::new(r.canned);
    let now = r.now.unwrap_or_else(datafile::now);
    let done = (|| {
        let mut store = Store::open(&dir.join("taste.db"))?;
        let art = fill_art(&web, &mut store, dir, now)?;
        let discord = prefill(&web, dir, &store.tracks()?, now)?;
        Ok::<_, String>((art, discord))
    })();
    drop(held);
    let (art, discord) = done?;
    // the caller exports home.tsv again when art is above 0
    Ok(json!({ "art": art, "discord": discord, "asked": web.seen() }))
}
