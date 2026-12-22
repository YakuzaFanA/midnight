//! engine/taste.py: how much you like each song, and the lists made from that.
//! The library reads (files on disk, music folders, lyrics) stay with the caller for now.
//! Ties go to the first item everywhere, as Python's max, min and sorted do.

use crate::pyrandom::PyRandom;
use chrono::{Local, TimeZone, Timelike};
use indexmap::IndexMap;
use regex::Regex;
use serde::Deserialize;
use std::collections::{HashMap, HashSet};
use std::sync::LazyLock;

const HALF_LIFE_DAYS: f64 = 15.0;
const SHORT_TERM_BOOST: f64 = 0.5;
const PLAY_CAP: f64 = 5.0;
const RATING_WEIGHT: f64 = 4.0;
const LIKE_BONUS: f64 = 0.25;
const STREAM_SECONDS: f64 = 30.0;
const BROWSE_GAP: f64 = 40.0;
const BROWSE_SKIP_FACTOR: f64 = 0.25;
const EARLY_SKIP_SECONDS: f64 = 10.0;
const FINISH_RATIO: f64 = 0.8;
const PARTIAL_WEIGHT: f64 = 0.4;
const SKIP_STREAK_COUNT: usize = 3;
const SKIP_STREAK_DAYS: f64 = 14.0;
const SKIP_STREAK_FACTOR: f64 = 0.2;
const REPLAY_DAYS: f64 = 7.0;
// a skipped song sits out this long, then gets another chance
const SKIP_BENCH_DAYS: f64 = 5.0;
const REPLAY_BONUS: f64 = 0.5;
const CAUGHT_BONUS: f64 = 0.5;
const ARTIST_DEPTH_K: f64 = 12.0;
const ARTIST_DEPTH_WEIGHT: f64 = 0.5;
const LISTEN_DAYS: f64 = 7.0;
const LISTEN_BOOST_MINUTES: f64 = 90.0;
const LISTEN_BOOST_WEIGHT: f64 = 0.3;
const EXPLORE_BONUS: f64 = 0.1;
pub const EXPLORE_RATIO: f64 = 0.2;
const EXPLORE_MAX_PLAYS: usize = 1;
const FAV_RATIO: f64 = 0.4;
const MOOD_MIX_CAP: usize = 2;
const ARTIST_WINDOW: usize = 4;
const ARTIST_CAP_RATIO: f64 = 0.2;
const ARTIST_REPEAT_PENALTY: f64 = 0.2;
const BPM_TRANSITION_SCALE: f64 = 40.0;
const BPM_TRANSITION_WEIGHT: f64 = 0.25;
const GENRE_TRANSITION_WEIGHT: f64 = 0.25;
const COLD_START_PLAYS: usize = 20;
const COLD_START_PRIOR_WEIGHT: f64 = 0.45;
const COLD_START_MIN_NOISE: f64 = 0.02;
const DEFAULT_BPM_CENTER: f64 = 105.0;
const DEFAULT_BPM_SPREAD: f64 = 35.0;
const HOUR_PRIOR_WEIGHT: f64 = 2.0;
const HOUR_NEIGHBOR_WEIGHT: f64 = 0.25;
const HOUR_SKIP_DECAY: f64 = 0.25;
const HOUR_MOOD_WEIGHT: f64 = 0.08;
const NOISE: f64 = 0.15;
const MOOD_THRESHOLD: f64 = 0.6;
const LYRIC_SHARE: f64 = 0.15;
const LYRIC_LINES: usize = 4;
const ENERGY_BPM: f64 = 125.0;

pub struct Mood {
    pub name: &'static str,
    genres: &'static [&'static str],
    exclude: &'static [&'static str],
    bpm: (f64, f64),
}

macro_rules! mood {
    ($name:literal, [$($g:literal),*], [$($x:literal),*], $low:literal, $high:literal) => {
        Mood { name: $name, genres: &[$($g),*], exclude: &[$($x),*], bpm: ($low, $high) }
    };
}

pub const MOOD_COUNT: usize = 13;
pub const MOODS: [Mood; MOOD_COUNT] = [
    mood!(
        "calm",
        [
            "ambient",
            "acoustic",
            "classical",
            "jazz",
            "lofi",
            "lo-fi",
            "chill",
            "folk",
            "piano",
            "instrumental",
            "areas & towns",
            "cutscenes",
            "soundtrack",
            "new age"
        ],
        [],
        40.0,
        100.0
    ),
    mood!(
        "energetic",
        [
            "rock",
            "metal",
            "punk",
            "edm",
            "dance",
            "electronic",
            "house",
            "techno",
            "hip-hop",
            "hip hop",
            "rap",
            "trance",
            "bosses",
            "j-rock",
            "k-pop",
            "anime"
        ],
        ["post-rock", "soft rock"],
        120.0,
        220.0
    ),
    mood!(
        "focus",
        [
            "ambient",
            "instrumental",
            "classical",
            "lofi",
            "lo-fi",
            "electronic",
            "post-rock",
            "areas & towns",
            "dungeons",
            "video game music",
            "soundtrack",
            "jazz fusion"
        ],
        [],
        70.0,
        125.0
    ),
    mood!(
        "late_night",
        [
            "r&b",
            "rnb",
            "soul",
            "synthwave",
            "trip-hop",
            "downtempo",
            "jazz",
            "city pop",
            "jazz fusion",
            "boogie",
            "smooth jazz",
            "neo soul"
        ],
        [],
        60.0,
        110.0
    ),
    mood!(
        "romance",
        [
            "romance",
            "romantic",
            "r&b",
            "rnb",
            "soul",
            "neo-soul",
            "neo soul",
            "bossa nova",
            "bolero",
            "slow jam",
            "quiet storm",
            "smooth jazz",
            "city pop"
        ],
        ["rap", "hip hop", "hip-hop", "funk"],
        55.0,
        105.0
    ),
    mood!(
        "love_songs",
        [
            "love",
            "love song",
            "love songs",
            "ballad",
            "soft rock",
            "r&b",
            "rnb",
            "soul",
            "motown",
            "doo-wop",
            "adult contemporary",
            "acoustic",
            "city pop",
            "j-pop"
        ],
        ["rap", "hip hop", "hip-hop", "funk"],
        60.0,
        115.0
    ),
    mood!(
        "bedroom_pop",
        [
            "bedroom pop",
            "dream pop",
            "indie pop",
            "lo-fi",
            "lofi",
            "chillwave",
            "shoegaze",
            "synth-pop",
            "synth pop",
            "indie",
            "alternative"
        ],
        [],
        70.0,
        120.0
    ),
    mood!("heartbreak", ["heartbreak", "sad", "emo", "blues", "ballad", "slowcore"], [], 50.0, 100.0),
    mood!(
        "chill_pop",
        [
            "chill pop",
            "chill",
            "soft pop",
            "indie pop",
            "synth-pop",
            "synth pop",
            "alt-pop",
            "alt pop",
            "electropop",
            "pop",
            "city pop",
            "j-pop",
            "k-pop",
            "anime",
            "asian music"
        ],
        ["dance pop", "hyperpop", "pop punk", "power pop"],
        75.0,
        118.0
    ),
    mood!(
        "feel_good",
        [
            "feel good",
            "funk",
            "disco",
            "nu-disco",
            "nu disco",
            "motown",
            "reggae",
            "ska",
            "afrobeat",
            "dance pop",
            "indie pop",
            "pop",
            "soul",
            "city pop",
            "boogie",
            "j-pop",
            "k-pop",
            "jazz fusion"
        ],
        [],
        100.0,
        145.0
    ),
    mood!(
        "workout",
        [
            "workout",
            "gym",
            "fitness",
            "edm",
            "dance",
            "electronic",
            "house",
            "techno",
            "trance",
            "trap",
            "dubstep",
            "drum and bass",
            "dnb",
            "hip-hop",
            "hip hop",
            "rap",
            "hard rock",
            "metal",
            "punk",
            "bosses",
            "j-rock",
            "k-pop"
        ],
        ["post-rock", "soft rock"],
        125.0,
        220.0
    ),
    mood!(
        "rainy_day",
        [
            "rainy",
            "rainy day",
            "ambient",
            "acoustic",
            "folk",
            "indie folk",
            "jazz",
            "piano",
            "chamber pop",
            "singer-songwriter",
            "trip-hop",
            "downtempo",
            "slowcore",
            "cutscenes",
            "areas & towns",
            "city pop"
        ],
        [],
        50.0,
        98.0
    ),
    mood!(
        "road_trip",
        [
            "road trip",
            "classic rock",
            "heartland rock",
            "southern rock",
            "folk rock",
            "indie rock",
            "alt-rock",
            "alternative",
            "americana",
            "country rock",
            "pop rock",
            "synthwave",
            "rock",
            "city pop",
            "jazz fusion",
            "boogie",
            "alternative rock",
            "album rock",
            "country"
        ],
        ["post-rock", "death metal", "black metal"],
        95.0,
        148.0
    ),
];

pub fn mood_index(name: &str) -> Option<usize> {
    MOODS.iter().position(|m| m.name == name)
}

fn time_mood_extras(hour: i64) -> [&'static str; 11] {
    match hour.rem_euclid(24) {
        5..=11 => [
            "feel_good",
            "chill_pop",
            "road_trip",
            "rainy_day",
            "bedroom_pop",
            "love_songs",
            "romance",
            "energetic",
            "late_night",
            "heartbreak",
            "workout",
        ],
        12..=17 => [
            "feel_good",
            "road_trip",
            "workout",
            "chill_pop",
            "bedroom_pop",
            "love_songs",
            "rainy_day",
            "romance",
            "calm",
            "late_night",
            "heartbreak",
        ],
        18..=21 => [
            "romance",
            "love_songs",
            "chill_pop",
            "rainy_day",
            "bedroom_pop",
            "heartbreak",
            "feel_good",
            "road_trip",
            "focus",
            "energetic",
            "workout",
        ],
        _ => [
            "romance",
            "bedroom_pop",
            "heartbreak",
            "love_songs",
            "rainy_day",
            "chill_pop",
            "focus",
            "feel_good",
            "road_trip",
            "energetic",
            "workout",
        ],
    }
}

pub fn default_time_moods(hour: i64) -> [&'static str; 2] {
    match hour.rem_euclid(24) {
        5..=11 => ["calm", "focus"],
        12..=17 => ["energetic", "focus"],
        18..=21 => ["calm", "late_night"],
        _ => ["late_night", "calm"],
    }
}

#[derive(Deserialize, Clone, Default)]
pub struct Track {
    pub id: String,
    pub title: Option<String>,
    pub artist: Option<String>,
    pub album: Option<String>,
    pub genre: Option<String>,
    pub bpm: Option<f64>,
    pub rating: Option<f64>,
    pub mood: Option<String>,
    pub feeling: Option<String>,
    pub duration: Option<f64>,
    pub art: Option<String>,
}

impl Track {
    /// The tempo, when known (Python treats None and 0 alike).
    fn tempo(&self) -> Option<f64> {
        self.bpm.filter(|b| *b != 0.0)
    }
    fn text(field: &Option<String>) -> &str {
        field.as_deref().unwrap_or("")
    }
}

#[derive(Deserialize, Clone)]
pub struct Play {
    pub track_id: String,
    pub at: f64,
    pub listened: f64,
    pub duration: f64,
}

pub fn play_weight(listened: f64, duration: f64) -> f64 {
    if duration <= 0.0 {
        0.0
    } else if listened < duration.min(STREAM_SECONDS) {
        if listened < duration.min(EARLY_SKIP_SECONDS) {
            -1.0
        } else {
            -0.5
        }
    } else if listened / duration >= FINISH_RATIO {
        1.0
    } else {
        PARTIAL_WEIGHT
    }
}

pub fn recency_weight(age_days: f64) -> f64 {
    let age = age_days.max(0.0);
    let decay = 0.5_f64.powf(age / HALF_LIFE_DAYS);
    if age <= 1.0 {
        decay * (1.0 + SHORT_TERM_BOOST * (1.0 - age))
    } else {
        decay
    }
}

pub fn local_hour(at: f64) -> i64 {
    Local.timestamp_opt(at.floor() as i64, 0).earliest().map_or(0, |d| d.hour() as i64)
}

fn skip_streak_active(plays: &[&Play], now: f64) -> bool {
    let mut relevant: Vec<&&Play> = plays.iter().filter(|p| p.at <= now).collect();
    if relevant.len() < SKIP_STREAK_COUNT {
        return false;
    }
    relevant.sort_by(|a, b| a.at.total_cmp(&b.at));
    let recent = &relevant[relevant.len() - SKIP_STREAK_COUNT..];
    recent.iter().all(|p| play_weight(p.listened, p.duration) < 0.0)
        && (now - recent[SKIP_STREAK_COUNT - 1].at) / 86400.0 <= SKIP_STREAK_DAYS
}

fn genre_alias(genre: &str) -> &str {
    match genre {
        "électronique" | "electro" => "electronic",
        "alternatif et indé" => "alternative",
        "bandes originales de films" | "films" => "soundtrack",
        "jpop" => "j-pop",
        "kpop" => "k-pop",
        "hip-hop" => "hip hop",
        "rock pop" => "pop rock",
        "r&b/soul" => "r&b",
        other => other,
    }
}

pub fn track_genres(genre: Option<&str>) -> Vec<String> {
    let raw = genre.unwrap_or("").trim().to_lowercase();
    let mut out: Vec<String> = Vec::new();
    for part in raw.split([';', ',', '/']).map(str::trim).filter(|p| !p.is_empty()) {
        let name = genre_alias(part);
        if !out.iter().any(|g| g == name) {
            out.push(name.to_string());
        }
    }
    out
}

/// Whether word is in text with no `edge` character right before or after it.
fn has_word(text: &str, word: &str, edge: fn(char) -> bool) -> bool {
    let mut from = 0;
    while let Some(found) = text[from..].find(word) {
        let start = from + found;
        let end = start + word.len();
        if !text[..start].chars().next_back().is_some_and(edge) && !text[end..].chars().next().is_some_and(edge) {
            return true;
        }
        from = start + text[start..].chars().next().map_or(1, char::len_utf8);
    }
    false
}

fn genre_edge(c: char) -> bool {
    c.is_ascii_lowercase() || c.is_ascii_digit()
}

/// Instrumentals have nothing to be sad or in love with.
pub fn is_instrumental(t: &Track) -> bool {
    genre_matches(t.genre.as_deref(), INSTRUMENTAL_GENRES, &[])
}

fn genre_matches(genre: Option<&str>, wanted: &[&str], exclude: &[&str]) -> bool {
    let genre = track_genres(genre).join("; ");
    !exclude.iter().any(|w| has_word(&genre, w, genre_edge)) && wanted.iter().any(|w| has_word(&genre, w, genre_edge))
}

const HEARTBREAK_CUES: &[&str] = &[
    "broken heart",
    "heartbreak",
    "tears",
    "cry",
    "crying",
    "cried",
    "goodbye",
    "lonely",
    "alone",
    "miss you",
    "missing you",
    "without you",
    "let you go",
    "let me go",
    "walk away",
    "left me",
    "leave me",
    "you left",
    "gone",
    "hurt",
    "hurts",
    "pain",
    "lost you",
    "never again",
    "apart",
    "forget you",
    "move on",
    "moved on",
    "used to love",
    "no longer",
    "over you",
    "get over",
];
const LOVE_CUES: &[&str] = &[
    "love you",
    "i love",
    "in love",
    "my baby",
    "darling",
    "honey",
    "sweetheart",
    "kiss",
    "hold you",
    "hold me",
    "forever",
    "together",
    "my heart",
    "beautiful",
    "you and me",
    "by my side",
    "dance with me",
    "need you",
    "want you",
];
const SOFT_GENRES: &[&str] = &[
    "ambient",
    "acoustic",
    "classical",
    "folk",
    "indie folk",
    "singer-songwriter",
    "ballad",
    "lofi",
    "lo-fi",
    "piano",
    "new age",
    "slowcore",
    "soft rock",
    "bedroom pop",
    "dream pop",
    "smooth jazz",
    "jazz",
    "cutscenes",
    "areas & towns",
    "soundtrack",
    "bossa nova",
];
const INSTRUMENTAL_GENRES: &[&str] = &[
    "instrumental",
    "jazz",
    "jazz fusion",
    "soundtrack",
    "cutscenes",
    "areas & towns",
    "bosses",
    "dungeons",
    "classical",
    "ambient",
    "video game music",
];
const GAME_GENRES: &[&str] = &["areas & towns", "dungeons", "cutscenes", "bosses", "jingles & fanfares"];

static SQUARE_NOTE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\[[^\]]*\]").unwrap());
static BRACKETED: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[(\[][^)\]]*[)\]]").unwrap());
static ALBUM_NOTE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*[(\[][^)\]]*[)\]]").unwrap());
static LETTER: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\p{L}").unwrap());
static ACOUSTIC: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"acoustic|ballad|piano|unplugged").unwrap());
static GAME_FOLDER: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"(?i)ocarina of time|\((?:game )?rips?\)|in-game sequences").unwrap());
static STEM: LazyLock<Regex> = LazyLock::new(|| {
    Regex::new(r"(?i)_model_|_\((?:vocals|instrumental|no vocals)\)\s*$|\((?:drums|bass|other|no vocals)\)\s*$")
        .unwrap()
});
static SEPARATORS: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[-/]+").unwrap());
static NON_WORD: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[^\p{L}\p{N}]+").unwrap());
static ARTIST_SPLIT: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(?i)[;&,]|feat").unwrap());

fn cue_lines(lines: &[&str], cues: &[&str]) -> usize {
    lines.iter().filter(|line| cues.iter().any(|c| has_word(line, c, |ch| ch.is_ascii_lowercase()))).count()
}

pub fn lyric_feeling(text: &str) -> Option<&'static str> {
    let text = SQUARE_NOTE.replace_all(text, "").to_lowercase();
    let breaks = ['\n', '\r', '\x0b', '\x0c', '\x1c', '\x1d', '\x1e', '\u{85}', '\u{2028}', '\u{2029}'];
    let lines: Vec<&str> = text.split(breaks).map(str::trim).filter(|l| !l.is_empty()).collect();
    let (mut letters, mut ascii) = (0usize, 0usize);
    for m in LETTER.find_iter(&text) {
        letters += 1;
        ascii += usize::from(m.as_str().is_ascii());
    }
    if lines.len() < 8 || (ascii as f64) < 0.6 * letters as f64 {
        return None;
    }
    let (sad, love) = (cue_lines(&lines, HEARTBREAK_CUES), cue_lines(&lines, LOVE_CUES));
    let enough = |n: usize| n >= LYRIC_LINES && n as f64 >= LYRIC_SHARE * lines.len() as f64;
    if enough(sad) && sad >= love {
        Some("heartbreak")
    } else if enough(love) && love > sad {
        Some("love")
    } else {
        Some("neutral")
    }
}

fn title_feeling(t: &Track) -> Option<&'static str> {
    if genre_matches(t.genre.as_deref(), INSTRUMENTAL_GENRES, &[]) {
        return None;
    }
    let title = BRACKETED.replace_all(Track::text(&t.title), "").to_lowercase();
    (cue_lines(&[&title], HEARTBREAK_CUES) > 0).then_some("heartbreak")
}

fn split_path(path: &str) -> (&str, &str) {
    match path.rfind(['/', '\\']) {
        Some(i) => (&path[..i], &path[i + 1..]),
        None => ("", path),
    }
}

/// The file name without its extension, and the extension with its dot.
fn split_ext(name: &str) -> (&str, &str) {
    match name.rfind('.') {
        Some(i) if name[..i].chars().any(|c| c != '.') => (&name[..i], &name[i..]),
        _ => (name, ""),
    }
}

pub fn is_game_rip(t: &Track) -> bool {
    genre_matches(t.genre.as_deref(), GAME_GENRES, &[]) || GAME_FOLDER.is_match(split_path(&t.id).0)
}

pub fn is_stem(t: &Track) -> bool {
    STEM.is_match(split_ext(split_path(&t.id).1).0) || STEM.is_match(Track::text(&t.title))
}

pub fn mood_score(t: &Track, mood: usize) -> f64 {
    let profile = &MOODS[mood];
    let name = profile.name;
    let (low, high) = profile.bpm;
    let bpm = t.tempo();
    let genre_text = t.genre.as_deref();
    let feeling = t.feeling.as_deref().filter(|f| !f.is_empty()).or_else(|| {
        if name == "heartbreak" {
            title_feeling(t)
        } else {
            None
        }
    });
    let romantic = name == "love_songs" || name == "romance";
    let lively = name == "energetic" || name == "workout";
    if name == "heartbreak" {
        if let Some(f) = feeling {
            return if f == "heartbreak" { 1.0 } else { 0.0 };
        }
    }
    if romantic && feeling == Some("heartbreak") {
        return 0.0;
    }
    if romantic && feeling != Some("love") && genre_matches(genre_text, INSTRUMENTAL_GENRES, &[]) {
        return 0.0;
    }
    if romantic && feeling == Some("neutral") {
        return 0.0;
    }
    if name == "love_songs" && feeling == Some("love") {
        return if bpm.is_none_or(|b| low <= b && b <= high * 1.15) { 1.0 } else { 0.0 };
    }
    let soft_title = || ACOUSTIC.is_match(&Track::text(&t.title).to_lowercase());
    if lively && soft_title() {
        return 0.0;
    }
    if bpm.is_some_and(|b| !(low <= b && b <= high)) {
        return 0.0;
    }
    let mut genre = if genre_matches(genre_text, profile.genres, profile.exclude) { 0.6 } else { 0.0 };
    if lively
        && genre == 0.0
        && bpm.is_some_and(|b| b >= low.max(ENERGY_BPM))
        && feeling != Some("heartbreak")
        && !genre_matches(genre_text, SOFT_GENRES, &[])
        && !genre_matches(genre_text, profile.exclude, &[])
        && !soft_title()
    {
        genre = if name == "energetic" { 0.6 } else { 0.0 };
    }
    genre + if bpm.is_some() { 0.4 } else { 0.0 }
}

pub fn in_mood(t: &Track, mood: usize) -> bool {
    let stored = Track::text(&t.mood).trim().to_lowercase();
    if stored.is_empty() {
        mood_score(t, mood) >= MOOD_THRESHOLD
    } else {
        stored == MOODS[mood].name
    }
}

pub fn artist_key(t: &Track) -> String {
    let name = Track::text(&t.artist).split(';').next().unwrap_or("");
    let cleaned = BRACKETED.replace_all(name, " ").split_whitespace().collect::<Vec<_>>().join(" ");
    if cleaned.is_empty() {
        name.trim().to_lowercase()
    } else {
        cleaned.to_lowercase()
    }
}

pub fn spread_key(t: &Track) -> String {
    let artist = artist_key(t);
    if !artist.is_empty() {
        return artist;
    }
    let lower = Track::text(&t.album).to_lowercase();
    let album = ALBUM_NOTE.replace_all(&lower, "");
    let album = album.trim_matches([' ', '-']);
    if album.is_empty() {
        String::new()
    } else {
        format!("album:{album}")
    }
}

pub fn normalize_text(text: &str) -> String {
    let lower = text.to_lowercase().replace(['\'', '\u{2019}', '.'], "");
    let spaced = SEPARATORS.replace_all(&lower, " ");
    NON_WORD.replace_all(&spaced, " ").trim().to_string()
}

/// What comes before the first ; & , or "feat" / "feat." followed by a space or the end.
fn first_artist(raw: &str) -> &str {
    for m in ARTIST_SPLIT.find_iter(raw) {
        if m.len() == 1 {
            return &raw[..m.start()];
        }
        let word_before = raw[..m.start()].chars().next_back().is_some_and(|c| c.is_alphanumeric() || c == '_');
        let rest = &raw[m.end()..];
        let rest = rest.strip_prefix('.').unwrap_or(rest);
        if !word_before && rest.chars().next().is_none_or(char::is_whitespace) {
            return &raw[..m.start()];
        }
    }
    raw
}

pub fn song_key(t: &Track) -> Option<(String, String)> {
    let raw_title = Track::text(&t.title).trim();
    if raw_title.is_empty() {
        return None;
    }
    let mut title = normalize_text(&BRACKETED.replace_all(raw_title, " "));
    if title.is_empty() {
        title = normalize_text(raw_title);
    }
    if title.is_empty() {
        return None;
    }
    let raw_artist = Track::text(&t.artist).trim();
    let mut artist = normalize_text(first_artist(raw_artist));
    if artist.is_empty() {
        artist = normalize_text(raw_artist);
    }
    Some((title, artist))
}

pub fn preference(t: &Track, play_counts: &HashMap<String, usize>) -> (i32, f64, usize, i32) {
    let liked = match t.rating {
        Some(r) if r >= 4.0 => 1,
        Some(r) if r < 3.0 => -1,
        _ => 0,
    };
    let rating = t.rating.filter(|r| *r >= 4.0).unwrap_or(0.0);
    let flac = i32::from(split_ext(split_path(&t.id).1).1.to_lowercase() == ".flac");
    (liked, rating, play_counts.get(&t.id).copied().unwrap_or(0), flac)
}

pub fn dedupe_tracks<'a>(tracks: &[&'a Track], play_counts: &HashMap<String, usize>) -> Vec<&'a Track> {
    let mut best: HashMap<(String, String), usize> = HashMap::new();
    let mut out: Vec<&Track> = Vec::new();
    for &t in tracks {
        let Some(key) = song_key(t) else {
            out.push(t);
            continue;
        };
        match best.get(&key) {
            None => {
                best.insert(key, out.len());
                out.push(t);
            }
            Some(&i) => {
                if preference(t, play_counts) > preference(out[i], play_counts) {
                    out[i] = t;
                }
            }
        }
    }
    out
}

fn cold_start_blend(plays: usize) -> f64 {
    if plays >= COLD_START_PLAYS {
        0.0
    } else {
        (1.0 - plays as f64 / COLD_START_PLAYS as f64).max(0.0)
    }
}

fn bpm_prior(bpm: Option<f64>, target: f64) -> f64 {
    match bpm {
        Some(b) if b > 0.0 => {
            let diff = (b - target) / DEFAULT_BPM_SPREAD;
            (-0.5 * diff * diff).exp()
        }
        _ => 0.5,
    }
}

fn overlap_penalty(a: &HashSet<String>, b: &HashSet<String>) -> f64 {
    if a.is_empty() || b.is_empty() {
        return 0.0;
    }
    let both = a.intersection(b).count();
    (1.0 - both as f64 / (a.len() + b.len() - both) as f64) * GENRE_TRANSITION_WEIGHT
}

fn genre_set(t: &Track) -> HashSet<String> {
    track_genres(t.genre.as_deref()).into_iter().collect()
}

fn reserve_slots(target: usize, count: i64, taken: &HashSet<usize>) -> HashSet<usize> {
    let mut slots = HashSet::new();
    if count <= 0 || target == 0 {
        return slots;
    }
    let count = count as usize;
    let step = (target / count).max(2);
    let mut pos = step - 1;
    while slots.len() < count && pos < target {
        if !taken.contains(&pos) {
            slots.insert(pos);
        }
        pos += step;
    }
    for pos in (1..target).rev() {
        if slots.len() >= count {
            break;
        }
        if !taken.contains(&pos) {
            slots.insert(pos);
        }
    }
    slots
}

fn sequence_metrics(order: &[usize], artists: &[String], bpms: &[f64], genres: &[HashSet<String>]) -> (usize, f64) {
    let mut violations = 0;
    for start in 0..order.len() {
        let seg: Vec<&String> = order[start..(start + ARTIST_WINDOW).min(order.len())]
            .iter()
            .map(|&i| &artists[i])
            .filter(|a| !a.is_empty())
            .collect();
        violations += seg.len() - seg.iter().collect::<HashSet<_>>().len();
    }
    let mut cost = 0.0;
    let mut last = if !order.is_empty() && bpms[order[0]] > 0.0 { bpms[order[0]] } else { 0.0 };
    for pair in order.windows(2) {
        let (a, b) = (pair[0], pair[1]);
        let next = bpms[b];
        if last > 0.0 && next > 0.0 {
            cost += (next - last).abs() / BPM_TRANSITION_SCALE * BPM_TRANSITION_WEIGHT;
        } else if last > 0.0 && next <= 0.0 {
            cost += 0.04;
        }
        if next > 0.0 {
            last = next;
        }
        if !genres[a].is_empty() && !genres[b].is_empty() {
            cost += overlap_penalty(&genres[a], &genres[b]);
        }
    }
    (violations, cost)
}

fn smooth_order(picked: Vec<&Track>) -> Vec<&Track> {
    let n = picked.len();
    if n < 3 {
        return picked;
    }
    let artists: Vec<String> = picked.iter().map(|t| spread_key(t)).collect();
    let bpms: Vec<f64> = picked.iter().map(|t| t.tempo().unwrap_or(0.0)).collect();
    let genres: Vec<HashSet<String>> = picked.iter().map(|t| genre_set(t)).collect();
    let mut pg = vec![vec![0.0; n]; n];
    let mut pb = vec![vec![0.0; n]; n];
    for a in 0..n {
        for b in a + 1..n {
            let g = overlap_penalty(&genres[a], &genres[b]);
            pg[a][b] = g;
            pg[b][a] = g;
            if bpms[a] > 0.0 && bpms[b] > 0.0 {
                let c = (bpms[b] - bpms[a]).abs() / BPM_TRANSITION_SCALE * BPM_TRANSITION_WEIGHT;
                pb[a][b] = c;
                pb[b][a] = c;
            }
        }
    }
    let all_have_bpm = bpms.iter().all(|b| *b > 0.0);
    let window_ok = |cand: &[usize], lo: usize, hi: usize, max_viol: usize| -> bool {
        if max_viol != 0 {
            return sequence_metrics(cand, &artists, &bpms, &genres).0 <= max_viol;
        }
        for s in (lo + 1).saturating_sub(ARTIST_WINDOW)..n.min(hi + 1) {
            let mut seen = HashSet::new();
            for &i in &cand[s..(s + ARTIST_WINDOW).min(n)] {
                if !artists[i].is_empty() && !seen.insert(&artists[i]) {
                    return false;
                }
            }
        }
        true
    };

    let mut order: Vec<usize> = (0..n).collect();
    let (mut base_viol, mut base_cost) = sequence_metrics(&order, &artists, &bpms, &genres);

    let mut greedy = vec![0];
    let mut remaining: Vec<usize> = (1..n).collect();
    let mut counts: HashMap<&str, usize> = HashMap::new();
    for &i in &remaining {
        if !artists[i].is_empty() {
            *counts.entry(&artists[i]).or_default() += 1;
        }
    }
    let mut recent: Vec<&str> = vec![&artists[0]];
    let mut last_b: Option<usize> = (bpms[0] > 0.0).then_some(0);
    while !remaining.is_empty() {
        let window: HashSet<&str> = recent[recent.len().saturating_sub(ARTIST_WINDOW - 1)..].iter().copied().collect();
        let mut eligible: Vec<usize> = remaining
            .iter()
            .copied()
            .filter(|&i| artists[i].is_empty() || !window.contains(artists[i].as_str()))
            .collect();
        if eligible.is_empty() {
            eligible = remaining.clone();
        }
        let must: Vec<usize> = eligible
            .iter()
            .copied()
            .filter(|&i| {
                !artists[i].is_empty()
                    && counts.get(artists[i].as_str()).copied().unwrap_or(0) * ARTIST_WINDOW >= remaining.len()
            })
            .collect();
        let pool = if must.is_empty() { eligible } else { must };
        let prev = *greedy.last().unwrap();
        let step = |i: usize| {
            let tempo = match last_b {
                Some(l) if bpms[i] > 0.0 => pb[l][i],
                Some(_) => 0.04,
                None => 0.0,
            };
            tempo + pg[prev][i]
        };
        let mut next = pool[0];
        let mut lowest = step(next);
        for &i in &pool[1..] {
            let value = step(i);
            if value < lowest {
                next = i;
                lowest = value;
            }
        }
        greedy.push(next);
        remaining.retain(|&i| i != next);
        if !artists[next].is_empty() {
            *counts.get_mut(artists[next].as_str()).unwrap() -= 1;
        }
        recent.push(&artists[next]);
        if bpms[next] > 0.0 {
            last_b = Some(next);
        }
    }
    let (g_viol, g_cost) = sequence_metrics(&greedy, &artists, &bpms, &genres);
    if g_viol <= base_viol && g_cost < base_cost - 1e-9 {
        order = greedy;
        base_viol = g_viol;
        base_cost = g_cost;
    }

    for _ in 0..2 {
        let mut improved = false;
        for i in 1..n {
            for j in i + 1..n {
                let mut cand = order.clone();
                cand.swap(i, j);
                if all_have_bpm {
                    let edge = |x: usize, y: usize| pb[x][y] + pg[x][y];
                    let (a0, a1) = (order[i - 1], order[i]);
                    let (b0, b1, b2) = (order[j - 1], order[j], order.get(j + 1).copied());
                    // added in the same order as the Python, so the sums round the same way
                    let (before, after) = if j == i + 1 {
                        (
                            edge(a0, a1) + edge(a1, b1) + b2.map_or(0.0, |x| edge(b1, x)),
                            edge(a0, b1) + edge(b1, a1) + b2.map_or(0.0, |x| edge(a1, x)),
                        )
                    } else {
                        let a2 = order[i + 1];
                        (
                            pb[a0][a1]
                                + pg[a0][a1]
                                + pb[a1][a2]
                                + pg[a1][a2]
                                + pb[b0][b1]
                                + pg[b0][b1]
                                + b2.map_or(0.0, |x| edge(b1, x)),
                            pb[a0][b1]
                                + pg[a0][b1]
                                + pb[b1][a2]
                                + pg[b1][a2]
                                + pb[b0][a1]
                                + pg[b0][a1]
                                + b2.map_or(0.0, |x| edge(a1, x)),
                        )
                    };
                    if after >= before - 1e-9 {
                        continue;
                    }
                    if window_ok(&cand, i, j, base_viol) {
                        order = cand;
                        base_cost += after - before;
                        improved = true;
                    }
                } else {
                    if !window_ok(&cand, i, j, base_viol) {
                        continue;
                    }
                    let cost = sequence_metrics(&cand, &artists, &bpms, &genres).1;
                    if cost < base_cost - 1e-9 {
                        order = cand;
                        base_cost = cost;
                        improved = true;
                    }
                }
            }
        }
        if !improved {
            break;
        }
    }
    order.into_iter().map(|i| picked[i]).collect()
}

#[allow(clippy::too_many_arguments)]
pub fn select_diverse<'a>(
    pool: &[&'a Track],
    used: &HashSet<&str>,
    recent: &[String],
    counts: &HashMap<String, usize>,
    cap: usize,
    last_bpm: Option<f64>,
    scores: &HashMap<&str, f64>,
    allow_overflow: bool,
    last: Option<&Track>,
) -> Option<&'a Track> {
    let unused: Vec<(&Track, String)> =
        pool.iter().filter(|t| !used.contains(t.id.as_str())).map(|&t| (t, spread_key(t))).collect();
    let mut remaining: HashMap<&str, usize> = HashMap::new();
    for (_, a) in &unused {
        if !a.is_empty() {
            *remaining.entry(a).or_default() += 1;
        }
    }
    let count = |a: &str| counts.get(a).copied().unwrap_or(0);
    let cap_modes: &[bool] = if allow_overflow { &[true, false] } else { &[true] };
    for &enforce in cap_modes {
        for gap in [ARTIST_WINDOW, ARTIST_WINDOW - 1, 2, 1, 0] {
            let window: HashSet<&str> = if gap > 0 {
                recent[recent.len().saturating_sub(gap)..].iter().map(String::as_str).collect()
            } else {
                HashSet::new()
            };
            let mut best: Option<(&Track, f64)> = None;
            for (t, artist) in &unused {
                let artist = artist.as_str();
                if !artist.is_empty() && ((enforce && count(artist) >= cap) || window.contains(artist)) {
                    continue;
                }
                let share = if artist.is_empty() {
                    0.0
                } else {
                    let budget = cap.min(count(artist) + remaining[artist]);
                    count(artist) as f64 / budget.max(1) as f64
                };
                let tempo = match (last_bpm, t.bpm) {
                    (Some(a), Some(b)) if a > 0.0 && b > 0.0 => {
                        (b - a).abs() / BPM_TRANSITION_SCALE * BPM_TRANSITION_WEIGHT
                    }
                    _ => 0.0,
                };
                let genre = last.map_or(0.0, |p| overlap_penalty(&genre_set(p), &genre_set(t)));
                let value = scores[t.id.as_str()] - tempo - genre - ARTIST_REPEAT_PENALTY * share;
                if best.is_none_or(|(_, b)| value > b) {
                    best = Some((t, value));
                }
            }
            if let Some((found, _)) = best {
                return pool.iter().copied().find(|t| std::ptr::eq(*t, found));
            }
        }
    }
    None
}

#[derive(Eq, PartialEq, Hash, Clone)]
enum SongId {
    Key(String, String),
    File(String),
}

fn browsing_skips(plays: &[Play], order: &[usize]) -> HashSet<usize> {
    let short = |i: usize| plays[i].listened < STREAM_SECONDS;
    let mut browsing = HashSet::new();
    for pair in order.windows(2) {
        let (a, b) = (pair[0], pair[1]);
        if short(a) && short(b) && plays[b].at - plays[a].at <= BROWSE_GAP {
            browsing.insert(a);
            browsing.insert(b);
        }
    }
    browsing
}

struct Affinities {
    track: HashMap<String, f64>,
    weights: HashMap<String, f64>,
    streaked: HashSet<String>,
    recent: HashMap<String, f64>,
}

fn track_affinities(tracks: &[Track], plays: &[Play], now: f64) -> Affinities {
    let mut order: Vec<usize> = (0..plays.len()).collect();
    order.sort_by(|&a, &b| plays[a].at.total_cmp(&plays[b].at));
    let browsing = browsing_skips(plays, &order);
    // two files of one song share their plays
    let by_id: HashMap<&str, &Track> = tracks.iter().map(|t| (t.id.as_str(), t)).collect();
    let mut groups: HashMap<String, SongId> = HashMap::new();
    let mut song = |id: &str| -> SongId {
        if let Some(found) = groups.get(id) {
            return found.clone();
        }
        let key = by_id
            .get(id)
            .and_then(|t| song_key(t))
            .map_or_else(|| SongId::File(id.to_string()), |(t, a)| SongId::Key(t, a));
        groups.insert(id.to_string(), key.clone());
        key
    };
    let flicked = |k: usize| {
        let i = order[k];
        browsing.contains(&i)
            && [k.checked_sub(1), Some(k + 1)].into_iter().flatten().any(|n| {
                n < order.len()
                    && plays[order[n]].track_id != plays[i].track_id
                    && browsing.contains(&order[n])
                    && (plays[order[n]].at - plays[i].at).abs() <= BROWSE_GAP
            })
    };
    let mut sums: HashMap<SongId, f64> = HashMap::new();
    let mut by_track: HashMap<SongId, Vec<&Play>> = HashMap::new();
    let mut last_full: HashMap<SongId, f64> = HashMap::new();
    let mut last_play: HashMap<SongId, f64> = HashMap::new();
    let mut previous: Option<usize> = None;
    for (k, &i) in order.iter().enumerate() {
        let p = &plays[i];
        let g = song(&p.track_id);
        let base = play_weight(p.listened, p.duration);
        let mut weight = base * recency_weight(((now - p.at) / 86400.0).max(0.0));
        if base == 1.0 {
            if last_full.get(&g).is_some_and(|came| p.at - came <= REPLAY_DAYS * 86400.0) {
                weight *= 1.0 + REPLAY_BONUS;
            }
            last_full.insert(g.clone(), p.at);
        }
        if base > 0.0 && previous.is_some_and(|x| browsing.contains(&x) && p.at - plays[x].at <= BROWSE_GAP) {
            weight *= 1.0 + CAUGHT_BONUS;
        }
        previous = Some(i);
        let latest = last_play.entry(g.clone()).or_insert(0.0);
        *latest = latest.max(p.at);
        let browsed = browsing.contains(&i) && weight < 0.0;
        *sums.entry(g.clone()).or_default() += weight * if browsed { BROWSE_SKIP_FACTOR } else { 1.0 };
        if !(browsed && flicked(k)) {
            by_track.entry(g).or_default().push(p);
        }
    }
    let mut out =
        Affinities { track: HashMap::new(), weights: HashMap::new(), streaked: HashSet::new(), recent: HashMap::new() };
    let mut counted: HashSet<SongId> = HashSet::new();
    for t in tracks {
        let g = song(&t.id);
        let total = sums.get(&g).copied();
        if total.is_none() && t.rating.is_none() {
            continue;
        }
        let since = (now - last_play.get(&g).copied().unwrap_or(now)).max(0.0);
        let ceiling = PLAY_CAP * 0.5_f64.powf(since / 86400.0 / HALF_LIFE_DAYS);
        let play_part = total.unwrap_or(0.0).min(ceiling).max(-PLAY_CAP);
        let raw = play_part + t.rating.map_or(0.0, |r| (r - 3.0) * RATING_WEIGHT);
        let mut aff = (raw / 2.0).tanh();
        let streaked = skip_streak_active(by_track.get(&g).map_or(&[][..], Vec::as_slice), now);
        if aff > 0.0 && streaked {
            aff *= SKIP_STREAK_FACTOR;
        }
        out.track.insert(t.id.clone(), aff);
        out.weights.insert(t.id.clone(), raw.abs().max(1.0));
        if streaked {
            out.streaked.insert(t.id.clone());
        }
        if counted.insert(g) {
            // not clamp(): this way a total that is no number ends up at the cap
            #[allow(clippy::manual_clamp)]
            let capped = total.unwrap_or(0.0).min(PLAY_CAP).max(-PLAY_CAP);
            out.recent.insert(t.id.clone(), capped);
        }
    }
    out
}

fn listening_minutes(tracks: &[Track], plays: &[Play], now: f64) -> HashMap<String, f64> {
    let artists: HashMap<&str, String> =
        tracks.iter().filter(|t| !Track::text(&t.artist).is_empty()).map(|t| (t.id.as_str(), artist_key(t))).collect();
    let mut heard: HashMap<String, f64> = HashMap::new();
    for p in plays {
        if let Some(name) = artists.get(p.track_id.as_str()).filter(|n| !n.is_empty()) {
            if 0.0 <= now - p.at && now - p.at <= LISTEN_DAYS * 86400.0 {
                let seconds = p.listened.max(0.0);
                *heard.entry(name.clone()).or_default() +=
                    if p.duration > 0.0 { seconds.min(p.duration) } else { seconds } / 60.0;
            }
        }
    }
    heard
}

fn group_affinities(tracks: &[Track], a: &Affinities, names: impl Fn(&Track) -> Vec<String>) -> IndexMap<String, f64> {
    let mut sums: IndexMap<String, (f64, f64)> = IndexMap::new();
    for t in tracks {
        let Some(&aff) = a.track.get(&t.id) else { continue };
        let w = a.weights.get(&t.id).copied().unwrap_or(1.0);
        for name in names(t) {
            let entry = sums.entry(name).or_default();
            entry.0 += aff * w;
            entry.1 += w;
        }
    }
    sums.into_iter().filter(|(_, (_, total))| *total > 0.0).map(|(name, (sum, total))| (name, sum / total)).collect()
}

fn artist_affinities(tracks: &[Track], a: &Affinities, heard: &HashMap<String, f64>) -> HashMap<String, f64> {
    let mean =
        group_affinities(tracks, a, |t| if Track::text(&t.artist).is_empty() { vec![] } else { vec![artist_key(t)] });
    let mut depth: HashMap<String, f64> = HashMap::new();
    for t in tracks {
        if let Some(value) = a.recent.get(&t.id).filter(|_| !Track::text(&t.artist).is_empty()) {
            *depth.entry(artist_key(t)).or_default() += value;
        }
    }
    mean.into_iter()
        .map(|(name, mean)| {
            let mut aff = mean;
            if aff > 0.0 {
                aff = (1.0 - 0.6 * ARTIST_DEPTH_WEIGHT) * aff
                    + ARTIST_DEPTH_WEIGHT * (depth.get(&name).copied().unwrap_or(0.0).max(0.0) / ARTIST_DEPTH_K).tanh();
            }
            if let Some(&minutes) = heard.get(&name) {
                if aff > 0.0 && minutes != 0.0 {
                    aff += LISTEN_BOOST_WEIGHT * (minutes / LISTEN_BOOST_MINUTES).tanh() * (1.0 - aff);
                }
            }
            (name, aff)
        })
        .collect()
}

fn hourly_mood_profile(tracks: &[Track], plays: &[Play], now: f64) -> Vec<[f64; MOOD_COUNT]> {
    let by_id: HashMap<&str, &Track> = tracks.iter().map(|t| (t.id.as_str(), t)).collect();
    let mut pos = vec![[0.0; MOOD_COUNT]; 24];
    let mut neg = vec![[0.0; MOOD_COUNT]; 24];
    let mut known: HashMap<&str, Vec<usize>> = HashMap::new();
    for p in plays {
        let Some((&id, t)) = by_id.get_key_value(p.track_id.as_str()) else { continue };
        let w = play_weight(p.listened, p.duration);
        if w == 0.0 {
            continue;
        }
        let rec = recency_weight(((now - p.at) / 86400.0).max(0.0));
        let hour = local_hour(p.at);
        let moods = known.entry(id).or_insert_with(|| (0..MOOD_COUNT).filter(|&m| in_mood(t, m)).collect());
        for (delta, near) in [(0, 1.0), (-1, HOUR_NEIGHBOR_WEIGHT), (1, HOUR_NEIGHBOR_WEIGHT)] {
            let h = (hour + delta).rem_euclid(24) as usize;
            for &m in moods.iter() {
                if w > 0.0 {
                    pos[h][m] += w * rec * near;
                } else {
                    neg[h][m] += -w * rec * near;
                }
            }
        }
    }
    (0..24)
        .map(|h| {
            let [d1, d2] = default_time_moods(h as i64);
            let mut raw = [0.0; MOOD_COUNT];
            let extras = time_mood_extras(h as i64);
            for (i, mood) in extras.iter().enumerate() {
                raw[mood_index(mood).unwrap()] =
                    HOUR_PRIOR_WEIGHT * 0.45 * (extras.len() - 1 - i) as f64 / (extras.len() - 1) as f64;
            }
            raw[mood_index(d1).unwrap()] = HOUR_PRIOR_WEIGHT;
            raw[mood_index(d2).unwrap()] = HOUR_PRIOR_WEIGHT * 0.6;
            for m in 0..MOOD_COUNT {
                raw[m] = (raw[m] + pos[h][m] - HOUR_SKIP_DECAY * neg[h][m]).max(0.0);
            }
            let peak = raw.iter().copied().fold(0.0_f64, f64::max);
            let peak = if peak == 0.0 { 1.0 } else { peak };
            raw.map(|v| v / peak)
        })
        .collect()
}

/// Python 3.12's sum() of floats keeps the lost low bits (Neumaier); plain addition would differ in the last digit.
pub fn python_sum(values: impl Iterator<Item = f64>) -> f64 {
    let (mut total, mut lost) = (0.0_f64, 0.0_f64);
    for x in values {
        let next = total + x;
        lost += if total.abs() >= x.abs() { (total - next) + x } else { (x - next) + total };
        total = next;
    }
    total + lost
}

/// Songs skipped in the last SKIP_BENCH_DAYS, with every copy of each.
fn benched_ids(tracks: &[Track], plays: &[Play], now: f64) -> HashSet<String> {
    let lately: HashSet<&str> = plays
        .iter()
        .filter(|p| now - p.at < SKIP_BENCH_DAYS * 86400.0 && play_weight(p.listened, p.duration) < 0.0)
        .map(|p| p.track_id.as_str())
        .collect();
    let songs: HashSet<(String, String)> =
        tracks.iter().filter(|t| lately.contains(t.id.as_str())).filter_map(song_key).collect();
    tracks
        .iter()
        .filter(|t| lately.contains(t.id.as_str()) || song_key(t).is_some_and(|k| songs.contains(&k)))
        .map(|t| t.id.clone())
        .collect()
}

#[derive(Default)]
pub struct PickOptions {
    pub hour: Option<i64>,
    pub reserve_explore: bool,
    pub strict_cap: bool,
    pub artist_cap: Option<usize>,
    pub reserve_favs: bool,
    pub extra: HashMap<String, f64>,
    pub smooth: bool,
    pub explore_ratio: f64,
    /// a Daily Mix: skipped songs sit out only for a while, and a skipped artist or genre only lowers the score
    pub daily: bool,
}

pub struct Taste {
    pub tracks: Vec<Track>,
    benched: HashSet<String>,
    pub plays: usize,
    pub track: HashMap<String, f64>,
    pub artist: HashMap<String, f64>,
    pub genre: HashMap<String, f64>,
    /// genres in the order Python's dict holds them
    pub genre_order: Vec<String>,
    pub play_list: Vec<Play>,
    pub streaked: HashSet<String>,
    pub play_counts: HashMap<String, usize>,
    pub hour_moods: Vec<[f64; MOOD_COUNT]>,
    pub genre_priors: HashMap<String, f64>,
    pub preferred_bpm: Option<f64>,
    pub hour_bpm: [Option<f64>; 24],
}

impl Taste {
    pub fn new(mut tracks: Vec<Track>, plays: Vec<Play>, now: f64) -> Taste {
        tracks.retain(|t| !is_game_rip(t) && !is_stem(t));
        let a = track_affinities(&tracks, &plays, now);
        let artist = artist_affinities(&tracks, &a, &listening_minutes(&tracks, &plays, now));
        let grouped = group_affinities(&tracks, &a, |t| track_genres(t.genre.as_deref()));
        let genre_order: Vec<String> = grouped.keys().cloned().collect();
        let genre = grouped.into_iter().collect();
        let mut play_counts: HashMap<String, usize> = HashMap::new();
        for p in &plays {
            *play_counts.entry(p.track_id.clone()).or_default() += 1;
        }
        let hour_moods = hourly_mood_profile(&tracks, &plays, now);
        let (genre_priors, preferred_bpm, hour_bpm) = build_priors(&tracks, &plays, now);
        let benched = benched_ids(&tracks, &plays, now);
        Taste {
            tracks,
            benched,
            plays: plays.len(),
            play_list: plays,
            track: a.track,
            artist,
            genre,
            genre_order,
            streaked: a.streaked,
            play_counts,
            hour_moods,
            genre_priors,
            preferred_bpm,
            hour_bpm,
        }
    }

    pub fn affinity(&self, id: &str) -> f64 {
        self.track.get(id).copied().unwrap_or(0.0)
    }
    fn artist_affinity(&self, t: &Track) -> f64 {
        self.artist.get(&artist_key(t)).copied().unwrap_or(0.0)
    }
    pub fn genre_of(&self, g: &str) -> f64 {
        self.genre.get(g).copied().unwrap_or(0.0)
    }
    fn genre_affinity(&self, t: &Track) -> f64 {
        let genres = track_genres(t.genre.as_deref());
        if genres.is_empty() {
            0.0
        } else {
            python_sum(genres.iter().map(|g| self.genre_of(g))) / genres.len() as f64
        }
    }
    /// What keeps a song out of a Daily Mix: rated low, or skipped lately. After SKIP_BENCH_DAYS a skipped song is
    /// back there, only scoring lower.
    pub fn sits_out(&self, t: &Track) -> bool {
        (self.benched.contains(&t.id) && self.affinity(&t.id) < 0.0) || t.rating.is_some_and(|r| r < 3.0)
    }
    pub fn disliked(&self, t: &Track) -> bool {
        self.affinity(&t.id) < 0.0 || t.rating.is_some_and(|r| r < 3.0)
    }
    pub fn group_disliked(&self, t: &Track) -> bool {
        self.artist_affinity(t) < 0.0 || track_genres(t.genre.as_deref()).iter().any(|g| self.genre_of(g) < 0.0)
    }
    pub fn explore_candidate(&self, t: &Track, max_plays: usize) -> bool {
        self.play_counts.get(&t.id).copied().unwrap_or(0) <= max_plays
            && !self.disliked(t)
            && !self.group_disliked(t)
            && (self.artist_affinity(t) > 0.0
                || track_genres(t.genre.as_deref()).iter().any(|g| self.genre_of(g) > 0.0))
    }
    pub fn discoverable(&self, t: &Track) -> bool {
        !self.track.contains_key(&t.id) && self.explore_candidate(t, 0)
    }
    fn fav_candidate(&self, t: &Track) -> bool {
        !self.disliked(t)
            && self.affinity(&t.id) > 0.0
            && (t.rating.unwrap_or(0.0) >= 4.0 || self.play_counts.get(&t.id).copied().unwrap_or(0) >= 2)
    }

    pub fn moods_for_hour(&self, hour: i64) -> Vec<usize> {
        let profile = &self.hour_moods[hour.rem_euclid(24) as usize];
        let defaults = default_time_moods(hour);
        let rank = |m: usize| defaults.iter().position(|d| *d == MOODS[m].name).unwrap_or(MOOD_COUNT);
        let mut order: Vec<usize> = (0..MOOD_COUNT).collect();
        order.sort_by(|&a, &b| profile[b].total_cmp(&profile[a]).then(rank(a).cmp(&rank(b))));
        order
    }

    fn cold_start_prior(&self, t: &Track, hour: Option<i64>) -> f64 {
        let genre_prior = track_genres(t.genre.as_deref())
            .iter()
            .map(|g| self.genre_of(g).max(0.5 * self.genre_priors.get(g).copied().unwrap_or(0.0)))
            .reduce(f64::max)
            .unwrap_or(0.0);
        let mut target =
            hour.and_then(|h| self.hour_bpm[h.rem_euclid(24) as usize]).filter(|b| *b != 0.0).or(self.preferred_bpm);
        if target.is_none() {
            if let Some(h) = hour {
                let (low, high) = MOODS[self.moods_for_hour(h)[0]].bpm;
                target = Some((low + high) / 2.0);
            }
        }
        0.5 * genre_prior + 0.5 * bpm_prior(t.bpm, target.filter(|b| *b != 0.0).unwrap_or(DEFAULT_BPM_CENTER))
    }

    pub fn noise_level(&self) -> f64 {
        NOISE * (COLD_START_MIN_NOISE / NOISE).max(1.0 - cold_start_blend(self.plays))
    }

    pub fn score(&self, t: &Track, hour: Option<i64>) -> f64 {
        let aff = self.affinity(&t.id);
        let mut total = 0.6 * aff + 0.25 * self.artist_affinity(t) + 0.15 * self.genre_affinity(t);
        if !self.track.contains_key(&t.id) {
            total += EXPLORE_BONUS;
        }
        if t.rating.unwrap_or(0.0) >= 5.0 && aff > 0.0 && !self.streaked.contains(&t.id) {
            total += LIKE_BONUS;
        }
        if let Some(h) = hour {
            if !self.disliked(t) {
                let profile = &self.hour_moods[h.rem_euclid(24) as usize];
                let weight =
                    (0..MOOD_COUNT).filter(|&m| in_mood(t, m)).map(|m| profile[m]).reduce(f64::max).unwrap_or(0.0);
                total += HOUR_MOOD_WEIGHT * weight;
            }
        }
        let blend = cold_start_blend(self.plays);
        if blend > 0.0 && !self.disliked(t) && !self.group_disliked(t) {
            total += blend * COLD_START_PRIOR_WEIGHT * self.cold_start_prior(t, hour);
        }
        total
    }

    pub fn generate<'a>(
        &'a self,
        mood: usize,
        size: usize,
        rng: &mut PyRandom,
        hour: Option<i64>,
        skip: Option<&dyn Fn(&Track) -> bool>,
    ) -> Vec<&'a Track> {
        let matching: Vec<&Track> =
            self.tracks.iter().filter(|t| in_mood(t, mood) && !skip.is_some_and(|f| f(t))).collect();
        let pool = dedupe_tracks(&matching, &self.play_counts);
        let mut weights: Vec<(String, f64)> = Vec::new(); // kept in first-seen order for ties
        for t in &pool {
            for g in track_genres(t.genre.as_deref()) {
                let add = (1.0 + self.genre_of(&g)).max(0.1);
                match weights.iter_mut().find(|(name, _)| *name == g) {
                    Some(entry) => entry.1 += add,
                    None => weights.push((g, add)),
                }
            }
        }
        weights.sort_by(|a, b| b.1.total_cmp(&a.1));
        let top: HashMap<&str, f64> = weights.iter().map(|w| w.0.as_str()).zip([0.15, 0.10, 0.06, 0.03]).collect();
        let (low, high) = MOODS[mood].bpm;
        let mut extra = HashMap::new();
        for t in &pool {
            let mut bonus = track_genres(t.genre.as_deref())
                .iter()
                .map(|g| top.get(g.as_str()).copied().unwrap_or(0.0))
                .reduce(f64::max)
                .unwrap_or(0.0);
            if t.tempo().is_some_and(|b| low <= b && b <= high) {
                bonus += 0.08;
            }
            if bonus != 0.0 {
                extra.insert(t.id.clone(), bonus);
            }
        }
        self.pick(
            &pool,
            size,
            rng,
            &PickOptions {
                hour,
                reserve_explore: true,
                strict_cap: true,
                artist_cap: Some(MOOD_MIX_CAP),
                reserve_favs: true,
                extra,
                smooth: true,
                explore_ratio: EXPLORE_RATIO,
                daily: false,
            },
        )
    }

    pub fn pick<'a>(
        &self,
        candidates: &[&'a Track],
        size: usize,
        rng: &mut PyRandom,
        o: &PickOptions,
    ) -> Vec<&'a Track> {
        let candidates = dedupe_tracks(candidates, &self.play_counts);
        let target = size.min(candidates.len());
        if target == 0 {
            return Vec::new();
        }
        let sigma = self.noise_level();
        let scores: HashMap<&str, f64> = candidates
            .iter()
            .map(|t| {
                let noise = rng.gauss(0.0, sigma);
                (t.id.as_str(), self.score(t, o.hour) + o.extra.get(&t.id).copied().unwrap_or(0.0) + noise)
            })
            .collect();
        let keep =
            |f: &dyn Fn(&Track) -> bool| -> Vec<&'a Track> { candidates.iter().copied().filter(|t| f(t)).collect() };
        let explore =
            if o.reserve_explore { keep(&|t| self.explore_candidate(t, EXPLORE_MAX_PLAYS)) } else { Vec::new() };
        let explore_ids: HashSet<&str> = explore.iter().map(|t| t.id.as_str()).collect();
        let explore_target =
            if explore.is_empty() { 0 } else { (target as f64 * o.explore_ratio).round_ties_even() as i64 };
        let explore_slots = reserve_slots(target, explore_target, &HashSet::new());

        let fav_share = (target as f64 * FAV_RATIO).round_ties_even() as usize;
        let mut favs = if o.reserve_favs {
            keep(&|t| self.fav_candidate(t) && !explore_ids.contains(t.id.as_str()))
        } else {
            Vec::new()
        };
        if o.reserve_favs && favs.len() < fav_share {
            let seen: HashSet<&str> = favs.iter().map(|t| t.id.as_str()).collect();
            favs.extend(keep(&|t| {
                !seen.contains(t.id.as_str())
                    && !explore_ids.contains(t.id.as_str())
                    && !self.disliked(t)
                    && self.affinity(&t.id) > 0.0
            }));
        }
        let fav_ids: HashSet<&str> = favs.iter().map(|t| t.id.as_str()).collect();
        let fav_target =
            if favs.is_empty() { 0 } else { (target as i64 - explore_slots.len() as i64).min(fav_share as i64) };
        let fav_slots = reserve_slots(target, fav_target, &explore_slots);

        let out = |t: &Track| if o.daily { self.sits_out(t) } else { self.disliked(t) };
        let core = keep(&|t| !out(t) && (o.daily || !self.group_disliked(t)));
        let neutral = keep(&|t| !out(t));
        let last_resort = keep(&|t| out(t));

        let cap = match o.artist_cap {
            Some(c) => c.max(1),
            None => (if o.strict_cap { 2 } else { 1 }).max((target as f64 * ARTIST_CAP_RATIO) as usize),
        };
        let (mut picked, mut disliked_picked): (Vec<&Track>, Vec<&Track>) = (Vec::new(), Vec::new());
        let mut used: HashSet<&str> = HashSet::new();
        let mut recent: Vec<String> = Vec::new();
        let mut counts: HashMap<String, usize> = HashMap::new();
        let (mut last_bpm, mut last, mut explored, mut faved) = (None, None::<&Track>, 0i64, 0i64);
        let overflow: &[bool] = if o.strict_cap { &[false] } else { &[false, true] };

        for step in 0..target {
            let pools: Vec<&Vec<&Track>> = if explore_slots.contains(&step) && explored < explore_target {
                vec![&explore, &core, &neutral, &last_resort]
            } else if fav_slots.contains(&step) && faved < fav_target {
                vec![&favs, &core, &neutral, &last_resort]
            } else {
                vec![&core, &neutral, &last_resort]
            };
            let chosen = overflow.iter().find_map(|&allow| {
                pools
                    .iter()
                    .find_map(|pool| select_diverse(pool, &used, &recent, &counts, cap, last_bpm, &scores, allow, last))
            });
            let Some(chosen) = chosen else { break };
            if self.disliked(chosen) {
                disliked_picked.push(chosen);
            } else {
                picked.push(chosen);
            }
            used.insert(&chosen.id);
            let artist = spread_key(chosen);
            if !artist.is_empty() {
                *counts.entry(artist.clone()).or_default() += 1;
            }
            recent.push(artist);
            if chosen.bpm.is_some_and(|b| b > 0.0) {
                last_bpm = chosen.bpm;
            }
            last = Some(chosen);
            explored += i64::from(explore_ids.contains(chosen.id.as_str()));
            faved += i64::from(fav_ids.contains(chosen.id.as_str()));
        }
        if o.smooth && picked.len() >= 3 {
            picked = smooth_order(picked);
        }
        picked.extend(disliked_picked);
        picked
    }
}

fn build_priors(tracks: &[Track], plays: &[Play], now: f64) -> (HashMap<String, f64>, Option<f64>, [Option<f64>; 24]) {
    let by_id: HashMap<&str, &Track> = tracks.iter().map(|t| (t.id.as_str(), t)).collect();
    let mut counts: HashMap<String, usize> = HashMap::new();
    for t in tracks {
        for g in track_genres(t.genre.as_deref()) {
            *counts.entry(g).or_default() += 1;
        }
    }
    let most = counts.values().copied().max().unwrap_or(1);
    let genre_priors = counts.into_iter().map(|(g, c)| (g, (c as f64).ln_1p() / (most as f64).ln_1p())).collect();

    let (mut sum, mut weight) = (0.0, 0.0);
    let (mut hour_sum, mut hour_weight) = ([0.0; 24], [0.0; 24]);
    for p in plays {
        let Some(t) = by_id.get(p.track_id.as_str()) else { continue };
        let Some(bpm) = t.bpm.filter(|b| *b > 0.0) else { continue };
        let w = play_weight(p.listened, p.duration);
        if w <= 0.0 {
            continue;
        }
        let rec = recency_weight(((now - p.at) / 86400.0).max(0.0));
        sum += bpm * w * rec;
        weight += w * rec;
        let hour = local_hour(p.at);
        for (delta, near) in [(0, 1.0), (-1, HOUR_NEIGHBOR_WEIGHT), (1, HOUR_NEIGHBOR_WEIGHT)] {
            let h = (hour + delta).rem_euclid(24) as usize;
            hour_sum[h] += bpm * w * rec * near;
            hour_weight[h] += w * rec * near;
        }
    }
    for t in tracks {
        if let Some(bpm) = t.bpm.filter(|b| *b > 0.0) {
            if t.rating.unwrap_or(0.0) >= 5.0 {
                sum += bpm * 2.0;
                weight += 2.0;
            }
        }
    }
    let preferred = (weight > 0.0).then(|| sum / weight);
    let hours = std::array::from_fn(|h| (hour_weight[h] > 0.0).then(|| hour_sum[h] / hour_weight[h]));
    (genre_priors, preferred, hours)
}
