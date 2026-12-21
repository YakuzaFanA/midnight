//! engine/export.py and names.py: writes home.tsv and artist_merge.tsv for the app.

use crate::datafile::write_text;
use crate::library::{self, normcase, path_key, read_roots, read_text, text_lines, Result, Roots, Store};
use crate::lists::{self, mood_mix_name};
use crate::pyrandom::PyRandom;
use crate::taste::{artist_key, normalize_text, play_weight, preference, song_key, Track, MOOD_COUNT};
use chrono::{Datelike, Local, NaiveDate};
use indexmap::IndexMap;
use regex::Regex;
use serde::Deserialize;
use serde_json::{json, Value};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::LazyLock;
use std::time::{SystemTime, UNIX_EPOCH};
use unicode_normalization::UnicodeNormalization;

const FREQUENT: usize = 8;
const FREQUENT_DAYS: f64 = 7.0;
const RECENT: usize = 12;
const MOOD_SIZE: usize = 40;
const MIN_ALBUM_TRACKS: usize = 4;

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    now: Option<f64>,
    today: Option<String>,
    hour: Option<i64>,
    /// seed for the browse mixes, which change on every export; only tests set it
    browse_seed: Option<u64>,
}

struct List {
    name: String,
    kind: String,
    subtitle: String,
    tracks: Vec<Track>,
}

fn list(name: &str, kind: &str, tracks: Vec<Track>) -> List {
    List { name: name.to_string(), kind: kind.to_string(), subtitle: String::new(), tracks }
}

fn clean(value: &str) -> String {
    value.replace(['\t', '\r', '\n'], " ")
}

fn lines(lists: &[List]) -> Vec<String> {
    let mut out = Vec::new();
    for p in lists {
        let header = format!("P\t{}\t{}", clean(&p.name), clean(&p.kind));
        let sub = clean(&p.subtitle);
        out.push(if sub.is_empty() { header } else { format!("{header}\t{sub}") });
        for t in &p.tracks {
            // + 0.0 turns -0 into 0, as int() prints it
            let number = |v: Option<f64>| format!("{:.0}", v.unwrap_or(0.0).trunc() + 0.0);
            let text = |v: &Option<String>| clean(v.as_deref().unwrap_or(""));
            out.push(
                [
                    "T".to_string(),
                    clean(&t.id),
                    text(&t.title),
                    text(&t.artist),
                    text(&t.genre),
                    number(t.bpm),
                    number(t.duration),
                    text(&t.art),
                    text(&t.album),
                ]
                .join("\t"),
            );
        }
    }
    out
}

/// The lines of the DJ block already in home.tsv.
fn dj_block(home: &Path) -> Vec<String> {
    let bytes = std::fs::read(home).unwrap_or_default();
    let mut out = Vec::new();
    let mut inside = false;
    for line in String::from_utf8_lossy(&bytes).split(['\n', '\r']).filter(|l| !l.is_empty()) {
        let row: Vec<&str> = line.split('\t').collect();
        if row[0] == "P" {
            if inside {
                break;
            }
            inside = row.len() >= 3 && row[1] == "DJ" && row[2] == "dj";
        }
        if inside {
            out.push(line.to_string());
        }
    }
    out
}

fn dj_paths(block: &[String]) -> Vec<String> {
    block
        .iter()
        .filter_map(|line| {
            let mut row = line.split('\t');
            (row.next() == Some("T")).then(|| row.next()).flatten().filter(|p| !p.is_empty()).map(String::from)
        })
        .collect()
}

/// One file per song: same title (versions in brackets are other songs), same first artist, same length within 2 s.
fn without_doubles<'a>(tracks: &[&'a Track], liked: &HashSet<String>) -> Vec<&'a Track> {
    let none = HashMap::new();
    let mut ordered: Vec<&Track> = tracks.to_vec();
    ordered.sort_by_cached_key(|t| std::cmp::Reverse(Ranked((liked.contains(&normcase(&t.id)), preference(t, &none)))));
    let mut kept = Vec::new();
    let mut seen: HashMap<(String, String), Vec<f64>> = HashMap::new();
    let mut paths: HashSet<String> = HashSet::new();
    for t in ordered {
        let path = path_key(&t.id);
        if paths.contains(&path) {
            continue;
        }
        if let (Some((_, artist)), Some(length)) = (song_key(t), t.duration.filter(|d| *d != 0.0)) {
            if !artist.is_empty() {
                let lengths = seen.entry((normalize_text(t.title.as_deref().unwrap_or("")), artist)).or_default();
                if !liked.contains(&normcase(&t.id)) && lengths.iter().any(|other| (length - other).abs() <= 2.0) {
                    continue;
                }
                lengths.push(length);
            }
        }
        kept.push(t);
        paths.insert(path);
    }
    kept
}

/// (liked file, preference) with a total order, for sorting.
struct Ranked<T>(T);
impl<T: PartialOrd> PartialEq for Ranked<T> {
    fn eq(&self, other: &Self) -> bool {
        self.cmp(other).is_eq()
    }
}
impl<T: PartialOrd> PartialOrd for Ranked<T> {
    fn partial_cmp(&self, other: &Self) -> Option<std::cmp::Ordering> {
        Some(self.cmp(other))
    }
}
impl<T: PartialOrd> Eq for Ranked<T> {}
impl<T: PartialOrd> Ord for Ranked<T> {
    fn cmp(&self, other: &Self) -> std::cmp::Ordering {
        self.0.partial_cmp(&other.0).unwrap_or(std::cmp::Ordering::Equal)
    }
}

/// The songs with the most positive plays in the last week, one per song, ties broken by recency.
fn frequent_tracks(plays: &[crate::taste::Play], by: &HashMap<&str, &Track>, roots: &Roots, now: f64) -> Vec<Track> {
    let eligible: HashMap<&str, &Track> = by.iter().filter(|(id, _)| roots.holds(id)).map(|(k, v)| (*k, *v)).collect();
    #[derive(Default)]
    struct Group {
        total: f64,
        latest: f64,
        copies: Vec<String>,
    }
    let mut groups: IndexMap<String, Group> = IndexMap::new();
    let mut latest_of: HashMap<&str, f64> = HashMap::new();
    let mut counts: HashMap<String, usize> = HashMap::new();
    for p in plays {
        let id = p.track_id.as_str();
        let Some(t) = eligible.get(id) else { continue };
        if (now - p.at) / 86400.0 > FREQUENT_DAYS {
            continue;
        }
        let weight = play_weight(p.listened, p.duration);
        if weight <= 0.0 {
            continue;
        }
        // a NUL keeps a song's name apart from a file path
        let key = song_key(t).map_or_else(|| id.to_string(), |(a, b)| format!("\0{a}\0{b}"));
        let group = groups.entry(key).or_default();
        group.total += weight;
        group.latest = group.latest.max(p.at);
        if !group.copies.iter().any(|c| c == id) {
            group.copies.push(id.to_string());
        }
        let at = latest_of.entry(id).or_insert(-1.0);
        *at = at.max(p.at);
        *counts.entry(id.to_string()).or_default() += 1;
    }
    let mut ranked: Vec<&Group> = groups.values().collect();
    ranked.sort_by(|a, b| b.total.total_cmp(&a.total).then(b.latest.total_cmp(&a.latest)));
    ranked
        .into_iter()
        .take(FREQUENT)
        .map(|g| {
            let key = |id: &str| (preference(eligible[id], &counts), latest_of[id]);
            let mut best = g.copies[0].as_str();
            for id in &g.copies[1..] {
                if key(id) > key(best) {
                    best = id;
                }
            }
            eligible[best].clone()
        })
        .collect()
}

fn today_of(r: &Request) -> Result<NaiveDate> {
    match &r.today {
        Some(day) => NaiveDate::parse_from_str(day, "%Y-%m-%d").map_err(|e| format!("today: {e}")),
        None => Ok(Local::now().date_naive()),
    }
}

fn home_lists(store: &mut Store, r: &Request, roots: &Roots, kept_dj: Vec<String>) -> Result<Vec<List>> {
    let dir = r.data_dir.as_path();
    let now = r.now.unwrap_or_else(|| SystemTime::now().duration_since(UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64()));
    let hour = r.hour.unwrap_or_else(|| crate::taste::local_hour(now));
    let today = today_of(r)?;
    let day_number = today.num_days_from_ce() as u64;

    let all = store.tracks()?;
    let by: HashMap<&str, &Track> =
        all.iter().filter(|t| Path::new(&t.id).is_file()).map(|t| (t.id.as_str(), t)).collect();
    let pick = |ids: &[String], inside: bool| -> Vec<Track> {
        ids.iter()
            .filter_map(|i| by.get(i.as_str()).filter(|_| !inside || roots.holds(i)).map(|t| (*t).clone()))
            .collect()
    };
    let auto = lists::refresh(store, dir, &today.format("%Y-%m-%d").to_string(), day_number, now, hour)?;
    let plays = store.plays()?;

    // the DJ set
    let mut wanted: Vec<String> =
        kept_dj.into_iter().filter(|i| by.contains_key(i.as_str()) && roots.holds(i)).collect();
    if wanted.is_empty() {
        wanted = lists::dj_set(store, dir, day_number, now, hour, roots)?;
    }
    let mut seen_songs = HashSet::new();
    let dj: Vec<Track> =
        pick(&wanted, false).into_iter().filter(|t| song_key(t).is_none_or(|k| seen_songs.insert(k))).collect();

    let mut out = Vec::new();
    if !dj.is_empty() {
        out.push(list("DJ", "dj", dj));
    }
    let frequent = frequent_tracks(&plays, &by, roots, now);
    if !frequent.is_empty() {
        out.push(list("Played lately", "frequent", frequent));
    }
    for p in auto {
        let mut shown = list(&p.name, &p.kind, pick(&p.tracks, true));
        shown.subtitle = p.subtitle;
        out.push(shown);
    }

    let mut ordered: Vec<&crate::taste::Play> = plays.iter().collect();
    ordered.sort_by(|a, b| b.at.total_cmp(&a.at));
    let mut recent = Vec::new();
    let (mut seen, mut songs) = (HashSet::new(), HashSet::new());
    for p in ordered {
        let id = p.track_id.as_str();
        if let Some(t) = by.get(id).filter(|_| !seen.contains(id)) {
            let key = song_key(t);
            if key.as_ref().is_some_and(|k| songs.contains(k)) {
                continue;
            }
            seen.insert(id);
            songs.extend(key);
            recent.push((*t).clone());
        }
    }
    recent.truncate(RECENT);
    if !recent.is_empty() {
        out.push(list("Recently played", "recent", recent));
    }

    let mine: Vec<&Track> = all.iter().filter(|t| roots.holds(&t.id) && Path::new(&t.id).is_file()).collect();
    let liked: HashSet<String> = text_lines(&read_text(&dir.join("likes.txt"))).map(normcase).collect();
    let mut everything = without_doubles(&mine, &liked);
    everything.sort_by_cached_key(|t| {
        let lower =
            |v: &Option<String>, empty: &str| v.as_deref().filter(|s| !s.is_empty()).unwrap_or(empty).to_lowercase();
        (lower(&t.artist, "~"), lower(&t.title, ""))
    });
    out.push(list("Your songs", "library", everything.into_iter().cloned().collect()));

    // one browse list per mood, new on every export
    let mood_taste = library::load_taste(store, dir, now)?;
    let seed = r
        .browse_seed
        .unwrap_or_else(|| SystemTime::now().duration_since(UNIX_EPOCH).map_or(1, |d| d.as_nanos() as u64));
    for m in 0..MOOD_COUNT {
        let tracks = mood_taste.generate(m, MOOD_SIZE, &mut PyRandom::new(seed), None, None);
        let tracks: Vec<Track> = tracks.into_iter().filter(|t| roots.holds(&t.id)).cloned().collect();
        out.push(list(&mood_mix_name(m), "browse", tracks));
    }
    Ok(out)
}

static NOTE: LazyLock<Regex> = LazyLock::new(|| {
    Regex::new(r"(?i)\s*[\(\[][^)\]]*?(?:remaster|deluxe|expanded|anniversary|edition|bonus|mono|stereo|\b(?:19|20)\d\d\b)[^)\]]*[\)\]]").unwrap()
});
static NATIVE: LazyLock<Regex> =
    LazyLock::new(|| Regex::new("[\u{3040}-\u{30ff}\u{3400}-\u{9fff}\u{ac00}-\u{d7af}]").unwrap());

fn album_key(album: Option<&str>) -> String {
    let name: String = album.unwrap_or("").nfkc().collect();
    NOTE.replace_all(&name, "").split_whitespace().collect::<Vec<_>>().join(" ").to_lowercase()
}

/// Maps an artist key to the key it counts as (the owner's artist_aliases.tsv, or one album holding both scripts).
pub fn artist_aliases(tracks: &[&Track], dir: &Path) -> HashMap<String, String> {
    let mut merged: HashMap<String, String> = HashMap::new();
    let text =
        std::fs::read(dir.join("artist_aliases.tsv")).ok().and_then(|b| String::from_utf8(b).ok()).unwrap_or_default();
    for line in text.split(['\n', '\r']).filter(|l| !l.is_empty()) {
        let names: Vec<String> =
            line.split('\t').map(|n| artist_key(&Track { artist: Some(n.to_string()), ..Track::default() })).collect();
        if names.len() >= 2 && names.iter().all(|n| !n.is_empty()) {
            for other in &names[1..] {
                merged.insert(other.clone(), names[0].clone());
            }
        }
    }
    let mut albums: IndexMap<String, IndexMap<String, usize>> = IndexMap::new();
    for t in tracks {
        let (name, album) = (artist_key(t), album_key(t.album.as_deref()));
        if !name.is_empty() && !album.is_empty() {
            *albums.entry(album).or_default().entry(name).or_default() += 1;
        }
    }
    for names in albums.values() {
        let native: Vec<&String> = names.keys().filter(|n| NATIVE.is_match(n)).collect();
        let latin: Vec<&String> = names.keys().filter(|n| !NATIVE.is_match(n)).collect();
        if native.len() == 1 && latin.len() == 1 && names.values().sum::<usize>() >= MIN_ALBUM_TRACKS {
            merged.entry(native[0].clone()).or_insert_with(|| latin[0].clone());
        }
    }
    merged
        .keys()
        .map(|start| {
            let mut key = start;
            let mut seen = HashSet::new();
            while merged.contains_key(key) && seen.insert(key) {
                key = &merged[key];
            }
            (start.clone(), key.clone())
        })
        .collect()
}

pub fn run(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    let home = dir.join("home.tsv");
    let mut store = Store::open(&dir.join("taste.db"))?;
    let roots = Roots::new(&read_roots(dir));
    let before = dj_block(&home);
    let lists = home_lists(&mut store, &r, &roots, dj_paths(&before))?;
    let mut out = lines(&lists);

    let mut tracks: IndexMap<&str, &Track> = IndexMap::new();
    for t in lists.iter().flat_map(|l| &l.tracks) {
        tracks.insert(&t.id, t);
    }
    let tracks: Vec<&Track> = tracks.into_values().collect();
    let aliases = artist_aliases(&tracks, dir);
    let keys: HashSet<String> = tracks.iter().map(|t| artist_key(t)).collect();
    let mut merges: Vec<(&String, &String)> = aliases.iter().filter(|(k, v)| keys.contains(*k) && k != v).collect();
    merges.sort();
    write_text(&dir.join("artist_merge.tsv"), &merges.iter().map(|(k, v)| format!("{k}\t{v}\n")).collect::<String>())?;

    // the DJ can have written a new set while the lists were built
    let after = dj_block(&home);
    if !dj_paths(&after).is_empty() && after != before {
        let ours = out.first().is_some_and(|l| l.split('\t').take(3).eq(["P", "DJ", "dj"]));
        let end = if ours { (1..out.len()).find(|&i| out[i].starts_with("P\t")).unwrap_or(out.len()) } else { 0 };
        out.splice(0..end, after);
    }
    write_text(&home, &(out.join("\n") + "\n"))?;
    Ok(json!({ "lists": lists.len(), "songs": lists.iter().map(|l| l.tracks.len()).sum::<usize>() }))
}
