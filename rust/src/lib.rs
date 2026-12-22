//! Midnight's engine as a DLL. One door: JSON in, JSON out, so C++, Python and Kotlin can all call it.

#[cfg(any(windows, unix))]
mod app;
pub mod art;
pub mod artistinfo;
pub mod covers;
pub mod datafile;
pub mod export;
pub mod feelings;
pub mod library;
pub mod lists;
pub mod lyrics;
pub mod musicfacts;
mod phone;
pub mod pyrandom;
pub mod scan;
pub mod scrobble;
pub mod spoken;
pub mod stats;
pub mod sync;
pub mod taste;
pub mod web;

use serde::Deserialize;
use serde_json::{json, Value};
use std::collections::HashMap;
use std::ffi::{c_char, CStr, CString};

#[derive(Deserialize)]
struct TasteRequest {
    tracks: Vec<taste::Track>,
    plays: Vec<taste::Play>,
    now: f64,
    hour: Option<i64>,
    #[serde(default)]
    size: usize,
    #[serde(default)]
    seed: u64,
}

#[derive(Deserialize)]
struct LyricsRequest {
    texts: Vec<String>,
}

fn ids(list: &[&taste::Track]) -> Vec<String> {
    list.iter().map(|t| t.id.clone()).collect()
}

/// Everything taste knows about a library, plus the lists made from it.
fn run_taste(r: TasteRequest) -> Value {
    let t = taste::Taste::new(r.tracks, r.plays, r.now);
    let rng = || pyrandom::PyRandom::new(r.seed);
    let per_track: HashMap<&str, Value> = t
        .tracks
        .iter()
        .map(|track| {
            let moods: Vec<&str> =
                (0..taste::MOOD_COUNT).filter(|&m| taste::in_mood(track, m)).map(|m| taste::MOODS[m].name).collect();
            (
                track.id.as_str(),
                json!({
                    "score": t.score(track, r.hour),
                    "moods": moods,
                    "artist_key": taste::artist_key(track),
                    "spread_key": taste::spread_key(track),
                    "song_key": taste::song_key(track),
                    "discoverable": t.discoverable(track),
                }),
            )
        })
        .collect();
    let mixes: HashMap<&str, Vec<String>> = (0..taste::MOOD_COUNT)
        .map(|m| (taste::MOODS[m].name, ids(&t.generate(m, r.size, &mut rng(), r.hour, None))))
        .collect();
    let everything: Vec<&taste::Track> = t.tracks.iter().collect();
    let picked = t.pick(
        &everything,
        r.size,
        &mut rng(),
        &taste::PickOptions {
            hour: r.hour,
            reserve_explore: true,
            strict_cap: false,
            artist_cap: None,
            reserve_favs: false,
            extra: HashMap::new(),
            smooth: true,
            explore_ratio: taste::EXPLORE_RATIO,
            daily: false,
        },
    );
    let hour_moods: Vec<HashMap<&str, f64>> =
        t.hour_moods.iter().map(|h| (0..taste::MOOD_COUNT).map(|m| (taste::MOODS[m].name, h[m])).collect()).collect();
    let order: Vec<Vec<&str>> =
        (0..24).map(|h| t.moods_for_hour(h).into_iter().map(|m| taste::MOODS[m].name).collect()).collect();
    json!({
        "track": t.track, "artist": t.artist, "genre": t.genre, "streaked": t.streaked,
        "hour_moods": hour_moods, "moods_for_hour": order, "genre_priors": t.genre_priors,
        "preferred_bpm": t.preferred_bpm, "hour_bpm": t.hour_bpm.to_vec(),
        "tracks": per_track, "mixes": mixes, "picked": ids(&picked),
    })
}

fn dispatch(value: Value) -> Result<Value, String> {
    match value["call"].as_str() {
        Some("taste") => serde_json::from_value(value).map(run_taste).map_err(|e| e.to_string()),
        Some("export") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(export::run),
        Some("sync") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(scan::run),
        Some("stats") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(stats::run),
        Some("lyrics") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(lyrics::run),
        Some("covers") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(covers::run),
        Some("artists") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(artistinfo::run),
        Some("feelings") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(feelings::run),
        Some("scrobble") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(scrobble::run),
        Some("sync_all") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(sync::run_all),
        Some("phone") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(phone::run),
        Some("fill") => serde_json::from_value(value).map_err(|e| e.to_string()).and_then(sync::fill),
        Some("lyric_feeling") => serde_json::from_value::<LyricsRequest>(value)
            .map(|r| json!(r.texts.iter().map(|t| taste::lyric_feeling(t)).collect::<Vec<_>>()))
            .map_err(|e| e.to_string()),
        other => Err(format!("unknown call: {other:?}")),
    }
}

/// Answers a JSON request. Free the answer with mt_free. A bad request answers {"error": ...}, never a crash.
///
/// # Safety
/// request must point to a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn mt_call(request: *const c_char) -> *mut c_char {
    let answer = std::panic::catch_unwind(|| {
        if request.is_null() {
            return Err("no request".to_string());
        }
        let text = unsafe { CStr::from_ptr(request) }.to_str().map_err(|e| e.to_string())?;
        dispatch(serde_json::from_str(text).map_err(|e| e.to_string())?)
    })
    .unwrap_or_else(|_| Err("the engine stopped on this request".to_string()))
    .unwrap_or_else(|e| json!({ "error": e }));
    CString::new(answer.to_string()).unwrap_or_default().into_raw()
}

/// # Safety
/// answer must come from mt_call, and only be freed once.
#[no_mangle]
pub unsafe extern "C" fn mt_free(answer: *mut c_char) {
    if !answer.is_null() {
        drop(unsafe { CString::from_raw(answer) });
    }
}

#[cfg(windows)]
type Pipe = *mut std::ffi::c_void;
#[cfg(unix)]
type Pipe = std::os::fd::RawFd;

/// One of the desktop app's jobs, on the pipes it made for it: args are the script it used to start and that script's
/// arguments, one per line. Returns the exit code the script would have had.
///
/// # Safety
/// args must point to a NUL-terminated string. This takes ownership of both pipes (null or -1 for none).
#[cfg(any(windows, unix))]
#[no_mangle]
pub unsafe extern "C" fn mt_app(args: *const c_char, input: Pipe, output: Pipe) -> i32 {
    #[cfg(unix)]
    use std::os::fd::FromRawFd;
    #[cfg(windows)]
    use std::os::windows::io::FromRawHandle;
    #[cfg(unix)]
    let file = |fd: Pipe| (fd >= 0).then(|| unsafe { std::fs::File::from_raw_fd(fd) });
    #[cfg(windows)]
    let file = |handle: Pipe| (!handle.is_null()).then(|| unsafe { std::fs::File::from_raw_handle(handle) });
    let input: Box<dyn std::io::Read + Send> = match file(input) {
        Some(file) => Box::new(file),
        None => Box::new(std::io::empty()),
    };
    let mut output: Box<dyn std::io::Write> = match file(output) {
        Some(file) => Box::new(file),
        None => Box::new(std::io::sink()),
    };
    if args.is_null() {
        return 2;
    }
    let args = unsafe { CStr::from_ptr(args) }.to_string_lossy();
    let args: Vec<&str> = args.split('\n').collect();
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| app::run(&args, input, &mut output))).unwrap_or(1)
}

#[cfg(all(test, unix))]
#[test]
fn desktop_closes_both_pipes_on_bad_arguments() {
    use std::io::Read;
    use std::os::fd::IntoRawFd;
    use std::os::unix::net::UnixStream;

    let (mut reader, writer) = UnixStream::pair().unwrap();
    let input = writer.try_clone().unwrap();
    // SAFETY: both descriptors are handed over to the engine.
    assert_eq!(unsafe { mt_app(c"stats.py".as_ptr(), input.into_raw_fd(), writer.into_raw_fd()) }, 2);
    reader.set_nonblocking(true).unwrap();
    assert_eq!(reader.read(&mut [0]).unwrap(), 0);
}
