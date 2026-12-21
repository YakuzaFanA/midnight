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
const DAILY_MIXES: usize = 6;
const DAILY_MIN_TRACKS: usize = 15;
const BIG_LIBRARY: usize = 200;
const MIX_MIN_ARTISTS: usize = 4;
const SESSION_GAP: f64 = 30.0 * 60.0;
const ONE_MIX_LIBRARY: usize = 300;
const CIRCLE_SIZE: usize = 12;
const CORE_CLUSTER_PARTNERS: usize = 3;
const REWIND_AFTER_DAYS: f64 = 30.0;
const REWIND_HALF_LIFE_DAYS: f64 = 90.0;
const ARTIST_CAP_RATIO: f64 = 0.2;
const DAILY_EXPLORE_RATIO: f64 = 0.6;
const MOOD_ARTIST_CAP: usize = 3;
const STRICT_CAP_ARTISTS: usize = 5;
const HOUR_MOOD_WEIGHT: f64 = 0.08;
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

fn daily_minimum(taste: &Taste) -> usize {
    if taste.tracks.len() >= BIG_LIBRARY {
        DAILY_MIN_TRACKS
    } else {
        MIN_TRACKS
    }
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

/// For each artist, how often each other artist was heard in the same listening session.
fn played_together(plays: &[Play], by: &ById) -> HashMap<String, HashMap<String, f64>> {
    let mut together: HashMap<String, HashMap<String, f64>> = HashMap::new();
    let mut ordered: Vec<&Play> = plays.iter().collect();
    ordered.sort_by(|a, b| a.at.total_cmp(&b.at));
    let mut session: HashSet<String> = HashSet::new();
    let mut last: Option<f64> = None;
    for play in ordered.into_iter().map(Some).chain([None]) {
        if play.is_none_or(|p| last.is_some_and(|l| p.at - l > SESSION_GAP)) {
            let share = 1.0 / 1.max(session.len().saturating_sub(1)) as f64;
            for a in &session {
                for b in &session {
                    if a != b {
                        *together.entry(a.clone()).or_default().entry(b.clone()).or_default() += share;
                    }
                }
            }
            session.clear();
        }
        let Some(play) = play else { break };
        let heard =
            if play.duration > 0.0 { play_weight(play.listened, play.duration) > 0.0 } else { play.listened >= 30.0 };
        if !heard {
            continue;
        }
        if let Some(t) = by.get(play.track_id.as_str()).filter(|t| !artist_name(t).is_empty()) {
            session.insert(artist_key(t));
        }
        last = Some(play.at);
    }
    together
}

fn listening_time(plays: &[Play], by: &ById, now: f64) -> IndexMap<String, f64> {
    let mut totals: IndexMap<String, f64> = IndexMap::new();
    for play in plays {
        if let Some(t) = by.get(play.track_id.as_str()).filter(|t| !artist_name(t).is_empty()) {
            if now - play.at <= 90.0 * 86400.0 {
                *totals.entry(artist_key(t)).or_default() += play_weight(play.listened, play.duration).max(0.0);
            }
        }
    }
    totals
}

fn jaccard<T: std::hash::Hash + Eq>(a: &HashSet<T>, b: &HashSet<T>) -> f64 {
    if a.is_empty() || b.is_empty() {
        return 0.0;
    }
    let both = a.intersection(b).count();
    both as f64 / (a.len() + b.len() - both) as f64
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
    }
}

#[allow(clippy::too_many_arguments)]
fn artist_mixes(
    taste: &Taste,
    by: &ById,
    rng: &mut PyRandom,
    hour: i64,
    taken: &mut HashSet<String>,
    now: f64,
    already: &HashSet<String>,
) -> Vec<(Vec<String>, String)> {
    let mut by_artist: HashMap<String, Vec<&Track>> = HashMap::new();
    let mut genres: HashMap<String, HashSet<String>> = HashMap::new();
    let mut moods: HashMap<String, HashSet<usize>> = HashMap::new();
    for t in &taste.tracks {
        if !artist_name(t).is_empty() {
            let k = artist_key(t);
            by_artist.entry(k.clone()).or_default().push(t);
            genres.entry(k.clone()).or_default().extend(track_genres(t.genre.as_deref()));
            moods.entry(k).or_default().extend((0..MOOD_COUNT).filter(|&m| in_mood(t, m)));
        }
    }
    let plays = &taste.play_list;
    let together = played_together(plays, by);
    let disliked: HashSet<&String> = taste.artist.iter().filter(|(_, v)| **v < 0.0).map(|(a, _)| a).collect();
    let mut mixes: Vec<(Vec<String>, String)> = Vec::new();
    let mut featured: HashMap<String, usize> = HashMap::new();
    let mut used = already.clone();
    let minimum = daily_minimum(taste);
    let empty_genres = HashSet::new();
    let empty_moods = HashSet::new();

    let time = listening_time(plays, by, now);
    for (seed, _) in biggest_first(&time) {
        if mixes.len() >= DAILY_MIXES {
            break;
        }
        let feature = |a: &str| featured.get(a).copied().unwrap_or(0);
        if by_artist.get(seed).map_or(0, Vec::len) < 3
            || disliked.contains(seed)
            || taken.contains(seed)
            || feature(seed) >= 3
        {
            continue;
        }
        let Some(others) = together.get(seed) else { continue };
        let (seed_genres, seed_moods) =
            (genres.get(seed).unwrap_or(&empty_genres), moods.get(seed).unwrap_or(&empty_moods));
        let mut related: Vec<(f64, &String)> = Vec::new();
        for (other, &weight) in others {
            if !(weight > 0.0
                && by_artist.contains_key(other)
                && !disliked.contains(other)
                && other != seed
                && !taken.contains(other)
                && feature(other) < 3)
            {
                continue;
            }
            let (g, m) = (genres.get(other).unwrap_or(&empty_genres), moods.get(other).unwrap_or(&empty_moods));
            let (g_sim, m_sim) = (jaccard(seed_genres, g), jaccard(seed_moods, m));
            if (!seed_genres.is_empty() || !seed_moods.is_empty())
                && (!g.is_empty() || !m.is_empty())
                && g_sim == 0.0
                && m_sim == 0.0
            {
                continue;
            }
            related.push((weight * (1.0 + 0.6 * g_sim + 0.3 * m_sim), other));
        }
        if related.is_empty() {
            continue;
        }
        related.sort_by(|a, b| b.0.total_cmp(&a.0).then_with(|| b.1.cmp(a.1)));
        let partners: Vec<&String> = related.into_iter().map(|r| r.1).collect();
        let core: Vec<&String> =
            std::iter::once(seed).chain(partners.iter().take(CORE_CLUSTER_PARTNERS).copied()).collect();
        let circle: Vec<&String> = partners.iter().take(CIRCLE_SIZE).skip(CORE_CLUSTER_PARTNERS).copied().collect();
        let mut pool: Vec<&Track> = core.iter().chain(&circle).flat_map(|a| by_artist[*a].iter().copied()).collect();
        let mut artists: HashSet<String> = core.iter().chain(&circle).map(|a| (*a).clone()).collect();
        let cap = 2.max((SIZE as f64 * ARTIST_CAP_RATIO) as usize);
        let free: HashSet<&str> = unused(&taste.tracks, &used, by).into_iter().map(|t| t.id.as_str()).collect();
        let capacity = |artists: &HashSet<String>| -> usize {
            artists
                .iter()
                .map(|a| {
                    by_artist
                        .get(a)
                        .map_or(0, |list| list.iter().filter(|t| free.contains(t.id.as_str())).count())
                        .min(cap)
                })
                .sum()
        };
        let block = |artists: &HashSet<String>| -> HashSet<String> {
            artists
                .iter()
                .cloned()
                .chain(disliked.iter().map(|a| (*a).clone()))
                .chain(taken.iter().cloned())
                .chain(featured.iter().filter(|(_, c)| **c >= 3).map(|(a, _)| a.clone()))
                .collect()
        };
        let key_of = |t: &Track| if artist_name(t).is_empty() { String::new() } else { artist_key(t) };

        let mut blocked = block(&artists);
        if artists.len() < MIX_MIN_ARTISTS || capacity(&artists) < SIZE {
            let cluster: HashSet<&String> = core.iter().flat_map(|a| genres.get(*a).into_iter().flatten()).collect();
            if !cluster.is_empty() {
                let extras: Vec<&Track> = taste
                    .tracks
                    .iter()
                    .filter(|t| {
                        !blocked.contains(&key_of(t))
                            && track_genres(t.genre.as_deref()).iter().any(|g| cluster.contains(g))
                    })
                    .collect();
                artists.extend(extras.iter().filter(|t| !artist_name(t).is_empty()).map(|t| artist_key(t)));
                pool.extend(extras);
                blocked = block(&artists);
            }
        }
        if artists.len() < MIX_MIN_ARTISTS || capacity(&artists) < minimum {
            let mut counts: IndexMap<usize, f64> = IndexMap::new();
            for a in &core {
                for t in &by_artist[*a] {
                    for m in (0..MOOD_COUNT).filter(|&m| in_mood(t, m)) {
                        *counts.entry(m).or_default() += 1.0;
                    }
                }
            }
            let liked: Vec<usize> = biggest_first(&counts).into_iter().take(2).map(|(m, _)| *m).collect();
            pool.extend(
                taste.tracks.iter().filter(|t| !blocked.contains(&key_of(t)) && liked.iter().any(|&m| in_mood(t, m))),
            );
        }

        let pool = unused(pool, &used, by);
        let mut extra = HashMap::new();
        for t in &pool {
            let k = key_of(t);
            let bonus = if k == *seed {
                0.40
            } else if core[1..].iter().any(|a| **a == k) {
                0.30
            } else if circle.iter().any(|a| **a == k) {
                0.15
            } else {
                0.0
            };
            if bonus != 0.0 {
                extra.insert(t.id.clone(), bonus);
            }
        }
        let tracks = ids(&taste.pick(&pool, SIZE, rng, &options(hour, true, None, extra, true, DAILY_EXPLORE_RATIO)));
        let mut counts: HashMap<String, usize> = HashMap::new();
        for t in tracks.iter().filter_map(|i| by.get(i.as_str())).filter(|t| !artist_name(t).is_empty()) {
            *counts.entry(artist_key(t)).or_default() += 1;
        }
        if tracks.len() < minimum || counts.len() < MIX_MIN_ARTISTS {
            continue;
        }
        used.extend(tracks.iter().cloned());
        taken.extend(core.iter().filter(|a| counts.contains_key(a.as_str())).map(|a| (*a).clone()));
        for (a, c) in counts {
            *featured.entry(a).or_default() += c;
        }
        let subtitle = artist_subtitle(&tracks, by, Some(seed));
        mixes.push((tracks, subtitle));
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
fn build(taste: &Taste, day_number: u64, now: f64, hour: i64) -> Vec<Playlist> {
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
    // A song is in one of these lists only (big libraries): On Repeat and Rewind, Daily Mixes, mood mixes, Discover.
    let big = taste.tracks.len() >= ONE_MIX_LIBRARY;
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
            if big {
                claim(&tracks, &mut used, &mut used_songs);
            }
            repeats.push(list(name.to_string(), "repeat", tracks, String::new()));
        }
    }

    let mut lists = Vec::new();
    let mut mixes = 0;
    let mut taken: HashSet<String> = HashSet::new();
    // the artist mixes keep apart among themselves and from what the repeats already took
    for (tracks, subtitle) in artist_mixes(taste, &by, &mut rng, hour, &mut taken, now, &used.clone()) {
        mixes += 1;
        claim(&tracks, &mut used, &mut used_songs);
        let mut counts: IndexMap<String, f64> = IndexMap::new();
        for t in tracks.iter().filter_map(|i| by.get(i.as_str())).filter(|t| !artist_name(t).is_empty()) {
            *counts.entry(artist_key(t)).or_default() += 1.0;
        }
        taken.extend(biggest_first(&counts).first().map(|(a, _)| (*a).clone()));
        lists.push(list(format!("Daily Mix {mixes}"), "daily", tracks, subtitle));
    }

    if mixes < DAILY_MIXES {
        let mut by_genre: HashMap<String, Vec<&Track>> = HashMap::new();
        for t in &taste.tracks {
            for g in track_genres(t.genre.as_deref()) {
                by_genre.entry(g).or_default().push(t);
            }
        }
        let artists_in = |tracks: &[&Track]| -> HashSet<String> {
            tracks.iter().filter(|t| !artist_name(t).is_empty()).map(|t| artist_key(t)).collect()
        };
        let profile = &taste.hour_moods[hour.rem_euclid(24) as usize];
        let hour_score = |g: &str| -> f64 {
            let hits: Vec<f64> = by_genre[g]
                .iter()
                .map(|t| (0..MOOD_COUNT).filter(|&m| in_mood(t, m)).map(|m| profile[m]).reduce(f64::max).unwrap_or(0.0))
                .collect();
            let average =
                if hits.is_empty() { 0.0 } else { taste::python_sum(hits.iter().copied()) / hits.len() as f64 };
            taste.genre_of(g) + HOUR_MOOD_WEIGHT * average
        };
        let mut liked: Vec<(&String, f64)> = taste
            .genre_order
            .iter()
            .filter(|g| {
                taste.genre_of(g) > 0.0
                    && by_genre.get(*g).is_some_and(|l| l.len() >= MIN_TRACKS && artists_in(l).len() >= MIX_MIN_ARTISTS)
            })
            .map(|g| (g, hour_score(g)))
            .collect();
        liked.sort_by(|a, b| b.1.total_cmp(&a.1));
        for (genre, _) in liked {
            if mixes >= DAILY_MIXES {
                break;
            }
            if artists_in(&by_genre[genre]).difference(&taken).count() < MIX_MIN_ARTISTS {
                continue;
            }
            let pool = unused(by_genre[genre].iter().copied(), &used, &by);
            let tracks = ids(&taste.pick(
                &pool,
                SIZE,
                &mut rng,
                &options(hour, true, None, HashMap::new(), true, DAILY_EXPLORE_RATIO),
            ));
            if tracks.len() < daily_minimum(taste) {
                continue;
            }
            mixes += 1;
            claim(&tracks, &mut used, &mut used_songs);
            taken.extend(
                tracks
                    .iter()
                    .filter_map(|i| by.get(i.as_str()))
                    .filter(|t| !artist_name(t).is_empty())
                    .map(|t| artist_key(t)),
            );
            let subtitle = artist_subtitle(&tracks, &by, None);
            lists.push(list(format!("Daily Mix {mixes}"), "daily", tracks, subtitle));
        }
    }

    let mut moods = Vec::new();
    for mood in taste.moods_for_hour(hour) {
        let taken_already = |t: &Track| used.contains(&t.id) || song_key(t).is_some_and(|k| used_songs.contains(&k));
        let skip: Option<&dyn Fn(&Track) -> bool> = if big { Some(&taken_already) } else { None };
        let tracks = ids(&taste.generate(mood, SIZE, &mut rng, Some(hour), skip));
        if tracks.len() >= MIN_TRACKS {
            claim(&tracks, &mut used, &mut used_songs);
            moods.push(list(mood_mix_name(mood), "mood", tracks, String::new()));
        }
    }

    let taken_already = |t: &Track| used.contains(&t.id) || song_key(t).is_some_and(|k| used_songs.contains(&k));
    let skip: Option<&dyn Fn(&Track) -> bool> = if big { Some(&taken_already) } else { None };
    let found = discover(taste, &mut rng, hour, skip, now);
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
    let lists = build(&taste, day_number, now, hour);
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
