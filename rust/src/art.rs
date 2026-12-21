//! engine/art.py: square thumbnails of the covers inside songs, else the cover file of a single-album folder.

use crate::datafile::moved;
use crate::library::{path_key, Result, Store};
use crate::scan::{find_ffmpeg, find_ffprobe, is_song, output, probe_tags};
use crate::taste::Track;
use crate::web::Web;
use sha1::{Digest, Sha1};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::time::{Duration, UNIX_EPOCH};

pub const TRIED_PREFIX: &str = "art_tried:";
const FOLDER_PREFIX: &str = "folder_";
const WEB_PREFIX: &str = "web_";
pub const WEB_TRIED: &str = "web_art_tried:";
const FOLDER_NAMES: [&str; 4] = ["cover.jpg", "cover.png", "folder.jpg", "folder.png"];
const MAX_COVER_BYTES: u64 = 32 * 1024 * 1024;

fn hex_sha1(text: &str) -> String {
    Sha1::digest(text.as_bytes()).iter().map(|b| format!("{b:02x}")).collect()
}

fn text(path: &Path) -> String {
    path.to_string_lossy().into_owned()
}

fn absolute(path: &Path) -> PathBuf {
    std::path::absolute(path).unwrap_or_else(|_| path.to_path_buf())
}

fn modified_nanos(info: &std::fs::Metadata) -> Option<i128> {
    Some(match info.modified().ok()?.duration_since(UNIX_EPOCH) {
        Ok(after) => after.as_nanos() as i128,
        Err(before) => -(before.duration().as_nanos() as i128),
    })
}

/// The cover is cached under the song's path, size and date, so replacing the file refreshes it.
pub fn cache_name(path: &str) -> Option<String> {
    let info = std::fs::metadata(path).ok()?;
    let seconds = modified_nanos(&info)? / 1_000_000_000;
    Some(hex_sha1(&format!("{}|{}|{seconds}", text(&absolute(Path::new(path))), info.len())) + ".jpg")
}

fn filled(path: &Path) -> bool {
    path.metadata().is_ok_and(|m| m.is_file() && m.len() > 0)
}

/// A 256 x 256 JPEG of the picture in source (a song, or an image file or link), written to out.
fn thumbnail(ffmpeg: &Path, source: &str, out: &Path, embedded: bool, options: &[&str]) -> Option<String> {
    std::fs::create_dir_all(out.parent()?).ok()?;
    if filled(out) {
        return Some(text(out));
    }
    let target = text(out);
    let mut args = vec!["-v", "error", "-y"];
    args.extend_from_slice(options);
    args.extend(["-i", source]);
    if embedded {
        args.extend(["-map", "0:v:0"]);
    }
    args.extend([
        "-frames:v",
        "1",
        "-vf",
        "scale=256:256:force_original_aspect_ratio=increase,crop=256:256",
        "-q:v",
        "3",
        &target,
    ]);
    let done = output(ffmpeg, &args, Duration::from_secs(60));
    if !done.is_some_and(|(ok, _)| ok) || !filled(out) {
        let _ = std::fs::remove_file(out);
        return None;
    }
    Some(target)
}

fn extract(ffmpeg: &Path, song: &str, cache: &Path) -> Option<String> {
    if !Path::new(song).is_file() {
        return None;
    }
    thumbnail(ffmpeg, song, &cache.join(cache_name(song)?), true, &[])
}

/// repr() of a str, so the folder stamp is the same text Python hashed.
fn python_repr(value: &str) -> String {
    let quote = if value.contains('\'') && !value.contains('"') { '"' } else { '\'' };
    let mut out = String::from(quote);
    for c in value.chars() {
        match c {
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if c == quote => {
                out.push('\\');
                out.push(c);
            }
            c if (c as u32) < 0x20 || c as u32 == 0x7f => out.push_str(&format!("\\x{:02x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push(quote);
    out
}

/// True when every song in the folder names the same album.
fn single_album(store: &Store, folder: &Path, songs: &mut [(String, PathBuf, std::fs::Metadata)]) -> Result<bool> {
    songs.sort_by(|a, b| a.0.cmp(&b.0));
    let versions: Vec<String> = songs
        .iter()
        .map(|(name, _, info)| {
            format!("({}, {}, {})", python_repr(name), info.len(), modified_nanos(info).unwrap_or(0))
        })
        .collect();
    let key = format!("folder_album:{}", path_key(&text(folder)));
    let version = hex_sha1(&format!("[{}]", versions.join(", ")));
    if store.get_meta(&key)?.as_deref() == Some(&version) {
        return Ok(true);
    }
    let Some(probe) = find_ffprobe() else { return Ok(false) };
    let mut album: Option<String> = None;
    for (_, path, _) in songs.iter() {
        let name = probe_tags(&probe, &text(path))
            .and_then(|t| t.text.into_iter().find(|(f, _)| *f == "album").map(|(_, v)| v));
        match name {
            Some(name) if !name.is_empty() && album.as_ref().is_none_or(|a| *a == name) => album = Some(name),
            _ => return Ok(false),
        }
    }
    store.set_meta(&key, &version)?;
    Ok(true)
}

fn folder_art(store: &Store, ffmpeg: Option<&Path>, folder: &Path, cache: &Path) -> Result<Option<String>> {
    let Ok(entries) = std::fs::read_dir(folder) else { return Ok(None) };
    let (mut covers, mut songs) = (Vec::new(), Vec::new());
    for entry in entries.flatten() {
        let name = entry.file_name().to_string_lossy().to_lowercase();
        let path = entry.path();
        let Ok(info) = std::fs::metadata(&path) else { continue };
        if !info.is_file() {
            continue;
        }
        if let Some(rank) = FOLDER_NAMES.iter().position(|n| *n == name) {
            covers.push((rank, path));
        } else if is_song(&path) {
            songs.push((entry.file_name().to_string_lossy().into_owned(), path, info));
        }
    }
    if covers.is_empty() || songs.is_empty() || !single_album(store, folder, &mut songs)? {
        return Ok(None);
    }
    covers.sort();
    for (_, source) in covers {
        let Ok(info) = std::fs::metadata(&source) else { continue };
        if info.len() == 0 || info.len() > MAX_COVER_BYTES {
            continue;
        }
        let Some(changed) = modified_nanos(&info) else { continue };
        let version = format!("{}|{}|{changed}", path_key(&text(&source)), info.len());
        let name = format!("{FOLDER_PREFIX}{}.jpg", hex_sha1(&version));
        let out = cache.join(&name);
        if filled(&out) {
            return Ok(Some(text(&out)));
        }
        let Some(ffmpeg) = ffmpeg else { continue };
        let decoder = if text(&source).to_lowercase().ends_with(".png") { "png_pipe" } else { "jpeg_pipe" };
        let options = ["-xerror", "-protocol_whitelist", "file", "-max_pixels", "33554432", "-f", decoder];
        static CALLS: AtomicUsize = AtomicUsize::new(0);
        let work = cache.join(format!("tmp{}-{}", std::process::id(), CALLS.fetch_add(1, Ordering::Relaxed)));
        let made = thumbnail(ffmpeg, &text(&source), &work.join(&name), false, &options)
            .and_then(|image| std::fs::rename(image, &out).ok());
        let _ = std::fs::remove_dir_all(&work);
        if made.is_some() {
            return Ok(Some(text(&out)));
        }
    }
    Ok(None)
}

/// (version, whether to read the embedded picture this run)
fn wants_embedded(store: &Store, t: &Track, can_extract: bool) -> Result<(Option<String>, bool)> {
    let version = Path::new(&t.id).is_file().then(|| cache_name(&t.id)).flatten();
    let old = t.art.as_deref().unwrap_or("");
    let name = old.rsplit(['/', '\\']).next().unwrap_or("");
    let tried = store.get_meta(&format!("{TRIED_PREFIX}{}", t.id))?;
    let tried_any = tried.as_deref().is_some_and(|v| !v.is_empty());
    let fallback = old.is_empty() || name.starts_with(FOLDER_PREFIX) || name.starts_with(WEB_PREFIX);
    let check = can_extract && version.is_some() && tried != version && (tried_any || fallback);
    Ok((version, check))
}

/// The folder's cover for a song in a single-album folder, with one folder check per run.
pub fn folder_thumbnail(
    store: &Store,
    ffmpeg: Option<&Path>,
    song: &str,
    cache: &Path,
    folders: &mut HashMap<String, Option<String>>,
) -> Result<Option<String>> {
    if !is_song(Path::new(song)) {
        return Ok(None);
    }
    let folder = absolute(Path::new(song).parent().unwrap_or(Path::new("")));
    let key = path_key(&text(&folder));
    if !folders.contains_key(&key) {
        let found = folder_art(store, ffmpeg, &folder, cache)?;
        folders.insert(key.clone(), found);
    }
    Ok(folders[&key].clone())
}

/// Thumbnail of a cover on the web, shared by every song with the same link. None when it cannot be fetched.
pub fn web_thumbnail(web: &Web, ffmpeg: Option<&Path>, url: &str, cache: &Path) -> Option<String> {
    let source = web.picture(url)?;
    let web_only: &[&str] =
        if source.starts_with("http") { &["-protocol_whitelist", "http,https,tls,tcp,httpproxy,crypto"] } else { &[] };
    thumbnail(ffmpeg?, &source, &cache.join(format!("{WEB_PREFIX}{}.jpg", hex_sha1(url))), false, web_only)
}

/// Checks each song version's embedded art once, and uses folder covers for single-album folders.
/// Returns how many covers changed.
pub fn scan(store: &mut Store, cache: &Path, limit: usize) -> Result<usize> {
    let mut changed = HashMap::new();
    for t in store.tracks()? {
        let old = t.art.clone().unwrap_or_default();
        let path = moved(&old, cache);
        if path != old {
            store.set_text(&t.id, "art", &path)?;
            changed.insert(t.id.clone(), ());
        }
    }
    let ffmpeg = find_ffmpeg();
    let workers = std::thread::available_parallelism().map_or(2, |n| n.get()).min(8);

    // read the pictures of the songs about to be checked, several at once; the loop below finds them ready
    if let Some(ffmpeg) = &ffmpeg {
        let mut wanted = Vec::new();
        for t in store.tracks()? {
            if wants_embedded(store, &t, true)?.1 {
                wanted.push(t.id);
            }
            if wanted.len() >= limit + workers {
                break;
            }
        }
        for batch in wanted.chunks(workers) {
            std::thread::scope(|scope| {
                for song in batch {
                    scope.spawn(move || extract(ffmpeg, song, cache));
                }
            });
        }
    }

    let mut folders: HashMap<String, Option<String>> = HashMap::new();
    let mut checked = 0;
    for t in store.tracks()? {
        let (song, old) = (&t.id, t.art.clone().filter(|a| !a.is_empty()));
        let name = old.as_deref().and_then(|o| o.rsplit(['/', '\\']).next()).unwrap_or("");
        let from_folder = name.starts_with(FOLDER_PREFIX);
        // folder covers can go wrong even when this run's batch is full
        if !from_folder && (ffmpeg.is_none() || checked >= limit) {
            continue;
        }
        let (version, check) = wants_embedded(store, &t, ffmpeg.is_some())?;
        if version.is_none() && !from_folder {
            continue;
        }
        let fallback = old.is_none() || from_folder || name.starts_with(WEB_PREFIX);
        checked += usize::from(check);
        let mut image = match &ffmpeg {
            Some(ffmpeg) if check => extract(ffmpeg, song, cache),
            _ => None,
        };
        if image.is_none() && fallback && version.is_some() {
            image = folder_thumbnail(store, ffmpeg.as_deref(), song, cache, &mut folders)?;
        }
        if image != old && (image.is_some() || from_folder) {
            if image.is_none() {
                store.set_meta(&format!("{WEB_TRIED}{song}"), "")?;
            }
            store.set_optional_text(song, "art", image.as_deref())?;
            changed.insert(song.clone(), ());
        }
        if check {
            store.set_meta(&format!("{TRIED_PREFIX}{song}"), version.as_deref().unwrap_or(""))?;
        }
    }
    Ok(changed.len())
}
