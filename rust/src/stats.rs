//! engine/stats.py: listening stats for a period, and the yearly wrapped.

use crate::export::artist_aliases;
use crate::library::{Result, Store};
use crate::taste::{artist_key, preference, song_key, track_genres, Play, Track};
use chrono::{Datelike, Local, NaiveDate, TimeZone, Timelike};
use indexmap::IndexMap;
use serde::Deserialize;
use serde_json::{json, Value};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

const WEEKDAYS: [&str; 7] = ["Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"];
const MONTHS: [&str; 12] = [
    "January",
    "February",
    "March",
    "April",
    "May",
    "June",
    "July",
    "August",
    "September",
    "October",
    "November",
    "December",
];

/// (seconds heard, whether it was stopped before 30 seconds or the song's end)
fn heard(play: &Play, track: Option<&Track>) -> (f64, bool) {
    let listened = play.listened.max(0.0);
    let mut duration = play.duration;
    if duration <= 0.0 {
        duration = track.and_then(|t| t.duration).unwrap_or(duration);
    }
    if duration > 0.0 {
        (listened.min(duration), listened < 30.0_f64.min(duration))
    } else {
        (listened, listened < 30.0)
    }
}

/// round(seconds / 60, 1)
fn minutes(seconds: f64) -> f64 {
    format!("{:.1}", seconds / 60.0).parse().unwrap_or(0.0)
}

fn longest_streak(days: &HashSet<i32>) -> u32 {
    let mut ordered: Vec<i32> = days.iter().copied().collect();
    ordered.sort_unstable();
    let (mut best, mut current) = (u32::from(!ordered.is_empty()), 1);
    for pair in ordered.windows(2) {
        current = if pair[1] - pair[0] == 1 { current + 1 } else { 1 };
        best = best.max(current);
    }
    best
}

#[derive(Default)]
struct Tally<'a> {
    count: u64,
    seconds: f64,
    /// the files of this song, in the order first played
    tracks: IndexMap<&'a str, &'a Track>,
}

fn title(t: &Track) -> &str {
    t.title.as_deref().unwrap_or("")
}

fn pick_track<'a>(tracks: &IndexMap<&str, &'a Track>, plays: &HashMap<String, usize>) -> &'a Track {
    let key = |t: &&'a Track| (preference(t, plays), -(title(t).chars().count() as i64), t.id.clone());
    let mut all = tracks.values();
    let mut best = *all.next().expect("a counted song has a file");
    for t in all {
        if key(t).partial_cmp(&key(&best)).is_some_and(std::cmp::Ordering::is_gt) {
            best = t;
        }
    }
    best
}

fn pick_artist_name(names: Option<&IndexMap<String, u64>>, fallback: &str) -> String {
    names
        .and_then(|names| {
            names
                .iter()
                .max_by_key(|(n, count)| {
                    (
                        !n.contains(['(', '[']),
                        **count,
                        n.chars().any(char::is_uppercase),
                        -(n.chars().count() as i64),
                        (*n).clone(),
                    )
                })
                .map(|(n, _)| n.clone())
        })
        .unwrap_or_else(|| fallback.to_string())
}

/// The first of the keys with the most seconds, then plays.
fn busiest<K: Ord + Copy>(map: &HashMap<K, (f64, u64)>) -> Option<K> {
    map.iter().min_by(|a, b| b.1 .0.total_cmp(&a.1 .0).then(b.1 .1.cmp(&a.1 .1)).then(a.0.cmp(b.0))).map(|(k, _)| *k)
}

fn ranked(map: &IndexMap<String, (f64, u64)>) -> Vec<(&String, f64, u64)> {
    let mut out: Vec<(&String, f64, u64)> = map.iter().map(|(k, (s, c))| (k, *s, *c)).collect();
    out.sort_by(|a, b| b.2.cmp(&a.2).then(b.1.total_cmp(&a.1)).then(a.0.cmp(b.0)));
    out
}

type Times = HashMap<u32, (f64, u64)>;

fn analyze(tracks: &[Track], plays: &[&Play], folder: Option<&Path>) -> Value {
    let by_id: HashMap<&str, &Track> = tracks.iter().map(|t| (t.id.as_str(), t)).collect();
    let unknown: HashMap<&str, Track> = plays
        .iter()
        .filter(|p| !by_id.contains_key(p.track_id.as_str()))
        .map(|p| (p.track_id.as_str(), Track { id: p.track_id.clone(), ..Track::default() }))
        .collect();
    let (mut total, mut count, mut skips) = (0.0, 0u64, 0u64);
    let mut songs: IndexMap<String, Tally> = IndexMap::new();
    let mut skipped: IndexMap<String, Tally> = IndexMap::new();
    let (mut song_files, mut skip_files): (HashMap<String, usize>, HashMap<String, usize>) =
        (HashMap::new(), HashMap::new());
    let mut artists: IndexMap<String, (f64, u64)> = IndexMap::new();
    let mut artist_names: HashMap<String, IndexMap<String, u64>> = HashMap::new();
    let mut genres: IndexMap<String, (f64, u64)> = IndexMap::new();
    // minutes and plays by hour, weekday and month
    let mut hours: Times = HashMap::new();
    let mut weekdays: Times = HashMap::new();
    let mut months: Times = HashMap::new();
    let mut days: HashSet<i32> = HashSet::new();

    let all: Vec<&Track> = tracks.iter().collect();
    let aliases = folder.map_or_else(HashMap::new, |f| artist_aliases(&all, f));
    for p in plays {
        let id = p.track_id.as_str();
        let known = by_id.get(id).copied();
        let track = known.unwrap_or_else(|| &unknown[id]);
        let (seconds, skip) = heard(p, known);
        // a NUL keeps a song's name apart from a file path
        let key = song_key(track).map_or_else(|| id.to_string(), |(a, b)| format!("\0{a}\0{b}"));
        if skip {
            skips += 1;
            let tally = skipped.entry(key).or_default();
            tally.count += 1;
            tally.tracks.insert(&track.id, track);
            *skip_files.entry(id.to_string()).or_default() += 1;
            continue;
        }
        total += seconds;
        count += 1;
        let tally = songs.entry(key).or_default();
        tally.count += 1;
        tally.seconds += seconds;
        tally.tracks.insert(&track.id, track);
        *song_files.entry(id.to_string()).or_default() += 1;

        let mut artist = artist_key(track);
        if let Some(other) = aliases.get(&artist) {
            artist = other.clone();
        }
        if !artist.is_empty() {
            let entry = artists.entry(artist.clone()).or_default();
            entry.0 += seconds;
            entry.1 += 1;
            let primary = track.artist.as_deref().unwrap_or("").split(';').next().unwrap_or("").trim();
            if !primary.is_empty() {
                *artist_names.entry(artist).or_default().entry(primary.to_string()).or_default() += 1;
            }
        }
        for genre in track_genres(track.genre.as_deref()) {
            let entry = genres.entry(genre).or_default();
            entry.0 += seconds;
            entry.1 += 1;
        }
        let Some(when) = Local.timestamp_opt(p.at.floor() as i64, 0).earliest() else { continue };
        for (map, key) in [
            (&mut hours, when.hour()),
            (&mut weekdays, when.weekday().num_days_from_monday()),
            (&mut months, when.month()),
        ] {
            let entry = map.entry(key).or_default();
            entry.0 += seconds;
            entry.1 += 1;
        }
        days.insert(when.date_naive().num_days_from_ce());
    }

    let top_artists: Vec<Value> = ranked(&artists).into_iter().take(10).map(|(k, seconds, plays)| {
        json!({ "artist": pick_artist_name(artist_names.get(k), k), "minutes": minutes(seconds), "plays": plays })
    }).collect();
    let top_genres: Vec<Value> = ranked(&genres)
        .into_iter()
        .take(5)
        .map(|(g, seconds, plays)| json!({ "genre": g, "minutes": minutes(seconds), "plays": plays }))
        .collect();

    let entries = |map: &IndexMap<String, Tally>,
                   files: &HashMap<String, usize>,
                   with_time: bool,
                   limit: usize|
     -> Vec<Value> {
        let mut rows: Vec<(u64, f64, String, &Track)> = map
            .values()
            .map(|tally| {
                let rep = pick_track(&tally.tracks, files);
                (tally.count, if with_time { tally.seconds } else { 0.0 }, title(rep).to_lowercase(), rep)
            })
            .collect();
        rows.sort_by(|a, b| {
            b.0.cmp(&a.0).then(b.1.total_cmp(&a.1)).then_with(|| (&a.2, &a.3.id).cmp(&(&b.2, &b.3.id)))
        });
        rows.into_iter().take(limit).map(|(count, seconds, _, rep)| {
            let artist = rep.artist.as_deref().unwrap_or("").trim();
            if with_time {
                json!({ "track_id": rep.id, "title": title(rep).trim(), "artist": artist, "plays": count, "minutes": minutes(seconds) })
            } else {
                json!({ "track_id": rep.id, "title": title(rep).trim(), "artist": artist, "skips": count })
            }
        }).collect()
    };

    json!({
        "total_minutes": minutes(total), "plays": count, "skips": skips, "distinct_songs": songs.len(),
        "top_artists": top_artists, "top_songs": entries(&songs, &song_files, true, 10), "top_genres": top_genres,
        "busiest_hour": busiest(&hours),
        "busiest_weekday": busiest(&weekdays).map(|d| WEEKDAYS[d as usize]),
        "longest_streak_days": longest_streak(&days),
        "most_skipped": entries(&skipped, &skip_files, false, 5),
        "_listening_days": days.len(),
        "_busiest_month": busiest(&months).map(|m| MONTHS[m as usize - 1]),
    })
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    /// week, month, year or all; ignored with wrapped
    period: Option<String>,
    wrapped: Option<i32>,
    now: Option<f64>,
    #[serde(default)]
    include_all_plays: bool,
}

fn new_year(year: i32) -> f64 {
    NaiveDate::from_ymd_opt(year, 1, 1)
        .and_then(|d| d.and_hms_opt(0, 0, 0))
        .and_then(|d| Local.from_local_datetime(&d).earliest())
        .map_or(0.0, |d| d.timestamp() as f64)
}

pub fn run(r: Request) -> Result<Value> {
    let db = r.data_dir.join("taste.db");
    let real = db.is_file();
    let store = Store::open(if real { &db } else { Path::new(":memory:") })?;
    let folder = real.then_some(r.data_dir.as_path());
    let (tracks, plays) = (store.tracks()?, store.plays()?);

    if let Some(year) = r.wrapped {
        if !(1970..=2999).contains(&year) {
            return Err(format!("invalid year: {year}"));
        }
        let (start, end) = (new_year(year), new_year(year + 1));
        let inside: Vec<&Play> = plays.iter().filter(|p| p.at >= start && p.at < end).collect();
        let data = analyze(&tracks, &inside, folder);
        return Ok(json!({
            "year": year, "total_minutes": data["total_minutes"], "plays": data["plays"],
            "distinct_songs": data["distinct_songs"], "listening_days": data["_listening_days"],
            "top_song": data["top_songs"][0], "top_artist": data["top_artists"][0], "top_genre": data["top_genres"][0],
            "longest_streak_days": data["longest_streak_days"], "busiest_hour": data["busiest_hour"],
            "busiest_weekday": data["busiest_weekday"], "busiest_month": data["_busiest_month"],
        }));
    }

    let period = r.period.as_deref().unwrap_or("week");
    let days = match period {
        "week" => Some(7.0),
        "month" => Some(30.0),
        "year" => Some(365.0),
        "all" => None,
        other => return Err(format!("unknown period: '{other}'")),
    };
    let (start, end) = match days {
        Some(days) => {
            let end =
                r.now.unwrap_or_else(|| SystemTime::now().duration_since(UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64()));
            (Some(end - days * 86400.0), Some(end))
        }
        None => (None, r.now),
    };
    let inside: Vec<&Play> =
        plays.iter().filter(|p| start.is_none_or(|s| p.at >= s) && end.is_none_or(|e| p.at <= e)).collect();
    let mut out = analyze(&tracks, &inside, folder);
    if let Some(map) = out.as_object_mut() {
        map.retain(|k, _| !k.starts_with('_'));
        map.insert("period".to_string(), json!(period));
    }
    if r.include_all_plays {
        out["all_plays"] = if start.is_none() && end.is_none() {
            out["plays"].clone()
        } else {
            let by_id: HashMap<&str, &Track> = tracks.iter().map(|t| (t.id.as_str(), t)).collect();
            json!(plays.iter().filter(|p| !heard(p, by_id.get(p.track_id.as_str()).copied()).1).count())
        };
    }
    Ok(out)
}
