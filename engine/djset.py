import datetime
import os
import random
import time
from collections import defaultdict

import library
import taste

SIZE = 30
PATTERN = ('fav', 'mood', 'disc', 'fav', 'mood', 'fav', 'disc', 'mood', 'fav', 'disc')


def time_moods(hour, profile=None):
    """Top 2 moods for hour, either from a learned per-hour mood profile or time-of-day defaults."""
    if profile is None:
        return taste.default_time_moods(hour)
    hour_weights = profile[hour % 24]
    defaults = {m: i for i, m in enumerate(taste.default_time_moods(hour))}
    ordered = sorted(taste.MOODS, key=lambda m: (-hour_weights[m], defaults.get(m, len(taste.MOODS))))
    return tuple(ordered[:2])


def _select_next(preferred, buckets, rest_cands, quota, used, recent_artists, artist_counts, artist_cap, last_bpm, scores):
    active = [b for b in [preferred, *(b for b in ('fav', 'mood', 'disc') if b != preferred)]
              if quota[b] > 0 and any(t['id'] not in used for t in buckets[b])]
    ordered_buckets = active[:1] + [b for b in ('fav', 'mood', 'disc') if b not in active[:1]]
    for allow_overflow in (False, True):
        if active:
            pick = taste.select_diverse_candidate(
                buckets[active[0]], used, recent_artists, artist_counts, artist_cap, last_bpm,
                lambda t: scores[t['id']], allow_cap_overflow=allow_overflow,
            )
            if pick is not None:
                return active[0], pick
        for bucket in ordered_buckets:
            pick = taste.select_diverse_candidate(
                buckets[bucket], used, recent_artists, artist_counts, artist_cap, last_bpm,
                lambda t: scores[t['id']], allow_cap_overflow=allow_overflow,
            )
            if pick is not None:
                return bucket, pick
        pick = taste.select_diverse_candidate(
            rest_cands, used, recent_artists, artist_counts, artist_cap, last_bpm,
            lambda t: scores[t['id']], allow_cap_overflow=allow_overflow,
        )
        if pick is not None:
            return None, pick
    return None, None


def _build_buckets(candidates, user_taste, scores, moods, fav_target, rng):
    fav_cands = sorted(
        (t for t in candidates if user_taste.track.get(t['id'], 0.0) > 0.0),
        key=lambda t: (user_taste.track[t['id']], scores[t['id']], rng.random()),
        reverse=True,
    )
    fav_reserve = {t['id'] for t in fav_cands[:fav_target]}

    disc_cands = sorted(
        (t for t in candidates if user_taste.is_explore_candidate(t)),
        key=lambda t: (t['id'] not in user_taste.track, scores[t['id']]),
        reverse=True,
    )
    disc_set = {t['id'] for t in disc_cands}

    mood_cands, mood_seen = [], set()
    for m in moods:
        matching = [t for t in candidates
                    if t['id'] not in mood_seen and taste.in_mood(t, m)
                    and not user_taste.is_track_disliked(t) and not user_taste.is_group_disliked(t)]
        matching.sort(key=lambda t: (t['id'] in fav_reserve or t['id'] in disc_set, -scores[t['id']]))
        for t in matching:
            mood_seen.add(t['id'])
            mood_cands.append(t)

    rest_cands = sorted(
        candidates,
        key=lambda t: (not user_taste.is_track_disliked(t) and not user_taste.is_group_disliked(t),
                       not user_taste.is_track_disliked(t), scores[t['id']]),
        reverse=True,
    )
    return {'fav': fav_cands, 'mood': mood_cands, 'disc': disc_cands}, rest_cands


def build(store, today=None, now=None, hour=None, mood=None, roots=(), size=SIZE, session=None, avoid=()):
    """Builds an ordered DJ set (~40% favorites, ~30% mood/time, ~30% discovery), deterministic per (day, session)."""
    today = today or datetime.date.today()
    now = time.time() if now is None else now
    hour = datetime.datetime.now().hour if hour is None else hour
    seed = today.toordinal() if session is None else f'{today.toordinal()}:{session}'
    rng = random.Random(seed)

    user_taste = taste.Taste(store, now)
    pool = taste.dedupe_tracks(
        [t for t in user_taste.tracks if library.in_roots(t['id'], roots)],
        user_taste.play_counts,
    )
    if not pool or size <= 0:
        return []

    target = min(size, len(pool))
    fav_target = round(target * 0.4)
    mood_target = round(target * 0.3)
    disc_target = target - fav_target - mood_target
    sigma = user_taste.effective_noise()
    scores = {t['id']: user_taste.score(t, hour=hour) + rng.gauss(0, sigma) for t in pool}

    learned = time_moods(hour, user_taste.hour_moods)
    moods = ((mood,) + tuple(m for m in learned if m != mood)) if mood in taste.MOODS else learned

    avoid_set = {os.path.normcase(p) for p in avoid if p}
    fresh_pool = [t for t in pool if os.path.normcase(t['id']) not in avoid_set] if avoid_set else pool
    avoid_pool = [t for t in pool if os.path.normcase(t['id']) in avoid_set] if avoid_set else []

    fresh_buckets, fresh_rest = (_build_buckets(fresh_pool, user_taste, scores, moods, fav_target, rng)
                                 if fresh_pool else (None, None))
    avoid_buckets = avoid_rest = None

    quota = {'fav': fav_target, 'mood': mood_target, 'disc': disc_target}
    artist_cap = max(1, int(target * taste.ARTIST_CAP_RATIO))
    picked, used, recent_artists, artist_counts = [], set(), [], defaultdict(int)
    last_bpm = None
    for step in range(target):
        preferred = PATTERN[step % len(PATTERN)]
        bucket, track = None, None
        if fresh_rest:
            bucket, track = _select_next(preferred, fresh_buckets, fresh_rest, quota, used, recent_artists, artist_counts, artist_cap, last_bpm, scores)
            if track is None:
                fresh_rest = None
        if track is None and avoid_pool:
            if avoid_rest is None:
                avoid_buckets, avoid_rest = _build_buckets(avoid_pool, user_taste, scores, moods, quota['fav'], rng)
            bucket, track = _select_next(preferred, avoid_buckets, avoid_rest, quota, used, recent_artists, artist_counts, artist_cap, last_bpm, scores)
        if track is None:
            break
        picked.append(track['id'])
        used.add(track['id'])
        artist = taste.artist_key(track)
        recent_artists.append(artist)
        if artist:
            artist_counts[artist] += 1
        if track.get('bpm') and track['bpm'] > 0:
            last_bpm = track['bpm']
        if bucket and quota[bucket] > 0:
            quota[bucket] -= 1
    return picked
