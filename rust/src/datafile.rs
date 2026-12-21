//! engine/datafile.py: whole-file writes, JSON files and the lock two writers share.

use crate::library::Result;
use serde_json::{Map, Value};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const LOCK_STALE: f64 = 60.0;
const OWNER_GRACE: f64 = 10.0;

/// False when "Online lookups" is off in Midnight's settings: then nothing may be asked on the web.
pub fn online(data_dir: &Path) -> bool {
    !data_dir.join("no_online").exists()
}

pub fn now() -> f64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64())
}

pub fn modified(path: &Path) -> Option<f64> {
    let changed = path.metadata().ok()?.modified().ok()?;
    Some(changed.duration_since(UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64()))
}

/// Seconds since a file was changed; None when there is no file.
pub fn age(path: &Path) -> Option<f64> {
    Some(now() - modified(path)?)
}

/// A saved file path whose file is gone, found again by name in folder (the data folder was moved or renamed).
pub fn moved(path: &str, folder: &Path) -> String {
    let old = Path::new(path);
    if path.is_empty() || old.exists() {
        return path.to_string();
    }
    let lower = |p: Option<&std::ffi::OsStr>| p.map(|n| n.to_string_lossy().to_lowercase()).unwrap_or_default();
    if lower(old.parent().and_then(Path::file_name)) != lower(folder.file_name()) {
        return path.to_string();
    }
    match old.file_name().map(|n| folder.join(n)) {
        Some(again) if again.is_file() => again.to_string_lossy().into_owned(),
        _ => path.to_string(),
    }
}

/// Writes through a temporary file and a rename, so a reader never sees a half-written file.
pub fn write_text(path: &Path, text: &str) -> Result<()> {
    write_whole(path, text, false)
}

/// For files with a token in them: only the owner may read them (Windows keeps the folder's permissions).
pub fn write_private(path: &Path, text: &str) -> Result<()> {
    write_whole(path, text, true)
}

fn write_whole(path: &Path, text: &str, private: bool) -> Result<()> {
    static COUNT: AtomicU32 = AtomicU32::new(0);
    let fail = |e: std::io::Error| format!("{}: {e}", path.display());
    if let Some(folder) = path.parent() {
        std::fs::create_dir_all(folder).map_err(fail)?;
    }
    let mut name = path.file_name().unwrap_or_default().to_os_string();
    name.push(format!(".{}-{}.tmp", std::process::id(), COUNT.fetch_add(1, Ordering::Relaxed)));
    let temp = path.with_file_name(name);
    let _ = std::fs::remove_file(&temp); // left by a crash: its permissions must not carry over
    let mut options = std::fs::OpenOptions::new();
    options.write(true).create_new(true);
    #[cfg(unix)]
    if private {
        std::os::unix::fs::OpenOptionsExt::mode(&mut options, 0o600);
    }
    #[cfg(not(unix))]
    let _ = private;
    let written = options.open(&temp).and_then(|mut file| {
        std::io::Write::write_all(&mut file, text.as_bytes())?;
        file.sync_all()
    });
    if let Err(e) = written {
        let _ = std::fs::remove_file(&temp);
        return Err(fail(e));
    }
    let mut attempt = 0;
    while let Err(e) = std::fs::rename(&temp, path) {
        // Windows: a reader holding the file open makes the rename fail for a moment
        attempt += 1;
        if e.kind() != std::io::ErrorKind::PermissionDenied || attempt >= 20 {
            let _ = std::fs::remove_file(&temp);
            return Err(fail(e));
        }
        std::thread::sleep(Duration::from_millis(50));
    }
    Ok(())
}

pub fn write_json(path: &Path, data: &Map<String, Value>) -> Result<()> {
    write_text(path, &serde_json::to_string(data).map_err(|e| e.to_string())?)
}

/// The JSON object in path, or an empty one when the file is missing, broken or not an object.
pub fn read_json(path: &Path) -> Map<String, Value> {
    std::fs::read(path).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_default()
}

/// Like read_json, but a damaged file is moved aside first, so it is not overwritten and lost.
pub fn read_json_kept(path: &Path) -> Result<Map<String, Value>> {
    let bytes = match std::fs::read(path) {
        Ok(bytes) => bytes,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(Map::new()),
        Err(e) => return Err(format!("{}: {e}", path.display())),
    };
    if let Ok(map) = serde_json::from_slice(&bytes) {
        return Ok(map);
    }
    let base = format!("{}.damaged", path.display());
    let mut target = PathBuf::from(&base);
    let mut n = 1;
    while target.exists() {
        n += 1;
        target = PathBuf::from(format!("{base}{n}"));
    }
    std::fs::rename(path, target).map_err(|e| e.to_string())?;
    Ok(Map::new())
}

#[cfg(windows)]
fn process_alive(pid: u32) -> bool {
    extern "system" {
        fn OpenProcess(access: u32, inherit: i32, pid: u32) -> isize;
        fn GetExitCodeProcess(process: isize, code: *mut u32) -> i32;
        fn CloseHandle(handle: isize) -> i32;
    }
    // SAFETY: the handle is checked and closed; code outlives the call
    unsafe {
        let handle = OpenProcess(0x1000, 0, pid); // PROCESS_QUERY_LIMITED_INFORMATION
        if handle == 0 {
            return std::io::Error::last_os_error().raw_os_error() == Some(5); // access denied: it runs, as another user
        }
        let mut code = 0;
        let running = GetExitCodeProcess(handle, &mut code) != 0 && code == 259;
        CloseHandle(handle);
        running
    }
}

#[cfg(not(windows))]
fn process_alive(pid: u32) -> bool {
    extern "C" {
        fn kill(pid: i32, signal: i32) -> i32;
    }
    let Ok(pid) = i32::try_from(pid) else { return false };
    // SAFETY: signal 0 sends nothing, it only asks whether the process is there
    pid > 0
        && (unsafe { kill(pid, 0) } == 0
            || std::io::Error::last_os_error().kind() == std::io::ErrorKind::PermissionDenied)
}

/// Runs work while holding the lock file; an error when the lock stays taken.
pub fn locked<T>(path: &Path, wait: f64, work: impl FnOnce() -> Result<T>) -> Result<T> {
    if let Some(folder) = path.parent() {
        std::fs::create_dir_all(folder).map_err(|e| e.to_string())?;
    }
    let deadline = Instant::now() + Duration::from_secs_f64(wait);
    loop {
        match std::fs::OpenOptions::new().write(true).create_new(true).open(path) {
            Ok(mut file) => {
                let _ = std::io::Write::write_all(&mut file, std::process::id().to_string().as_bytes());
                break;
            }
            Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => {
                let owner = || std::fs::read_to_string(path).ok().and_then(|s| s.trim().parse::<u32>().ok());
                let abandoned = age(path).is_some_and(|a| {
                    a > LOCK_STALE && (a > LOCK_STALE * OWNER_GRACE || !owner().is_some_and(process_alive))
                });
                if abandoned && std::fs::remove_file(path).is_ok() {
                    continue;
                }
            }
            // Windows: opening a lock file while it is being deleted is refused for a moment
            Err(e) if e.kind() == std::io::ErrorKind::PermissionDenied => {
                // no lock file after all this time: the folder itself cannot be written
                if Instant::now() >= deadline && !path.exists() {
                    return Err(format!("{}: {e}", path.display()));
                }
            }
            Err(e) => return Err(format!("{}: {e}", path.display())),
        }
        if Instant::now() >= deadline {
            return Err(format!("lock timed out: {}", path.display()));
        }
        std::thread::sleep(Duration::from_millis(10));
    }
    let _held = Held(path); // also removed when work panics
    work()
}

/// Removes its lock file when dropped.
pub struct Held<P: AsRef<Path>>(P);

impl<P: AsRef<Path>> Drop for Held<P> {
    fn drop(&mut self) {
        for _ in 0..10 {
            match std::fs::remove_file(self.0.as_ref()) {
                Err(e) if e.kind() == std::io::ErrorKind::PermissionDenied => {
                    std::thread::sleep(Duration::from_millis(10))
                }
                _ => break,
            }
        }
    }
}

/// The marker of a long job: None while another run holds it, unless it has not been touched for `stale` seconds.
pub fn claim(path: &Path, stale: f64) -> Result<Option<Held<PathBuf>>> {
    if let Some(folder) = path.parent() {
        std::fs::create_dir_all(folder).map_err(|e| e.to_string())?;
    }
    // held by a run that is still going, or too young to say
    let taken = || {
        let owner = || std::fs::read_to_string(path).ok().and_then(|s| s.trim().parse::<u32>().ok());
        age(path).is_some_and(|a| a < stale || (a < stale * OWNER_GRACE && owner().is_some_and(process_alive)))
    };
    if taken() {
        return Ok(None);
    }
    // one at a time from here: a second run must not remove the marker the first has just made
    let mut guard = path.as_os_str().to_os_string();
    guard.push(".taking");
    let done = locked(Path::new(&guard), 2.0, || {
        if taken() {
            return Ok(None);
        }
        let _ = std::fs::remove_file(path);
        match std::fs::OpenOptions::new().write(true).create_new(true).open(path) {
            Ok(mut file) => {
                let _ = std::io::Write::write_all(&mut file, std::process::id().to_string().as_bytes());
                Ok(Some(Held(path.to_path_buf())))
            }
            // Windows refuses for a moment while the old one is being deleted: try next time
            Err(e) if matches!(e.kind(), std::io::ErrorKind::AlreadyExists | std::io::ErrorKind::PermissionDenied) => {
                Ok(None)
            }
            Err(e) => Err(format!("{}: {e}", path.display())),
        }
    });
    match done {
        Err(e) if e.starts_with("lock timed out") => Ok(None),
        other => other,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn folder(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("midnight-test-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn a_panic_leaves_no_lock() {
        let dir = folder("panic");
        let lock = dir.join("a.lock");
        let done = std::panic::catch_unwind(|| locked(&lock, 0.0, || -> Result<()> { panic!("stop") }));
        assert!(done.is_err() && !lock.exists());
        let done = std::panic::catch_unwind(|| {
            let _held = claim(&lock, 60.0).unwrap();
            panic!("stop");
        });
        assert!(done.is_err() && !lock.exists());
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn one_claim_at_a_time() {
        let dir = folder("claim");
        let lock = dir.join("a.lock");
        let first = claim(&lock, 60.0).unwrap();
        assert!(first.is_some() && claim(&lock, 60.0).unwrap().is_none());
        drop(first);
        assert!(!lock.exists());
        std::fs::write(&lock, "4000000000").unwrap(); // no such process
        std::thread::sleep(Duration::from_millis(20));
        assert!(claim(&lock, 0.01).unwrap().is_some(), "an abandoned marker is taken over");
        std::fs::write(&lock, std::process::id().to_string()).unwrap();
        std::thread::sleep(Duration::from_millis(20));
        assert!(claim(&lock, 0.015).unwrap().is_none(), "a running owner keeps it");
        std::fs::remove_dir_all(dir).unwrap();
    }
}
