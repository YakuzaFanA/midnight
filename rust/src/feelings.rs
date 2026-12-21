//! engine/feelings.py: for songs whose lyrics cannot tell, what Claude Haiku says they are about, from the title,
//! the artist and the song's Wikipedia article. Only with the person's key and MIDNIGHT_AI_PROVIDER=anthropic.

use crate::datafile::{claim, online, read_json_kept, write_json};
use crate::library::{self, normcase, Result, Store};
use crate::musicfacts::{self as facts, key, text};
use crate::taste::{self, Track};
use crate::web::{self, Canned, Web};
use regex::Regex;
use serde::Deserialize;
use serde_json::{json, Value};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::LazyLock;

const BATCH: usize = 150;
const ARTICLE_CHARS: usize = 1500;
const URL: &str = "https://api.anthropic.com/v1/messages";
const MODEL: &str = "claude-haiku-5-5";
const EFFORT: &str = "medium";
const ANSWERS: [&str; 4] = ["heartbreak", "love", "neutral", "unknown"];
const SYSTEM: &str =
    "You sort songs for a music player's mood mixes. Answer with exactly one word: heartbreak (the song \
is about a breakup, losing someone, loneliness or longing for a lost love), love (it is about being in love or wanting \
someone), neutral (it is about something else, such as dancing, a place, a party or life), or unknown (you are not \
sure). Use the article given; if there is none, answer from what you know of the song only when you are sure, \
otherwise unknown.";

fn wiki_article(web: &Web, title: &str, artist: &str) -> Result<String> {
    static NOTE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*[(\[].*?[)\]]").unwrap());
    static SPACES: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+").unwrap());
    let clean = NOTE.replace_all(title, "").trim().to_string();
    if clean.is_empty() {
        return Ok(String::new());
    }
    let api =
        |pairs: &[(&str, &str)]| facts::get(web, &format!("https://en.wikipedia.org/w/api.php?{}", web::query(pairs)));
    let search = format!("\"{clean}\" {artist} song");
    let hits = api(&[
        ("action", "query"),
        ("list", "search"),
        ("srlimit", "3"),
        ("format", "json"),
        ("srsearch", search.trim()),
    ])?;
    let wanted = key(&clean);
    let page = facts::list(&hits, "/query/search")
        .iter()
        .map(|h| text(h, "title"))
        .find(|t| !wanted.is_empty() && key(t).contains(&wanted));
    let Some(page) = page.filter(|p| !p.is_empty()) else { return Ok(String::new()) };
    web.pause(1.0);
    let found = facts::extract(&api(&[
        ("action", "query"),
        ("prop", "extracts"),
        ("explaintext", "1"),
        ("exintro", "1"),
        ("redirects", "1"),
        ("format", "json"),
        ("titles", page),
    ])?);
    Ok(SPACES.replace_all(&found, " ").trim().chars().take(ARTICLE_CHARS).collect())
}

/// Claude's answer, one of ANSWERS; None when it stopped answering (no network, out of credit, refused).
fn ask(web: &Web, api_key: &str, track: &Track, article: &str) -> Option<&'static str> {
    let mut parts = vec![
        format!("Song: {}", track.title.as_deref().unwrap_or("")),
        format!("Artist: {}", track.artist.as_deref().unwrap_or("")),
    ];
    if !article.is_empty() {
        parts.push(format!("Wikipedia: {article}"));
    }
    let body = json!({ "model": MODEL, "max_tokens": 1024, "system": SYSTEM,
        "messages": [{ "role": "user", "content": parts.join("\n") }], "output_config": { "effort": EFFORT } });
    let headers = [("x-api-key", api_key), ("anthropic-version", "2023-06-01"), ("content-type", "application/json")];
    let mut tried = 0;
    let data: Value = loop {
        let answer = web.post(URL, &headers, &body.to_string(), 60).ok()?;
        match answer.status {
            200..=299 => break serde_json::from_slice(&answer.body).ok()?,
            429 | 500 | 502 | 503 | 504 if tried < 3 => {
                web.pause((2u64 << tried) as f64);
                tried += 1;
            }
            _ => return None,
        }
    };
    if data["stop_reason"] == "refusal" {
        return None;
    }
    let reply: String =
        data["content"].as_array()?.iter().filter(|b| b["type"] == "text").map(|b| text(b, "text")).collect();
    let lower = reply.to_lowercase();
    let word = lower.split(|c: char| !c.is_ascii_lowercase()).find(|w| !w.is_empty()).unwrap_or("");
    Some(ANSWERS.into_iter().find(|a| *a == word).unwrap_or("unknown"))
}

/// Looks up songs not looked up before. Returns how many were answered.
fn fill(web: &Web, dir: &Path, mut tracks: Vec<Track>, api_key: &str) -> Result<usize> {
    let path = dir.join("feelings.json");
    let mut known = read_json_kept(&path)?;
    library::attach_feelings(&mut tracks, dir, &Value::Null); // lyrics alone first: no lookup when they already tell
    let (mut done, mut failed) = (0, 0);
    for t in &tracks {
        let id = normcase(&t.id);
        let told = t.feeling.as_deref().is_some_and(|f| !f.is_empty());
        if done >= BATCH || known.contains_key(&id) || told || taste::is_instrumental(t) {
            continue;
        }
        if !online(dir) {
            break;
        }
        let Ok(article) = wiki_article(web, t.title.as_deref().unwrap_or(""), t.artist.as_deref().unwrap_or("")) else {
            failed += 1;
            if failed == 5 {
                break; // Wikipedia is down
            }
            continue;
        };
        let Some(answer) = ask(web, api_key, t, &article) else { break };
        known.insert(id, json!(answer));
        done += 1;
        if done % 10 == 0 {
            write_json(&path, &known)?;
        }
        web.pause(1.0);
    }
    write_json(&path, &known)?;
    Ok(done)
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    canned: Option<HashMap<String, Canned>>,
    /// default: the ANTHROPIC_API_KEY and MIDNIGHT_AI_PROVIDER variables
    api_key: Option<String>,
    provider: Option<String>,
}

/// feelings.py --library. The caller exports home.tsv again when done is above 0.
pub fn run(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    let setting = |given: Option<String>, name: &str| given.or_else(|| std::env::var(name).ok()).unwrap_or_default();
    let api_key = setting(r.api_key, "ANTHROPIC_API_KEY");
    // a key kept on the PC for other programs is not a yes: this asks for MIDNIGHT_AI_PROVIDER as well
    if api_key.is_empty() || setting(r.provider, "MIDNIGHT_AI_PROVIDER") != "anthropic" || !online(dir) {
        return Ok(json!({ "done": 0 }));
    }
    let lock = dir.join("feelings.lock");
    let Some(held) = claim(&lock, 3600.0)? else { return Ok(json!({ "busy": true })) };
    let web = Web::new(r.canned);
    let done = Store::open(&dir.join("taste.db")).and_then(|store| fill(&web, dir, store.tracks()?, &api_key));
    drop(held);
    Ok(json!({ "done": done?, "asked": web.seen() }))
}
