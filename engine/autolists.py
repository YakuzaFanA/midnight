import datetime
import random
import time
from collections import Counter, defaultdict

from taste import (ARTIST_CAP_RATIO, DAILY_EXPLORE_RATIO, HOUR_MOOD_WEIGHT, MOOD_BY_LABEL, MOOD_ARTIST_CAP, MOODS, STRICT_CAP_ARTISTS,
                   Taste, artist_key, dedupe_tracks, in_mood, play_weight, song_key, spread_key, track_genres)

SIZE = 40
MIN_TRACKS = 5
DAILY_MIXES = 6
DAILY_MIN_TRACKS = 15      # in a big library, a Daily Mix shorter than this is left out (an artist mix takes its place)
BIG_LIBRARY = 200
MIX_MIN_ARTISTS = 4        # a genre or artist circle needs this many artists to make a Daily Mix
SESSION_GAP = 30 * 60      # plays further apart than this belong to different listening sessions
ONE_MIX_LIBRARY = 300      # from this many songs on, a song is in one made list only (lists may run short)
CIRCLE_SIZE = 12           # artists a seed artist's Daily Mix draws from (the ones played most alongside it)
CORE_CLUSTER_PARTNERS = 3  # seed + up to 3 related co-listened artists form the 2-4 artist core cluster
REWIND_AFTER_DAYS = 30
REWIND_HALF_LIFE_DAYS = 90


def mood_mix_name(mood):
    return mood.replace('_', ' ').title() + ' Mix'


def _mood_key(playlist):
    sub = (playlist.get('subtitle') or '').strip().lower()
    if sub in MOOD_BY_LABEL:
        return MOOD_BY_LABEL[sub]
    name = (playlist.get('name') or '').strip().lower()
    if name.endswith(' mix'):
        return MOOD_BY_LABEL.get(name[:-4].strip())
    return None


def _order_by_hour(playlists, user_taste, hour):
    rank = {mood: idx for idx, mood in enumerate(user_taste.moods_for_hour(hour))}
    mood_lists = [p for p in playlists if p.get('kind') == 'mood']
    other_lists = [p for p in playlists if p.get('kind') != 'mood']
    mood_lists.sort(key=lambda p: rank.get(_mood_key(p), len(MOODS)))
    return mood_lists + other_lists


def on_repeat(plays, now, size, allowed=None, disliked=(), by_id=None, play_counts=None):
    totals = defaultdict(float)
    for p in plays:
        tid = p['track_id']
        if (allowed is not None and tid not in allowed) or tid in disliked:
            continue
        age_days = (now - p['at']) / 86400
        if age_days <= REWIND_AFTER_DAYS:
            totals[tid] += max(0.0, play_weight(p['listened'], p['duration']))
    ranked = [track_id for track_id, total in sorted(totals.items(), key=lambda kv: -kv[1]) if total > 0]
    if by_id:
        counts = play_counts if play_counts is not None else Counter(p['track_id'] for p in plays)
        ranked = [t['id'] for t in dedupe_tracks([by_id.get(tid, {'id': tid}) for tid in ranked], counts)]
    return ranked[:size]


def repeat_rewind(plays, now, size, exclude=(), allowed=None, disliked=(), by_id=None, play_counts=None):
    """Older favorites (>30 days ago) played repeatedly in the past that are not in On Repeat."""
    totals = defaultdict(float)
    pos_counts = Counter()
    pos_raw = defaultdict(float)
    excluded = set(exclude) | set(disliked)
    excluded_songs = {song_key(by_id[i]) for i in exclude if by_id and i in by_id} - {None}
    for p in plays:
        tid = p['track_id']
        if tid in excluded or (allowed is not None and tid not in allowed):
            continue
        if excluded_songs and tid in by_id and song_key(by_id[tid]) in excluded_songs:
            continue
        age_days = (now - p['at']) / 86400
        if age_days <= REWIND_AFTER_DAYS:
            continue
        pw = play_weight(p['listened'], p['duration'])
        if pw > 0:
            pos_counts[tid] += 1
            pos_raw[tid] += pw
            totals[tid] += pw * (0.5 ** ((age_days - REWIND_AFTER_DAYS) / REWIND_HALF_LIFE_DAYS))
        elif pw < 0:
            totals[tid] += pw * 0.5
    ranked = [
        tid for tid, total in sorted(totals.items(), key=lambda kv: -kv[1])
        if total > 0 and (pos_counts[tid] >= 2 or pos_raw[tid] >= 1.5)
    ]
    if by_id:
        counts = play_counts if play_counts is not None else Counter(p['track_id'] for p in plays)
        ranked = [t['id'] for t in dedupe_tracks([by_id.get(tid, {'id': tid}) for tid in ranked], counts)]
    if not by_id or len(ranked) <= size:
        return ranked[:size]
    cap = max(3, int(size * ARTIST_CAP_RATIO))
    picked, rest, counts = [], [], Counter()
    for tid in ranked:
        art = _key(artist_name(by_id[tid])) if tid in by_id else ''
        if art and counts[art] >= cap:
            rest.append(tid)
            continue
        picked.append(tid)
        if art:
            counts[art] += 1
        if len(picked) >= size:
            return picked
    return (picked + rest)[:size]


def _genre_hour_score(genre, candidates, user_taste, hour):
    profile = user_taste.hour_moods[hour % 24]
    mood_hits = [max((profile[m] for m in MOODS if in_mood(t, m)), default=0.0) for t in candidates]
    mood_avg = sum(mood_hits) / len(mood_hits) if mood_hits else 0.0
    return user_taste.genre[genre] + HOUR_MOOD_WEIGHT * mood_avg


def daily_minimum(taste):
    """Songs a Daily Mix needs: a real mix in a big library, a few in a small one."""
    return DAILY_MIN_TRACKS if len(taste.tracks) >= BIG_LIBRARY else MIN_TRACKS


def artist_name(track):
    """The track's first credited artist, as written."""
    return (track.get('artist') or '').split(';')[0].strip()


def _key(name):
    return artist_key({'artist': name})


def _artist_subtitle(tracks, by_id, lead_key=None, preferred=()):
    counts = Counter()
    names = {}
    for tid in tracks:
        t = by_id.get(tid)
        name = artist_name(t) if t else ''
        if name:
            k = _key(name)
            counts[k] += 1
            names.setdefault(k, name)
    shown = []
    seen = set()
    for k in ([lead_key] if lead_key else []) + list(preferred):
        if k and k in counts and k not in seen:
            shown.append(names[k])
            seen.add(k)
    for k, _ in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0])):
        if k not in seen:
            shown.append(names[k])
            seen.add(k)
        if len(shown) >= 3:
            break
    shown = shown[:3]
    return ', '.join(shown) + ' and more' if shown else ''


def played_together(plays, by_id):
    """{artist key: Counter(other artist key: weight)} for artists played in the same listening session, the closest
    thing to "fans of X also play Y" this library has. A session's weight is shared out so long sessions do not
    dominate; skips are ignored."""
    together = defaultdict(Counter)
    session, last = set(), None
    for play in sorted(plays, key=lambda p: p['at']) + [None]:
        if play is None or (last is not None and play['at'] - last > SESSION_GAP):
            for a in session:
                for b in session:
                    if a != b:
                        together[a][b] += 1.0 / max(1, len(session) - 1)
            session = set()
        if play is None:
            break
        heard = (
            play_weight(play['listened'], play['duration']) > 0
            if play['duration'] > 0
            else (play['listened'] or 0) >= 30
        )
        if not heard:
            continue
        track = by_id.get(play['track_id'])
        if track and artist_name(track):
            session.add(_key(artist_name(track)))
        last = play['at']
    return together


def listening_time(plays, by_id, now, days=90):
    """{artist key: how much they were really listened to lately} (play weights, so skips count for little)."""
    totals = Counter()
    for play in plays:
        track = by_id.get(play['track_id'])
        if track and artist_name(track) and now - play['at'] <= days * 86400:
            totals[_key(artist_name(track))] += max(0.0, play_weight(play['listened'], play['duration']))
    return totals


def _jaccard(a, b):
    if not a or not b:
        return 0.0
    return len(a & b) / len(a | b)


def _unused(tracks, used, by_id):
    """The tracks no earlier Daily Mix has: not the same file, and not another copy of the same song."""
    songs = {song_key(by_id[i]) for i in used if i in by_id} - {None}
    return [t for t in tracks if t['id'] not in used and song_key(t) not in songs]


def artist_mixes(taste, rng, hour, count, size, taken, used=()):
    """Daily Mixes clustered around 2-4 related artists actually played together, ordered smoothly and capped per
    artist. Returns [(seed name, tracks, subtitle)]."""
    if count <= 0:
        return []
    by_id = {t['id']: t for t in taste.tracks}
    by_artist, names = defaultdict(list), {}
    artist_genres, artist_moods = defaultdict(set), defaultdict(set)
    for t in taste.tracks:
        name = artist_name(t)
        if name:
            k = _key(name)
            by_artist[k].append(t)
            names.setdefault(k, name)
            artist_genres[k].update(track_genres(t))
            artist_moods[k].update(m for m in MOODS if in_mood(t, m))

    together = played_together(taste.plays, by_id)
    disliked = {a for a, v in taste.artist.items() if v < 0}
    mixes, featured = [], Counter()
    used_set = set(used)

    for seed, _total in listening_time(taste.plays, by_id, taste.now).most_common():
        if len(mixes) >= count:
            break
        if len(by_artist[seed]) < 3 or seed in disliked or seed in taken or featured[seed] >= 3:
            continue
        partners = [
            a for a, w in together[seed].items()
            if w > 0 and a in by_artist and a not in disliked and a != seed
            and a not in taken and featured[a] < 3
        ]
        if not partners:
            continue
        s_genres, s_moods = artist_genres[seed], artist_moods[seed]
        related_partners = []
        for other in partners:
            o_genres, o_moods = artist_genres[other], artist_moods[other]
            g_sim = _jaccard(s_genres, o_genres)
            m_sim = _jaccard(s_moods, o_moods)
            if (s_genres or s_moods) and (o_genres or o_moods) and g_sim == 0.0 and m_sim == 0.0:
                continue
            score = together[seed][other] * (1.0 + 0.6 * g_sim + 0.3 * m_sim)
            related_partners.append((score, other))
        if not related_partners:
            continue

        ranked_partners = [other for _, other in sorted(related_partners, reverse=True)]
        core = [seed] + ranked_partners[:CORE_CLUSTER_PARTNERS]
        circle = ranked_partners[CORE_CLUSTER_PARTNERS:CIRCLE_SIZE]
        pool = [t for a in core + circle for t in by_artist[a]]
        artists = set(core + circle)
        cap = max(2, int(size * ARTIST_CAP_RATIO))

        free = {t['id'] for t in _unused(taste.tracks, used_set, by_id)}   # songs no earlier list has

        def pool_capacity():
            return sum(min(cap, sum(t['id'] in free for t in by_artist[a])) for a in artists)

        blocked_artists = artists | disliked | taken | {a for a, c in featured.items() if c >= 3}
        if len(artists) < MIX_MIN_ARTISTS or pool_capacity() < size:
            cluster_genres = {g for a in core for g in artist_genres[a]}
            if cluster_genres:
                genre_extras = [
                    t for t in taste.tracks
                    if _key(artist_name(t)) not in blocked_artists
                    and any(g in cluster_genres for g in track_genres(t))
                ]
                pool += genre_extras
                artists |= {_key(artist_name(t)) for t in genre_extras if artist_name(t)}
                blocked_artists = artists | disliked | taken | {a for a, c in featured.items() if c >= 3}

        if len(artists) < MIX_MIN_ARTISTS or pool_capacity() < daily_minimum(taste):
            moods = Counter(m for a in core for t in by_artist[a] for m in MOODS if in_mood(t, m))
            liked = {m for m, _ in moods.most_common(2)}
            pool += [
                t for t in taste.tracks
                if _key(artist_name(t)) not in blocked_artists and any(in_mood(t, m) for m in liked)
            ]

        pool = _unused(pool, used_set, by_id)
        core_set = set(core[1:])
        circle_set = set(circle)
        extra_scores = {}
        for t in pool:
            ak = _key(artist_name(t))
            bonus = 0.40 if ak == seed else (0.30 if ak in core_set else (0.15 if ak in circle_set else 0.0))
            if bonus:
                extra_scores[t['id']] = bonus

        tracks = taste.pick(pool, size, rng, hour=hour, strict_cap=True, extra_scores=extra_scores,
                            explore_ratio=DAILY_EXPLORE_RATIO)
        counts = Counter(_key(artist_name(by_id[i])) for i in tracks if artist_name(by_id[i]))
        if len(tracks) < daily_minimum(taste) or len(counts) < MIX_MIN_ARTISTS:
            continue
        used_set |= set(tracks)
        featured.update(counts)
        taken.update(a for a in core if counts[a] > 0)
        subtitle = _artist_subtitle(tracks, by_id, lead_key=seed)
        mixes.append((names[seed], tracks, subtitle))
    return mixes


def discover_tracks(taste, rng, hour, size, skip=None):
    """Songs never or rarely played (>30d ago) that favour the listener's top genres."""
    unplayed = [t for t in taste.tracks if taste.is_discoverable(t) and not (skip and skip(t))]
    unplayed_ids = {t['id'] for t in unplayed}
    last_play = {}
    for p in taste.plays:
        tid = p['track_id']
        if p['at'] > last_play.get(tid, -1):
            last_play[tid] = p['at']

    rarely = []
    if len(unplayed) < size:
        for t in taste.tracks:
            tid = t['id']
            if tid in unplayed_ids or taste.play_counts.get(tid, 0) != 1 or (skip and skip(t)):
                continue
            if (taste.now - last_play.get(tid, taste.now)) / 86400 <= REWIND_AFTER_DAYS:
                continue
            if taste.is_track_disliked(t) or taste.is_group_disliked(t):
                continue
            if any(taste.genre.get(g, 0.0) > 0.0 for g in track_genres(t)):
                rarely.append(t)

    candidates = unplayed + rarely
    if not candidates:
        return []
    genre_rank = sorted((g for g, v in taste.genre.items() if v > 0.0), key=lambda g: -taste.genre[g])
    top_bonuses = {g: 0.30 - 0.04 * idx for idx, g in enumerate(genre_rank[:6])}
    extra = {}
    for t in candidates:
        bonus = (0.35 if t['id'] in unplayed_ids else 0.0)
        bonus += max((top_bonuses.get(g, 0.0) for g in track_genres(t)), default=0.0)
        if bonus:
            extra[t['id']] = bonus

    strict = len({spread_key(t) for t in candidates if spread_key(t)}) >= STRICT_CAP_ARTISTS
    return taste.pick(
        candidates, size, rng, hour=hour, reserve_explore=False,
        strict_cap=strict, artist_cap=MOOD_ARTIST_CAP, extra_scores=extra,
    )


def build(store, today, now=None, hour=None, data_dir=None, force=False):
    """Auto playlists for the day. The same day always gives the same lists."""
    now = time.time() if now is None else now
    hour = datetime.datetime.fromtimestamp(now).hour if hour is None else hour
    user_taste = Taste(store, now)
    by_id = {t['id']: t for t in user_taste.tracks}
    allowed_ids = set(by_id)
    disliked_ids = {t['id'] for t in user_taste.tracks if user_taste.is_track_disliked(t)}
    rng = random.Random(today.toordinal())
    lists = []

    # A song (or another copy of it) is in one of these lists only. They choose in this order: On Repeat and Repeat
    # Rewind (what was really played), the Daily Mixes, the mood mixes, Discover. A small library has too few songs
    # to go round, so there only the Daily Mixes keep apart.
    big = len(user_taste.tracks) >= ONE_MIX_LIBRARY
    used, used_songs = set(), set()

    def claim(ids):
        used.update(ids)
        used_songs.update({song_key(by_id[i]) for i in ids if i in by_id} - {None})

    def taken_already(t):
        return t['id'] in used or song_key(t) in used_songs

    repeat = on_repeat(
        user_taste.plays, now, SIZE, allowed=allowed_ids, disliked=disliked_ids,
        by_id=by_id, play_counts=user_taste.play_counts,
    )
    rewind = repeat_rewind(
        user_taste.plays, now, SIZE, exclude=repeat,
        allowed=allowed_ids, disliked=disliked_ids, by_id=by_id, play_counts=user_taste.play_counts,
    )
    repeats = []
    for name, tracks in (('On Repeat', repeat), ('Repeat Rewind', rewind)):
        if len(tracks) >= MIN_TRACKS:
            repeats.append({'name': name, 'kind': 'repeat', 'tracks': tracks})
            if big:
                claim(tracks)

    mixes = 0
    taken = set()
    for _seed, tracks, subtitle in artist_mixes(user_taste, rng, hour, DAILY_MIXES, SIZE, taken, used):
        mixes += 1
        claim(tracks)
        lists.append({'name': f'Daily Mix {mixes}', 'kind': 'daily', 'subtitle': subtitle, 'tracks': tracks})
        taken.update(a for a, _ in Counter(_key(artist_name(by_id[i])) for i in tracks if artist_name(by_id[i])).most_common(1))

    if mixes < DAILY_MIXES:
        by_genre = defaultdict(list)
        for t in user_taste.tracks:
            for g in track_genres(t):
                by_genre[g].append(t)
        liked_genres = [
            g for g, v in user_taste.genre.items()
            if v > 0 and len(by_genre[g]) >= MIN_TRACKS
            and len({_key(artist_name(t)) for t in by_genre[g] if artist_name(t)}) >= MIX_MIN_ARTISTS
        ]
        for genre in sorted(liked_genres, key=lambda g: -_genre_hour_score(g, by_genre[g], user_taste, hour)):
            if mixes >= DAILY_MIXES:
                break
            fresh_artists = {_key(artist_name(t)) for t in by_genre[genre] if artist_name(t)} - taken
            if len(fresh_artists) < MIX_MIN_ARTISTS:
                continue
            tracks = user_taste.pick(_unused(by_genre[genre], used, by_id), SIZE, rng, hour=hour, strict_cap=True,
                                     explore_ratio=DAILY_EXPLORE_RATIO)
            if len(tracks) < daily_minimum(user_taste):
                continue
            mixes += 1
            claim(tracks)
            taken.update(_key(artist_name(by_id[i])) for i in tracks if artist_name(by_id[i]))
            lists.append({
                'name': f'Daily Mix {mixes}',
                'kind': 'daily',
                'subtitle': _artist_subtitle(tracks, by_id),
                'tracks': tracks,
            })

    moods = []
    for mood in user_taste.moods_for_hour(hour):
        tracks = user_taste.generate(mood, SIZE, rng, hour=hour, skip=taken_already if big else None)
        if len(tracks) >= MIN_TRACKS:
            claim(tracks)
            moods.append({
                'name': mood_mix_name(mood),
                'kind': 'mood',
                'subtitle': '',
                'tracks': tracks,
            })

    discover = discover_tracks(user_taste, rng, hour, SIZE, skip=taken_already if big else None)
    # shown in the same order as before: mood mixes, Daily Mixes, the repeats, Discover
    lists = moods + lists + repeats
    lists.append({'name': 'Discover', 'kind': 'discover', 'tracks': discover})

    return [p for p in lists if len(p['tracks']) >= MIN_TRACKS]


def refresh(store, today=None, now=None, hour=None, data_dir=None, force=False):
    """Rebuilds the auto playlists when the day changed, otherwise returns the stored ones ordered by hour fit.

    Only the auto playlists table is written. The user's own playlists are never touched.
    """
    today = today or datetime.date.today()
    now = time.time() if now is None else now
    hour = datetime.datetime.fromtimestamp(now).hour if hour is None else hour
    stored = store.auto_playlists()
    expected_mood_names = {mood_mix_name(m) for m in MOODS}
    valid = (
        not force and stored
        and all(p['day'] == today.isoformat() for p in stored)
        and all(p['name'] in expected_mood_names for p in stored if p['kind'] == 'mood')
    )
    if valid:
        return _order_by_hour(stored, Taste(store, now), hour)
    store.replace_auto_playlists(today.isoformat(), build(store, today, now, hour=hour, data_dir=data_dir, force=force))
    return store.auto_playlists()
