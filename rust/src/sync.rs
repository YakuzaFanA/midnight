//! engine/sync.py's main: the music folder list, the scan, home.tsv, and then the online lookups.
//! A DLL starts no processes of its own, so the player calls "sync_all" and then, on a thread of its own, "fill".

use crate::datafile::{online, write_text};
use crate::library::Result;
use serde::Deserialize;
use serde_json::{json, Value};
use std::path::{Path, PathBuf};

/// Windows' known Music folder, else Music in the home folder.
fn music_folder() -> PathBuf {
    #[cfg(windows)]
    {
        #[repr(C)]
        struct Guid(u32, u16, u16, [u8; 8]);
        #[link(name = "shell32")]
        extern "system" {
            fn SHGetKnownFolderPath(id: *const Guid, flags: u32, token: isize, path: *mut *mut u16) -> i32;
        }
        #[link(name = "ole32")]
        extern "system" {
            fn CoTaskMemFree(memory: *mut std::ffi::c_void);
        }
        let id = Guid(0x4BD8D571, 0x6D19, 0x48D3, [0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43]);
        let mut path: *mut u16 = std::ptr::null_mut();
        // SAFETY: Windows fills path with a NUL-terminated string that is read once and then freed
        let found = unsafe {
            let ok = SHGetKnownFolderPath(&id, 0, 0, &mut path) == 0 && !path.is_null();
            let text = ok.then(|| {
                let length = (0..).take_while(|&i| *path.add(i) != 0).count();
                String::from_utf16_lossy(std::slice::from_raw_parts(path, length))
            });
            CoTaskMemFree(path.cast());
            text
        };
        if let Some(folder) = found.filter(|f| !f.is_empty()) {
            return PathBuf::from(folder);
        }
    }
    let home = std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" }).unwrap_or_default();
    Path::new(&home).join("Music")
}

fn part<T: serde::de::DeserializeOwned>(request: Value, run: impl FnOnce(T) -> Result<Value>) -> Result<Value> {
    serde_json::from_value(request).map_err(|e| e.to_string()).and_then(run)
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    /// for tests: made-up web answers and an AI key, passed on to the lookups
    canned: Option<Value>,
    api_key: Option<String>,
    provider: Option<String>,
}

/// Scan, then home.tsv. "online" says whether "fill" has anything to do.
pub fn run_all(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    let roots = dir.join("music_dirs.txt");
    if !roots.exists() {
        let note = "# One music folder per line. The engine adds every song it finds in them.\n";
        let folder = music_folder();
        if !folder.is_absolute() {
            return Err("the Music folder could not be found".to_string());
        }
        let newline = if cfg!(windows) { "\r\n" } else { "\n" };
        write_text(&roots, &format!("{note}{}\n", folder.display()).replace('\n', newline))?;
    }
    let found = part(json!({ "data_dir": dir }), crate::scan::run)?;
    let exported = part(json!({ "data_dir": dir }), crate::export::run)?;
    Ok(json!({ "sync": found, "export": exported, "online": online(dir) }))
}

/// Lyrics, covers, moods and artist info, side by side; home.tsv again when covers or moods changed it.
pub fn fill(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    if !online(dir) {
        return Ok(json!({ "offline": true }));
    }
    let ask = |mode: Option<&str>| {
        let mut request = json!({ "data_dir": dir, "canned": r.canned, "api_key": r.api_key, "provider": r.provider });
        if let Some(mode) = mode {
            request["mode"] = json!(mode);
        }
        request
    };
    // home.tsv again as soon as covers or moods are in, not after the slow artist texts
    // one export at a time: the one that starts last has seen everything and writes last
    let exporting = std::sync::Mutex::new(());
    let export_after = |done: Result<Value>, key: &str| {
        if done.as_ref().map_or(true, |d| d[key].as_u64().unwrap_or(0) > 0) {
            let _one = exporting.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
            if let Err(e) = part(json!({ "data_dir": dir }), crate::export::run) {
                return done.map(|mut d| {
                    d["export_error"] = json!(e);
                    d
                });
            }
        }
        done
    };
    let [lyrics, covers, feelings, artists] = std::thread::scope(|scope| {
        let jobs = [
            scope.spawn(|| part(ask(Some("library")), crate::lyrics::run)),
            scope.spawn(|| export_after(part(ask(None), crate::covers::run), "art")),
            scope.spawn(|| export_after(part(ask(None), crate::feelings::run), "done")),
            scope.spawn(|| part(ask(None), crate::artistinfo::run)),
        ];
        jobs.map(|job| {
            let done = job.join().unwrap_or_else(|_| Err("a lookup stopped".to_string()));
            let mut done = done.unwrap_or_else(|e| json!({ "error": e }));
            if let Some(done) = done.as_object_mut() {
                done.remove("asked");
            }
            done
        })
    });
    Ok(json!({ "lyrics": lyrics, "covers": covers, "feelings": feelings, "artists": artists }))
}

#[cfg(test)]
mod tests {
    #[test]
    fn music_folder() {
        let folder = super::music_folder();
        assert!(folder.is_dir(), "{}", folder.display());
        println!("MUSIC={}", folder.display());
    }
}
