//! What the desktop app used to start Python for: one call takes a script's command line and the two pipes the app
//! made for it, does the job, and writes what the script would have printed.

use serde_json::{json, Value};
use std::io::{BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::time::{Duration, Instant};

type Input = Box<dyn Read + Send>;

const LOG_LIMIT: u64 = 1_000_000;

fn lock<T>(mutex: &Mutex<T>) -> MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(PoisonError::into_inner)
}

/// The folder Midnight told its engine to use.
fn data_dir() -> PathBuf {
    match std::env::var_os("MIDNIGHT_DIR").filter(|d| !d.is_empty()) {
        Some(dir) => dir.into(),
        None => PathBuf::from(std::env::var_os("APPDATA").unwrap_or_default()).join("Midnight"),
    }
}

fn note(dir: &Path, text: &str) {
    let path = dir.join("engine.log");
    let big = std::fs::metadata(&path).is_ok_and(|m| m.len() > LOG_LIMIT);
    let file = std::fs::OpenOptions::new().create(true).append(!big).write(true).truncate(big).open(&path);
    if let Ok(mut file) = file {
        let at = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
        let _ = writeln!(file, "{at} {text}");
    }
}

/// One engine call on a data folder; an {"error": ...} answer is an Err.
fn call(dir: &Path, name: &str, mut request: Value) -> Result<Value, String> {
    request["call"] = json!(name);
    request["data_dir"] = json!(dir);
    let what = [name, request["mode"].as_str().unwrap_or("")].join(" ").trim_end().to_string();
    let started = Instant::now();
    // A call that failed answers {"error": ...} and nothing else (besides the tests' "asked"); scrobble's own answers
    // carry an "error" next to their "ok", and those are answers, not failures.
    let answer = crate::dispatch(request.clone()).and_then(|a| match a.get("error").and_then(Value::as_str) {
        Some(e) if a.as_object().is_some_and(|o| o.keys().all(|k| k == "error" || k == "asked")) => Err(e.to_string()),
        _ => Ok(a),
    });
    match &answer {
        Ok(_) if request["mode"] == "status" => {}
        Ok(_) => note(dir, &format!("{what} ok {:.2}s", started.elapsed().as_secs_f64())),
        Err(e) => note(dir, &format!("{what} FAILED: {e}")),
    }
    answer
}

fn sync(dir: &Path, out: &mut dyn Write) -> Result<i32, String> {
    let answer = call(dir, "sync_all", json!({}))?;
    writeln!(out, "Midnight: {}", answer["sync"]).ok();
    if answer["online"] == true {
        // the slow web lookups go on in the background, so the app can show the new songs now
        // shortcut: they stop when Midnight closes and go on at the next scan; a process of their own if that is too slow
        let dir = dir.to_path_buf();
        std::thread::spawn(move || call(&dir, "fill", json!({})));
    }
    Ok(0)
}

/// Text on one line, whatever the tags hold.
fn one_line(text: &str) -> String {
    text.split_whitespace().collect::<Vec<_>>().join(" ")
}

fn stats(dir: &Path, args: &[&str], out: &mut dyn Write) -> Result<i32, String> {
    let period = match args {
        ["--period", period, "--tsv"] => *period,
        _ => return Ok(2),
    };
    let s = call(dir, "stats", json!({ "period": period, "include_all_plays": true }))?;
    let text = |v: &Value| v.as_str().unwrap_or("").to_string();
    let mut lines = vec![format!(
        "summary\t{}\t{}\t{}\t{}\t{}",
        s["all_plays"], s["total_minutes"], s["plays"], s["skips"], s["distinct_songs"]
    )];
    for (kind, key) in [("artist", "artist"), ("song", "title"), ("genre", "genre")] {
        for row in s[format!("top_{kind}s")].as_array().into_iter().flatten() {
            let mut name = text(&row[key]);
            if kind == "song" {
                if name.is_empty() {
                    let id = text(&row["track_id"]);
                    name = Path::new(&id).file_name().map_or(String::new(), |n| n.to_string_lossy().into_owned());
                }
                if name.is_empty() {
                    name = "Unknown song".to_string();
                }
                if !text(&row["artist"]).is_empty() {
                    name = format!("{name} · {}", text(&row["artist"]));
                }
            }
            lines.push(format!("{kind}\t{}\t{}", row["plays"], one_line(&name)));
        }
    }
    writeln!(out, "{}", lines.join("\n")).map_err(|e| e.to_string())?;
    Ok(0)
}

fn lyrics(dir: &Path, args: &[&str], out: &mut dyn Write) -> Result<i32, String> {
    let request = match args {
        ["--song", song] => json!({ "mode": "song", "song": song }),
        ["--library"] => json!({ "mode": "library" }),
        ["--recheck"] => json!({ "mode": "recheck" }),
        _ => return Ok(2),
    };
    let answer = call(dir, "lyrics", request)?;
    writeln!(out, "{}", answer["file"].as_str().unwrap_or("None")).ok();
    Ok(0)
}

fn scrobble(dir: &Path, args: &[&str], input: Input, out: &mut dyn Write) -> Result<i32, String> {
    let mut dir = dir.to_path_buf();
    let mut request = json!({});
    let mut mode = "";
    let mut stdin = false;
    let mut left = args.iter().copied().peekable();
    while let Some(flag) = left.next() {
        match flag {
            "--status" => mode = "status",
            "--disconnect" => mode = "disconnect",
            "--flush" => mode = "flush",
            "--check-token" => mode = "check_token",
            "--listenbrainz-login" => mode = "login",
            "--stdin" => stdin = true,
            "--skipped" => request["skipped"] = json!(true),
            "--playing-now" | "--listen" => {
                mode = if flag == "--listen" { "listen" } else { "playing_now" };
                let song = left.next_if(|v| !v.starts_with("--")).unwrap_or("");
                request["song"] = json!(song);
            }
            _ => {
                let Some(value) = left.next() else { return Ok(2) };
                match flag {
                    "--data-dir" => dir = value.into(),
                    "--set-enabled" => {
                        if value != "on" && value != "off" {
                            return Ok(2);
                        }
                        mode = "set_enabled";
                        request["on"] = json!(value == "on");
                    }
                    "--artist" | "--title" | "--album" => request[&flag[2..]] = json!(value),
                    "--duration" | "--played" | "--at" => {
                        let Ok(number) = value.parse::<f64>() else { return Ok(2) };
                        request[&flag[2..]] = json!(number);
                    }
                    _ => return Ok(2),
                }
            }
        }
    }
    if mode.is_empty() {
        return Ok(2);
    }
    if mode == "login" || mode == "check_token" {
        if stdin {
            let mut token = String::new();
            BufReader::new(input).read_line(&mut token).map_err(|e| e.to_string())?;
            request["token"] = json!(token.trim());
        } else if mode == "login" {
            request["token"] = json!("");
        }
    }
    request["mode"] = json!(mode);
    let mut answer = call(&dir, "scrobble", request)?;
    if let Some(answer) = answer.as_object_mut() {
        answer.remove("asked");
    }
    writeln!(out, "{answer}").map_err(|e| e.to_string())?;
    let fine = match mode {
        "status" | "set_enabled" | "disconnect" => true,
        "check_token" => answer["ok"] == true && answer["valid"] == true,
        "login" => answer["ok"] == true,
        "flush" => {
            answer["ok"] == true || ["disabled", "offline", "empty", "busy"].iter().any(|s| answer["status"] == *s)
        }
        _ => answer["ok"] == true || answer["status"] == "disabled" || answer["status"] == "offline",
    };
    Ok(i32::from(!fine))
}

fn stop_phone(dir: &Path) {
    let _ = call(dir, "phone", json!({ "mode": "stop" }));
}

/// The app starts the next phone job only after this one has ended (launch_rust.h).
fn phone(dir: &Path, mut input: Input, out: &mut dyn Write) -> Result<i32, String> {
    let dir = std::path::absolute(dir).map_err(|e| e.to_string())?;
    let closed = Arc::new(AtomicBool::new(false));
    // true once this job is over: a pipe that closes later must not stop the next job's server
    let over = Arc::new(Mutex::new(false));
    let (watched, seen, ended) = (dir.clone(), closed.clone(), over.clone());
    std::thread::spawn(move || {
        // ends when Midnight closes, or closes the pipe to stop syncing
        let _ = std::io::copy(&mut input, &mut std::io::sink());
        seen.store(true, Ordering::SeqCst);
        let ended = lock(&ended);
        if !*ended {
            stop_phone(&watched); // at once, even while the folders are still being scanned
        }
    });
    if closed.load(Ordering::SeqCst) {
        *lock(&over) = true;
        return Ok(0);
    }
    let started = call(&dir, "phone", json!({ "mode": "start" }));
    let served = started.and_then(|started| {
        writeln!(out, "ready\t{}", started["code"].as_str().unwrap_or("")).and_then(|()| out.flush()).ok();
        loop {
            let status = call(&dir, "phone", json!({ "mode": "status" }))?;
            if status["running"] != true {
                if status["finished"] == true {
                    writeln!(out, "done").and_then(|()| out.flush()).ok();
                }
                return Ok(0);
            }
            // the pipe can close before the server is there to be told: seen here then
            if closed.load(Ordering::SeqCst) {
                return Ok(0);
            }
            std::thread::sleep(Duration::from_millis(250));
        }
    });
    *lock(&over) = true;
    stop_phone(&dir);
    served
}

/// Runs one of the app's engine jobs: args are the script's name and its arguments. Returns its exit code.
pub fn run(args: &[&str], input: Input, out: &mut dyn Write) -> i32 {
    let dir = data_dir();
    let args = args.strip_prefix(&["-B"]).unwrap_or(args);
    let done = match args.split_first() {
        Some((&"sync.py", _)) => sync(&dir, out),
        Some((&"stats.py", rest)) => stats(&dir, rest, out),
        Some((&"lyrics.py", rest)) => lyrics(&dir, rest, out),
        Some((&"scrobble.py", rest)) => scrobble(&dir, rest, input, out),
        Some((&"phone_sync.py", _)) => phone(&dir, input, out),
        _ => Ok(2),
    };
    done.unwrap_or_else(|e| {
        writeln!(out, "Midnight: {e}").ok();
        1
    })
}
