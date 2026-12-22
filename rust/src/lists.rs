//! engine/autolists.py (the day's Daily, mood, repeat and Discover lists) and djset.py (the DJ set).
//! The maps that keep insertion order are there because Python's dicts and Counters break ties by it.

use crate::library::{load_taste, Playlist, Result, Roots, Store};
use crate::pyrandom::PyRandom;
use crate::taste::{
    self, artist_key, dedupe_tracks, in_mood, play_weight, song_key, spread_key, track_genres, PickOptions, Play,
    Taste, Track, MOODS, MOOD_COUNT,
};
use indexmap::IndexMap;
use std::collections::{HashMap, HashSet};
use std::path::Path;

const SIZE: usize = 40;
const MIN_TRACKS: usize = 5;
const REWIND_AFTER_DAYS: f64 = 30.0;
const REWIND_HALF_LIFE_DAYS: f64 = 90.0;
const ARTIST_CAP_RATIO: f64 = 0.2;
const MOOD_ARTIST_CAP: usize = 3;
const STRICT_CAP_ARTISTS: usize = 5;
const DJ_SIZE: usize = 30;
const PATTERN: [usize; 10] = [FAV, MOOD, DISC, FAV, MOOD, FAV, DISC, MOOD, FAV, DISC];
const FAV: usize = 0;
const MOOD: usize = 1;
const DISC: usize = 2;

type ById<'a> = HashMap<&'a str, &'a Track>;

fn by_id(taste: &Taste) -> ById<'_> {
    taste.tracks.iter().map(|t| (t.id.as_str(), t)).collect()
}

/// sorted(map.items(), key=lambda kv: -kv[1]): biggest first, ties in insertion order.
fn biggest_first<K>(map: &IndexMap<K, f64>) -> Vec<(&K, f64)> {
    let mut out: Vec<(&K, f64)> = map.iter().map(|(k, v)| (k, *v)).collect();
    out.sort_by(|a, b| b.1.total_cmp(&a.1));
    out
}

pub fn mood_mix_name(mood: usize) -> String {
    let words: Vec<String> = MOODS[mood].name.split('_').map(|w| w[..1].to_uppercase() + &w[1..]).collect();
    words.join(" ") + " Mix"
}

fn mood_by_label(label: &str) -> Option<usize> {
    (0..MOOD_COUNT).find(|&m| MOODS[m].name.replace('_', " ") == label)
}

fn mood_of_list(p: &Playlist) -> Option<usize> {
    mood_by_label(&p.subtitle.trim().to_lowercase())
        .or_else(|| p.name.trim().to_lowercase().strip_suffix(" mix").and_then(|n| mood_by_label(n.trim())))
}

fn order_by_hour(lists: Vec<Playlist>, taste: &Taste, hour: i64) -> Vec<Playlist> {
    let rank: HashMap<usize, usize> = taste.moods_for_hour(hour).into_iter().enumerate().map(|(i, m)| (m, i)).collect();
    let (mut moods, others): (Vec<Playlist>, Vec<Playlist>) = lists.into_iter().partition(|p| p.kind == "mood");
    moods.sort_by_key(|p| mood_of_list(p).map_or(MOOD_COUNT, |m| rank[&m]));
    moods.extend(others);
    moods
}

fn ids(tracks: &[&Track]) -> Vec<String> {
    tracks.iter().map(|t| t.id.clone()).collect()
}

fn one_per_song(ranked: Vec<&str>, by: &ById, taste: &Taste) -> Vec<String> {
    let tracks: Vec<&Track> = ranked.iter().filter_map(|id| by.get(id).copied()).collect();
    ids(&dedupe_tracks(&tracks, &taste.play_counts))
}

fn on_repeat(plays: &[Play], taste: &Taste, by: &ById, disliked: &HashSet<&str>, now: f64) -> Vec<String> {
    let mut totals: IndexMap<&str, f64> = IndexMap::new();
    for p in plays {
        let id = p.track_id.as_str();
        if !by.contains_key(id) || disliked.contains(id) {
            continue;
        }
        if (now - p.at) / 86400.0 <= REWIND_AFTER_DAYS {
            *totals.entry(id).or_default() += play_weight(p.listened, p.duration).max(0.0);
        }
    }
    let ranked = biggest_first(&totals).into_iter().filter(|(_, v)| *v > 0.0).map(|(k, _)| *k).collect();
    let mut out = one_per_song(ranked, by, taste);
    out.truncate(SIZE);
    out
}

fn repeat_rewind(
    plays: &[Play],
    taste: &Taste,
    by: &ById,
    disliked: &HashSet<&str>,
    now: f64,
    exclude: &[String],
) -> Vec<String> {
    let mut totals: IndexMap<&str, f64> = IndexMap::new();
    let mut times: HashMap<&str, usize> = HashMap::new();
    let mut raw: HashMap<&str, f64> = HashMap::new();
    let excluded: HashSet<&str> = exclude.iter().map(String::as_str).collect();
    let songs: HashSet<(String, String)> =
        exclude.iter().filter_map(|i| by.get(i.as_str())).filter_map(|t| song_key(t)).collect();
    for p in plays {
        let id = p.track_id.as_str();
        let Some(track) = by.get(id) else { continue };
        if excluded.contains(id)
            || disliked.contains(id)
            || (!songs.is_empty() && song_key(track).is_some_and(|k| songs.contains(&k)))
        {
            continue;
        }
        let age = (now - p.at) / 86400.0;
        if age <= REWIND_AFTER_DAYS {
            continue;
        }
        let weight = play_weight(p.listened, p.duration);
        if weight > 0.0 {
            *times.entry(id).or_default() += 1;
            *raw.entry(id).or_default() += weight;
            *totals.entry(id).or_default() += weight * 0.5_f64.powf((age - REWIND_AFTER_DAYS) / REWIND_HALF_LIFE_DAYS);
        } else if weight < 0.0 {
            *totals.entry(id).or_default() += weight * 0.5;
        }
    }
    let ranked = biggest_first(&totals)
        .into_iter()
        .filter(|(k, v)| {
            *v > 0.0 && (times.get(*k).copied().unwrap_or(0) >= 2 || raw.get(*k).copied().unwrap_or(0.0) >= 1.5)
        })
        .map(|(k, _)| *k)
        .collect();
    let ranked = one_per_song(ranked, by, taste);
    if ranked.len() <= SIZE {
        return ranked;
    }
    let cap = 3.max((SIZE as f64 * ARTIST_CAP_RATIO) as usize);
    let (mut picked, mut rest) = (Vec::new(), Vec::new());
    let mut counts: HashMap<String, usize> = HashMap::new();
    for id in ranked {
        let artist = by.get(id.as_str()).map_or(String::new(), |t| artist_key(t));
        if !artist.is_empty() && counts.get(&artist).copied().unwrap_or(0) >= cap {
            rest.push(id);
            continue;
        }
        picked.push(id);
        if !artist.is_empty() {
            *counts.entry(artist).or_default() += 1;
        }
        if picked.len() >= SIZE {
            return picked;
        }
    }
    picked.extend(rest);
    picked.truncate(SIZE);
    picked
}

/// The track's first credited artist, as written.
fn artist_name(t: &Track) -> &str {
    t.artist.as_deref().unwrap_or("").split(';').next().unwrap_or("").trim()
}

fn artist_subtitle(tracks: &[String], by: &ById, lead: Option<&str>) -> String {
    let mut counts: IndexMap<String, (usize, &str)> = IndexMap::new();
    for t in tracks.iter().filter_map(|i| by.get(i.as_str())) {
        let name = artist_name(t);
        if !name.is_empty() {
            counts.entry(artist_key(t)).or_insert((0, name)).0 += 1;
        }
    }
    let mut shown: Vec<&str> = Vec::new();
    let mut seen: HashSet<&str> = HashSet::new();
    if let Some(k) = lead.filter(|k| !k.is_empty()) {
        if let Some((key, (_, name))) = counts.get_key_value(k) {
            shown.push(name);
            seen.insert(key);
        }
    }
    let mut ranked: Vec<(&String, &(usize, &str))> = counts.iter().collect();
    ranked.sort_by(|a, b| b.1 .0.cmp(&a.1 .0).then_with(|| a.0.cmp(b.0)));
    for (key, (_, name)) in ranked {
        if !seen.contains(key.as_str()) {
            shown.push(name);
            seen.insert(key);
        }
        if shown.len() >= 3 {
            break;
        }
    }
    shown.truncate(3);
    if shown.is_empty() {
        String::new()
    } else {
        shown.join(", ") + " and more"
    }
}

/// The songs no earlier Daily Mix has: not the same file, and not another copy of the same song.
fn unused<'a>(tracks: impl IntoIterator<Item = &'a Track>, used: &HashSet<String>, by: &ById) -> Vec<&'a Track> {
    let songs: HashSet<(String, String)> =
        used.iter().filter_map(|i| by.get(i.as_str())).filter_map(|t| song_key(t)).collect();
    tracks.into_iter().filter(|t| !used.contains(&t.id) && song_key(t).is_none_or(|k| !songs.contains(&k))).collect()
}

fn options(
    hour: i64,
    strict: bool,
    cap: Option<usize>,
    extra: HashMap<String, f64>,
    explore: bool,
    ratio: f64,
) -> PickOptions {
    PickOptions {
        hour: Some(hour),
        reserve_explore: explore,
        strict_cap: strict,
        artist_cap: cap,
        reserve_favs: false,
        extra,
        smooth: true,
        explore_ratio: ratio,
        daily: false,
    }
}

// the six Daily Mixes, in the order they are shown
const DAILY_THEMES: [&str; 6] = ["Fresh", "New", "Sad", "Feel Good", "Energy", "Surprise"];
// the scarcest theme picks first, so the broad ones do not take its songs
const DAILY_ORDER: [usize; 6] = [2, 3, 4, 1, 0, 5];
const DAILY_SIZE: usize = 32; // smaller than the other lists, so tomorrow's mixes have songs left to change to
const DAILY_ARTIST_CAP: usize = 6;
const DAILY_RANDOM: usize = 6; // songs of each theme taken at random, whatever they score
const FRESH_DAYS: f64 = 7.0; // Daily Fresh: not heard for this long
const NEW_PLAYS: usize = 2; // Daily New: played this many times at most
const SHOWN_PENALTY: f64 = 3.0; // off a song's score when the last day's Daily Mixes had it

fn fits(taste: &Taste, t: &Track, theme: usize, last: &HashMap<&str, f64>, now: f64) -> bool {
    let is = |name: &str| taste::mood_index(name).is_some_and(|m| in_mood(t, m));
    match DAILY_THEMES[theme] {
        "Fresh" => now - last.get(t.id.as_str()).copied().unwrap_or(0.0) > FRESH_DAYS * 86400.0,
        "New" => taste.play_counts.get(&t.id).copied().unwrap_or(0) <= NEW_PLAYS,
        "Sad" => is("heartbreak") || is("rainy_day"),
        "Feel Good" => is("feel_good"),
        "Energy" => is("energetic"),
        _ => true,
    }
}

/// The Daily Mixes, by theme. No song is in two of them; songs in shown (the last day's mixes) go last. Most of a
/// mix is picked by score and some at random; the surprise mix is all random.
#[allow(clippy::too_many_arguments)]
fn themed_mixes(
    taste: &Taste,
    by: &ById,
    rng: &mut PyRandom,
    hour: i64,
    now: f64,
    already: &HashSet<String>,
    shown: &HashSet<String>,
) -> Vec<Option<Vec<String>>> {
    let mut last: HashMap<&str, f64> = HashMap::new();
    for p in &taste.play_list {
        let at = last.entry(&p.track_id).or_insert(p.at);
        *at = at.max(p.at);
    }
    let penalty: HashMap<String, f64> = shown.iter().map(|i| (i.clone(), -SHOWN_PENALTY)).collect();
    let mut used = already.clone();
    let mut mixes = vec![None; DAILY_THEMES.len()];
    let all: Vec<&Track> = taste.tracks.iter().collect();
    let songs = taste::dedupe_tracks(&all, &taste.play_counts);
    for theme in DAILY_ORDER {
        let pool: Vec<&Track> = unused(songs.iter().copied(), &used, by)
            .into_iter()
            .filter(|t| !taste.sits_out(t) && fits(taste, t, theme, &last, now))
            .collect();
        let wanted = if DAILY_THEMES[theme] == "Surprise" { 0 } else { DAILY_SIZE - DAILY_RANDOM };
        let mut choose = options(hour, true, Some(DAILY_ARTIST_CAP), penalty.clone(), false, 0.0);
        choose.daily = true;
        let mut tracks = ids(&taste.pick(&pool, wanted, rng, &choose));
        let mut counts: HashMap<String, usize> = HashMap::new();
        for t in tracks.iter().filter_map(|i| by.get(i.as_str())) {
            *counts.entry(spread_key(t)).or_default() += 1;
        }
        // the rest in a random order, yesterday's songs after the others
        let mut rest: Vec<(bool, f64, &Track)> = pool
            .iter()
            .filter(|t| !tracks.contains(&t.id))
            .map(|t| (shown.contains(&t.id), rng.random(), *t))
            .collect();
        rest.sort_by(|a, b| a.0.cmp(&b.0).then(a.1.total_cmp(&b.1)));
        let mut place = 4;
        for (_, _, t) in rest {
            if tracks.len() >= DAILY_SIZE {
                break;
            }
            let artist = spread_key(t);
            let count = counts.entry(artist.clone()).or_default();
            if !artist.is_empty() && *count >= DAILY_ARTIST_CAP {
                continue;
            }
            *count += 1;
            tracks.insert(place.min(tracks.len()), t.id.clone()); // sprinkled through, not bunched at the end
            place += 5;
        }
        if tracks.len() >= MIN_TRACKS {
            used.extend(tracks.iter().cloned());
            mixes[theme] = Some(tracks);
        }
    }
    mixes
}

fn discover(
    taste: &Taste,
    rng: &mut PyRandom,
    hour: i64,
    skip: Option<&dyn Fn(&Track) -> bool>,
    now: f64,
) -> Vec<String> {
    let skipped = |t: &Track| skip.is_some_and(|f| f(t));
    let unplayed: Vec<&Track> = taste.tracks.iter().filter(|t| taste.discoverable(t) && !skipped(t)).collect();
    let unplayed_ids: HashSet<&str> = unplayed.iter().map(|t| t.id.as_str()).collect();
    let mut last_play: HashMap<&str, f64> = HashMap::new();
    for p in &taste.play_list {
        let at = last_play.entry(&p.track_id).or_insert(-1.0);
        *at = at.max(p.at);
    }
    let mut candidates = unplayed.clone();
    if unplayed.len() < SIZE {
        candidates.extend(taste.tracks.iter().filter(|t| {
            let id = t.id.as_str();
            !unplayed_ids.contains(id)
                && taste.play_counts.get(id).copied().unwrap_or(0) == 1
                && !skipped(t)
                && (now - last_play.get(id).copied().unwrap_or(now)) / 86400.0 > REWIND_AFTER_DAYS
                && !taste.disliked(t)
                && !taste.group_disliked(t)
                && track_genres(t.genre.as_deref()).iter().any(|g| taste.genre_of(g) > 0.0)
        }));
    }
    if candidates.is_empty() {
        return Vec::new();
    }
    let mut liked: Vec<&String> = taste.genre_order.iter().filter(|g| taste.genre_of(g) > 0.0).collect();
    liked.sort_by(|a, b| taste.genre_of(b).total_cmp(&taste.genre_of(a)));
    let bonuses: HashMap<&str, f64> =
        liked.iter().take(6).enumerate().map(|(i, g)| (g.as_str(), 0.30 - 0.04 * i as f64)).collect();
    let mut extra = HashMap::new();
    for t in &candidates {
        let mut bonus = if unplayed_ids.contains(t.id.as_str()) { 0.35 } else { 0.0 };
        bonus += track_genres(t.genre.as_deref())
            .iter()
            .map(|g| bonuses.get(g.as_str()).copied().unwrap_or(0.0))
            .reduce(f64::max)
            .unwrap_or(0.0);
        if bonus != 0.0 {
            extra.insert(t.id.clone(), bonus);
        }
    }
    let artists: HashSet<String> = candidates.iter().map(|t| spread_key(t)).filter(|a| !a.is_empty()).collect();
    let strict = artists.len() >= STRICT_CAP_ARTISTS;
    ids(&taste.pick(
        &candidates,
        SIZE,
        rng,
        &options(hour, strict, Some(MOOD_ARTIST_CAP), extra, false, taste::EXPLORE_RATIO),
    ))
}

/// The day's auto playlists. The same day always gives the same lists.
fn build(taste: &Taste, day_number: u64, now: f64, hour: i64, shown: &HashSet<String>) -> Vec<Playlist> {
    let by = by_id(taste);
    let disliked: HashSet<&str> = taste.tracks.iter().filter(|t| taste.disliked(t)).map(|t| t.id.as_str()).collect();
    let mut rng = PyRandom::new(day_number);
    let list = |name: String, kind: &str, tracks: Vec<String>, subtitle: String| Playlist {
        name,
        kind: kind.to_string(),
        day: String::new(),
        tracks,
        subtitle,
    };
    // A song is in one of these lists only: On Repeat and Rewind choose first, then Discover, then the Daily Mixes.
    // The mood mixes share: a song is in every mood it fits.
    let mut used: HashSet<String> = HashSet::new();
    let mut used_songs: HashSet<(String, String)> = HashSet::new();
    let claim = |tracks: &[String], used: &mut HashSet<String>, songs: &mut HashSet<(String, String)>| {
        used.extend(tracks.iter().cloned());
        songs.extend(tracks.iter().filter_map(|i| by.get(i.as_str())).filter_map(|t| song_key(t)));
    };

    let repeat = on_repeat(&taste.play_list, taste, &by, &disliked, now);
    let rewind = repeat_rewind(&taste.play_list, taste, &by, &disliked, now, &repeat);
    let mut repeats = Vec::new();
    for (name, tracks) in [("On Repeat", repeat), ("Repeat Rewind", rewind)] {
        if tracks.len() >= MIN_TRACKS {
            claim(&tracks, &mut used, &mut used_songs);
            repeats.push(list(name.to_string(), "repeat", tracks, String::new()));
        }
    }

    let taken_already = |t: &Track| used.contains(&t.id) || song_key(t).is_some_and(|k| used_songs.contains(&k));
    let found = discover(taste, &mut rng, hour, Some(&taken_already), now);
    if found.len() >= MIN_TRACKS {
        claim(&found, &mut used, &mut used_songs);
    }
    let mut lists = Vec::new();
    for (name, tracks) in DAILY_THEMES.iter().zip(themed_mixes(taste, &by, &mut rng, hour, now, &used, shown)) {
        if let Some(tracks) = tracks {
            let subtitle = artist_subtitle(&tracks, &by, None);
            lists.push(list(format!("Daily {name}"), "daily", tracks, subtitle));
        }
    }

    let mut moods = Vec::new();
    for mood in taste.moods_for_hour(hour) {
        let tracks = ids(&taste.generate(mood, SIZE, &mut rng, Some(hour), None));
        if tracks.len() >= MIN_TRACKS {
            moods.push(list(mood_mix_name(mood), "mood", tracks, String::new()));
        }
    }

    // shown as: mood mixes, Daily Mixes, the repeats, Discover
    moods.extend(lists);
    moods.extend(repeats);
    moods.push(list("Discover".to_string(), "discover", found, String::new()));
    moods.retain(|p| p.tracks.len() >= MIN_TRACKS);
    moods
}

/// Rebuilds the auto playlists when the day changed, otherwise returns the stored ones ordered by hour fit.
pub fn refresh(
    store: &mut Store,
    data_dir: &Path,
    today: &str,
    day_number: u64,
    now: f64,
    hour: i64,
) -> Result<Vec<Playlist>> {
    let stored = store.auto_playlists()?;
    let names: HashSet<String> = (0..MOOD_COUNT).map(mood_mix_name).collect();
    let valid = !stored.is_empty()
        && stored.iter().all(|p| p.day == today)
        && stored.iter().filter(|p| p.kind == "mood").all(|p| names.contains(&p.name));
    let taste = load_taste(store, data_dir, now)?;
    if valid {
        return Ok(order_by_hour(stored, &taste, hour));
    }
    // what the last day's Daily Mixes held, kept so a rebuild on the same day gives the same mixes
    if stored.first().is_some_and(|p| p.day != today) {
        let ids: Vec<&String> = stored.iter().filter(|p| p.kind == "daily").flat_map(|p| &p.tracks).collect();
        store.set_meta("daily_before", &serde_json::json!(ids).to_string())?;
    }
    let shown = store.get_meta("daily_before")?.and_then(|t| serde_json::from_str(&t).ok()).unwrap_or_default();
    let lists = build(&taste, day_number, now, hour, &shown);
    store.replace_auto_playlists(today, &lists)?;
    store.auto_playlists()
}

// ---- djset.py: the DJ set, without the per-session seed and "avoid" list only the spoken DJ uses

#[allow(clippy::too_many_arguments)] // one state of the pick; a struct would only rename it
fn select_next<'a>(
    preferred: usize,
    buckets: &[Vec<&'a Track>; 3],
    rest: &[&'a Track],
    quota: &[i64; 3],
    used: &HashSet<&str>,
    recent: &[String],
    counts: &HashMap<String, usize>,
    cap: usize,
    last_bpm: Option<f64>,
    scores: &HashMap<&str, f64>,
) -> Option<(Option<usize>, &'a Track)> {
    let active = std::iter::once(preferred)
        .chain([FAV, MOOD, DISC].into_iter().filter(|&b| b != preferred))
        .find(|&b| quota[b] > 0 && buckets[b].iter().any(|t| !used.contains(t.id.as_str())));
    let order: Vec<usize> =
        active.into_iter().chain([FAV, MOOD, DISC].into_iter().filter(|&b| Some(b) != active)).collect();
    for overflow in [false, true] {
        let pick = |pool: &[&'a Track]| {
            taste::select_diverse(pool, used, recent, counts, cap, last_bpm, scores, overflow, None)
        };
        if let Some(b) = active {
            if let Some(t) = pick(&buckets[b]) {
                return Some((Some(b), t));
            }
        }
        for &b in &order {
            if let Some(t) = pick(&buckets[b]) {
                return Some((Some(b), t));
            }
        }
        if let Some(t) = pick(rest) {
            return Some((None, t));
        }
    }
    None
}

pub fn dj_set(
    store: &Store,
    data_dir: &Path,
    day_number: u64,
    now: f64,
    hour: i64,
    roots: &Roots,
) -> Result<Vec<String>> {
    let mut rng = PyRandom::new(day_number);
    let taste = load_taste(store, data_dir, now)?;
    let inside: Vec<&Track> = taste.tracks.iter().filter(|t| roots.holds(&t.id)).collect();
    let pool = dedupe_tracks(&inside, &taste.play_counts);
    if pool.is_empty() {
        return Ok(Vec::new());
    }
    let target = DJ_SIZE.min(pool.len());
    let fav_target = (target as f64 * 0.4).round_ties_even() as usize;
    let mood_target = (target as f64 * 0.3).round_ties_even() as usize;
    let disc_target = target as i64 - fav_target as i64 - mood_target as i64;
    let sigma = taste.noise_level();
    let scores: HashMap<&str, f64> = pool
        .iter()
        .map(|t| {
            let score = taste.score(t, Some(hour)) + rng.gauss(0.0, sigma);
            (t.id.as_str(), score)
        })
        .collect();
    let score = |t: &Track| scores[t.id.as_str()];
    let moods: Vec<usize> = taste.moods_for_hour(hour).into_iter().take(2).collect();

    let mut favs: Vec<(f64, f64, f64, &Track)> = pool
        .iter()
        .copied()
        .filter(|t| taste.affinity(&t.id) > 0.0)
        .map(|t| (taste.affinity(&t.id), score(t), rng.random(), t))
        .collect();
    favs.sort_by(|a, b| b.0.total_cmp(&a.0).then(b.1.total_cmp(&a.1)).then(b.2.total_cmp(&a.2)));
    let favs: Vec<&Track> = favs.into_iter().map(|f| f.3).collect();
    let reserved: HashSet<&str> = favs.iter().take(fav_target).map(|t| t.id.as_str()).collect();

    let mut disc: Vec<&Track> = pool.iter().copied().filter(|t| taste.explore_candidate(t, 1)).collect();
    disc.sort_by(|a, b| {
        (!taste.track.contains_key(&b.id)).cmp(&!taste.track.contains_key(&a.id)).then(score(b).total_cmp(&score(a)))
    });
    let discoveries: HashSet<&str> = disc.iter().map(|t| t.id.as_str()).collect();

    let mut mooded: Vec<&Track> = Vec::new();
    let mut seen: HashSet<&str> = HashSet::new();
    for m in moods {
        let mut matching: Vec<&Track> = pool
            .iter()
            .copied()
            .filter(|t| {
                !seen.contains(t.id.as_str()) && in_mood(t, m) && !taste.disliked(t) && !taste.group_disliked(t)
            })
            .collect();
        let held = |t: &Track| reserved.contains(t.id.as_str()) || discoveries.contains(t.id.as_str());
        matching.sort_by(|a, b| held(a).cmp(&held(b)).then((-score(a)).total_cmp(&-score(b))));
        for t in matching {
            seen.insert(&t.id);
            mooded.push(t);
        }
    }
    let mut rest = pool.clone();
    let rank = |t: &Track| (!taste.disliked(t) && !taste.group_disliked(t), !taste.disliked(t));
    rest.sort_by(|a, b| rank(b).cmp(&rank(a)).then(score(b).total_cmp(&score(a))));
    let buckets = [favs, mooded, disc];

    let mut quota = [fav_target as i64, mood_target as i64, disc_target];
    let cap = 1.max((target as f64 * ARTIST_CAP_RATIO) as usize);
    let mut picked: Vec<String> = Vec::new();
    let mut used: HashSet<&str> = HashSet::new();
    let mut recent: Vec<String> = Vec::new();
    let mut counts: HashMap<String, usize> = HashMap::new();
    let mut last_bpm = None;
    for step in 0..target {
        let Some((bucket, track)) = select_next(
            PATTERN[step % PATTERN.len()],
            &buckets,
            &rest,
            &quota,
            &used,
            &recent,
            &counts,
            cap,
            last_bpm,
            &scores,
        ) else {
            break;
        };
        picked.push(track.id.clone());
        used.insert(&track.id);
        let artist = artist_key(track);
        if !artist.is_empty() {
            *counts.entry(artist.clone()).or_default() += 1;
        }
        recent.push(artist);
        if track.bpm.is_some_and(|b| b > 0.0) {
            last_bpm = track.bpm;
        }
        if let Some(b) = bucket.filter(|&b| quota[b] > 0) {
            quota[b] -= 1;
        }
    }
    Ok(picked)
}

#[cfg(test)]
mod tests {
    use super::*;

    const NOW: f64 = 1_800_000_000.0;
    const DAY: f64 = 86400.0;

    fn library() -> Vec<Track> {
        let moods = ["heartbreak", "feel_good", "energetic", "calm"];
        (0..400)
            .map(|i| Track {
                id: format!("t{i}"),
                title: Some(format!("Song {i}")),
                artist: Some(format!("Artist {}", i % 40)),
                genre: Some("pop".to_string()),
                mood: Some(moods[i % 4].to_string()),
                ..Track::default()
            })
            .collect()
    }

    fn play(i: usize, days_ago: f64, listened: f64) -> Play {
        Play { track_id: format!("t{i}"), at: NOW - days_ago * DAY, listened, duration: 200.0 }
    }

    fn daily(lists: &[Playlist]) -> Vec<&Playlist> {
        lists.iter().filter(|p| p.kind == "daily").collect()
    }

    fn songs(lists: &[Playlist]) -> HashSet<&String> {
        daily(lists).iter().flat_map(|p| &p.tracks).collect()
    }

    #[test]
    fn six_themes_share_no_song_and_change_the_next_day() {
        let plays = (0..60).map(|i| play(i, 2.0, 200.0)).collect();
        let taste = Taste::new(library(), plays, NOW);
        let first = build(&taste, 20_000, NOW, 12, &HashSet::new());
        let names: Vec<&str> = daily(&first).iter().map(|p| p.name.as_str()).collect();
        assert_eq!(
            names,
            ["Daily Fresh", "Daily New", "Daily Sad", "Daily Feel Good", "Daily Energy", "Daily Surprise"]
        );
        assert!(daily(&first).iter().all(|p| p.tracks.len() == DAILY_SIZE));
        let mut seen = HashSet::new();
        for p in first.iter().filter(|p| p.kind != "mood") {
            assert!(p.tracks.iter().all(|t| seen.insert(t)), "{} repeats a song", p.name);
        }
        let number = |id: &String| id[1..].parse::<usize>().unwrap();
        for (p, mood) in daily(&first)[2..5].iter().zip(0..) {
            assert!(p.tracks.iter().all(|t| number(t) % 4 == mood), "{} left its theme", p.name);
        }
        assert!(daily(&first)[0].tracks.iter().all(|t| number(t) >= 60), "Fresh holds a song played lately");
        // the mood mixes share with the Daily Mixes
        let moods: HashSet<&String> = first.iter().filter(|p| p.kind == "mood").flat_map(|p| &p.tracks).collect();
        assert!(moods.iter().any(|t| songs(&first).contains(*t)));

        assert_eq!(daily(&build(&taste, 20_000, NOW, 12, &HashSet::new()))[1].tracks, daily(&first)[1].tracks);
        let shown = songs(&first).into_iter().cloned().collect();
        let next = build(&taste, 20_001, NOW + DAY, 12, &shown);
        let again = songs(&next).intersection(&songs(&first)).count();
        assert!(again * 2 < songs(&next).len(), "{again} of {} came back", songs(&next).len());
    }

    #[test]
    fn a_discover_too_short_to_show_keeps_no_song() {
        // four songs never played and one not heard for ten days; everything else was played three times lately
        let unplayed = [387, 391, 395, 399];
        let mut plays = vec![play(383, 10.0, 200.0)];
        for i in (0..400).filter(|i| *i != 383 && !unplayed.contains(i)) {
            plays.extend((0..3).map(|_| play(i, 2.0, 200.0)));
        }
        let lists = build(&Taste::new(library(), plays, NOW), 20_000, NOW, 12, &HashSet::new());
        assert!(lists.iter().all(|p| p.name != "Discover"));
        let new = daily(&lists).into_iter().find(|p| p.name == "Daily New").expect("Daily New");
        assert!(unplayed.iter().all(|i| new.tracks.contains(&format!("t{i}"))));
    }

    #[test]
    fn a_skipped_song_comes_back_after_five_days() {
        let taste = Taste::new(library(), vec![play(1, 4.0, 5.0), play(2, 6.0, 5.0)], NOW);
        let track = |i: usize| &taste.tracks[i];
        assert!(taste.sits_out(track(1)));
        assert!(!taste.sits_out(track(2)));
        assert!(taste.disliked(track(2)), "every other list still leaves it out");
        assert!(taste.affinity("t2") < 0.0, "back, but still scoring lower");
        let rated = Track { rating: Some(1.0), ..track(2).clone() };
        assert!(taste.sits_out(&rated));
    }
}
