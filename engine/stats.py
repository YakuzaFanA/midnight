"""Offline listening statistics and yearly wrapped summaries from the SQLite store.

    python engine/stats.py --period week
    python engine/stats.py --period month
    python engine/stats.py --period year
    python engine/stats.py --period all
    python engine/stats.py --wrapped 2026
"""
import argparse
import datetime
import json
import os
import sys
import time
from collections import Counter, defaultdict

import names
from datafile import data_dir
from store import Store
from taste import STREAM_SECONDS, artist_key, song_key, track_genres, track_preference

DAY = 86400
SKIP_SECONDS = STREAM_SECONDS
PERIOD_DAYS = {'week': 7, 'month': 30, 'year': 365, 'all': None}
TOP_ARTISTS = 10
TOP_SONGS = 10
TOP_GENRES = 5
TOP_SKIPPED = 5
WEEKDAYS = ('Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday', 'Sunday')
MONTHS = (
    'January', 'February', 'March', 'April', 'May', 'June',
    'July', 'August', 'September', 'October', 'November', 'December',
)


def _play_stats(play, track):
    """Seconds heard and whether the listener stopped before 30 seconds or the song's end, whichever comes first."""
    listened = max(0.0, float(play.get('listened') or 0.0))
    duration = float(play.get('duration') or 0.0)
    if duration <= 0.0 and track:
        duration = float(track.get('duration') or 0.0)
    if duration > 0:
        return min(listened, duration), listened < min(SKIP_SECONDS, duration)
    return listened, listened < SKIP_SECONDS


def listened_seconds(play, track=None):
    """Actual seconds heard for one play, capped at the track length when known."""
    return _play_stats(play, track)[0]


def is_skip(play, track=None):
    return _play_stats(play, track)[1]


def period_bounds(period, now=None):
    """(start, end) unix timestamps for a rolling period, or (None, end) for all time."""
    if period not in PERIOD_DAYS:
        raise ValueError(f'unknown period: {period!r}')
    days = PERIOD_DAYS[period]
    if days is None:
        return None, now
    end = time.time() if now is None else now
    return end - days * DAY, end


def year_bounds(year):
    """(start, end) local-time unix timestamps covering calendar year [Jan 1, next Jan 1)."""
    if not isinstance(year, int) or isinstance(year, bool) or not 1970 <= year <= 2999:
        raise ValueError(f'invalid year: {year!r}')
    try:
        start = datetime.datetime(year, 1, 1).timestamp()
    except (OSError, OverflowError, ValueError):
        start = 0.0
    end = datetime.datetime(year + 1, 1, 1).timestamp()
    return start, end


def longest_streak(dates):
    """Longest run of consecutive calendar days in dates."""
    ordered = sorted({d.toordinal() for d in dates})
    if not ordered:
        return 0
    best = current = 1
    for prev, cur in zip(ordered, ordered[1:]):
        if cur - prev == 1:
            current += 1
            if current > best:
                best = current
        else:
            current = 1
    return best


def _filter_plays(plays, start, end, inclusive_end=True):
    out = []
    for p in plays:
        at = p['at']
        if start is not None and at < start:
            continue
        if end is not None and (at > end if inclusive_end else at >= end):
            continue
        out.append(p)
    return out


def _pick_track(tracks, counts):
    return max(
        tracks,
        key=lambda t: (track_preference(t, counts), -len(t.get('title') or ''), t.get('id') or ''),
    )


def _pick_artist_name(names, fallback):
    if not names:
        return fallback
    return max(
        names,
        key=lambda n: ('(' not in n and '[' not in n, names[n], any(c.isupper() for c in n), -len(n), n),
    )


def _minutes(seconds):
    return round(seconds / 60.0, 1)


def _analyze(tracks, plays, folder=None):
    by_id = {t['id']: t for t in tracks}
    total_seconds = 0.0
    play_count = 0
    skip_count = 0

    song_seconds = defaultdict(float)
    song_plays = Counter()
    song_tracks = defaultdict(dict)
    song_track_plays = Counter()

    skip_counts = Counter()
    skip_tracks = defaultdict(dict)
    skip_track_counts = Counter()

    artist_seconds = defaultdict(float)
    artist_plays = Counter()
    artist_names = defaultdict(Counter)

    genre_seconds = defaultdict(float)
    genre_plays = Counter()

    hour_seconds = defaultdict(float)
    hour_plays = Counter()
    weekday_seconds = defaultdict(float)
    weekday_plays = Counter()
    month_seconds = defaultdict(float)
    month_plays = Counter()
    days = set()

    aliases = names.artist_aliases(tracks, folder)
    for p in plays:
        tid = p['track_id']
        track = by_id.get(tid) or {'id': tid}
        secs, skipped = _play_stats(p, track)
        skey = song_key(track) or tid
        if skipped:
            skip_count += 1
            skip_counts[skey] += 1
            skip_tracks[skey][tid] = track
            skip_track_counts[tid] += 1
            continue

        total_seconds += secs
        play_count += 1
        song_seconds[skey] += secs
        song_plays[skey] += 1
        song_tracks[skey][tid] = track
        song_track_plays[tid] += 1

        akey = artist_key(track)
        akey = aliases.get(akey, akey)
        if akey:
            artist_seconds[akey] += secs
            artist_plays[akey] += 1
            primary = (track.get('artist') or '').split(';')[0].strip()
            if primary:
                artist_names[akey][primary] += 1

        for g in track_genres(track):
            genre_seconds[g] += secs
            genre_plays[g] += 1

        dt = datetime.datetime.fromtimestamp(p['at'])
        hour_seconds[dt.hour] += secs
        hour_plays[dt.hour] += 1
        weekday_seconds[dt.weekday()] += secs
        weekday_plays[dt.weekday()] += 1
        month_seconds[dt.month] += secs
        month_plays[dt.month] += 1
        days.add(dt.date())

    top_artists = [
        {
            'artist': _pick_artist_name(artist_names[k], k),
            'minutes': _minutes(artist_seconds[k]),
            'plays': artist_plays[k],
        }
        for k in sorted(artist_seconds, key=lambda k: (-artist_plays[k], -artist_seconds[k], k))[:TOP_ARTISTS]
    ]

    song_entries = []
    for k, count in song_plays.items():
        rep = _pick_track(song_tracks[k].values(), song_track_plays)
        song_entries.append((
            (-count, -song_seconds[k], (rep.get('title') or '').lower(), rep['id']),
            {
                'track_id': rep['id'],
                'title': (rep.get('title') or '').strip(),
                'artist': (rep.get('artist') or '').strip(),
                'plays': count,
                'minutes': _minutes(song_seconds[k]),
            },
        ))
    song_entries.sort(key=lambda item: item[0])
    top_songs = [entry for _, entry in song_entries[:TOP_SONGS]]

    top_genres = [
        {'genre': g, 'minutes': _minutes(genre_seconds[g]), 'plays': genre_plays[g]}
        for g in sorted(genre_seconds, key=lambda g: (-genre_plays[g], -genre_seconds[g], g))[:TOP_GENRES]
    ]

    skip_entries = []
    for k, count in skip_counts.items():
        rep = _pick_track(skip_tracks[k].values(), skip_track_counts)
        skip_entries.append((
            (-count, (rep.get('title') or '').lower(), rep['id']),
            {
                'track_id': rep['id'],
                'title': (rep.get('title') or '').strip(),
                'artist': (rep.get('artist') or '').strip(),
                'skips': count,
            },
        ))
    skip_entries.sort(key=lambda item: item[0])
    most_skipped = [entry for _, entry in skip_entries[:TOP_SKIPPED]]

    busiest_hour = (
        min(hour_seconds, key=lambda h: (-hour_seconds[h], -hour_plays[h], h))
        if hour_seconds else None
    )
    busiest_weekday = (
        WEEKDAYS[min(weekday_seconds, key=lambda w: (-weekday_seconds[w], -weekday_plays[w], w))]
        if weekday_seconds else None
    )
    busiest_month = (
        MONTHS[min(month_seconds, key=lambda m: (-month_seconds[m], -month_plays[m], m)) - 1]
        if month_seconds else None
    )

    return {
        'total_minutes': _minutes(total_seconds),
        'plays': play_count,
        'skips': skip_count,
        'distinct_songs': len(song_plays),
        'top_artists': top_artists,
        'top_songs': top_songs,
        'top_genres': top_genres,
        'busiest_hour': busiest_hour,
        'busiest_weekday': busiest_weekday,
        'longest_streak_days': longest_streak(days),
        'most_skipped': most_skipped,
        '_listening_days': len(days),
        '_busiest_month': busiest_month,
    }


def summarize(tracks, plays, folder=None):
    """Listening stats computed from tracks and an already-filtered list of plays."""
    data = _analyze(tracks, plays, folder)
    return {k: v for k, v in data.items() if not k.startswith('_')}


def _folder(store):
    """The data folder (where the owner's artist_aliases.tsv lives), or None for an in-memory store."""
    return None if store.path == ':memory:' else os.path.dirname(os.path.abspath(store.path))


def period_stats(store, period='week', now=None, *, include_all_plays=False):
    """Listening stats for a rolling period ('week', 'month', 'year', 'all')."""
    start, end = period_bounds(period, now)
    plays = store.plays()
    tracks = store.tracks()
    result = {'period': period}
    result.update(summarize(tracks, _filter_plays(plays, start, end, inclusive_end=True), _folder(store)))
    if include_all_plays:
        if start is None and end is None:
            result['all_plays'] = result['plays']
        else:
            by_id = {t['id']: t for t in tracks}
            result['all_plays'] = sum(not is_skip(p, by_id.get(p['track_id'])) for p in plays)
    return result


def wrapped(store, year):
    """Plain-number wrapped summary for one calendar year."""
    start, end = year_bounds(year)
    plays = _filter_plays(store.plays(), start, end, inclusive_end=False)
    data = _analyze(store.tracks(), plays, _folder(store))
    return {
        'year': year,
        'total_minutes': data['total_minutes'],
        'plays': data['plays'],
        'distinct_songs': data['distinct_songs'],
        'listening_days': data['_listening_days'],
        'top_song': data['top_songs'][0] if data['top_songs'] else None,
        'top_artist': data['top_artists'][0] if data['top_artists'] else None,
        'top_genre': data['top_genres'][0] if data['top_genres'] else None,
        'longest_streak_days': data['longest_streak_days'],
        'busiest_hour': data['busiest_hour'],
        'busiest_weekday': data['busiest_weekday'],
        'busiest_month': data['_busiest_month'],
    }


def print_tsv(output):
    print('summary', *(output[key] for key in ('all_plays', 'total_minutes', 'plays', 'skips', 'distinct_songs')), sep='\t')
    for kind, key in (('artist', 'artist'), ('song', 'title'), ('genre', 'genre')):
        for row in output[f'top_{kind}s']:
            name = row[key]
            if kind == 'song':
                name = name or os.path.basename(row['track_id']) or 'Unknown song'
                if row['artist']:
                    name += ' · ' + row['artist']
            print(kind, row['plays'], ' '.join(name.split()), sep='\t')


def main(argv=None):
    parser = argparse.ArgumentParser(description='Print Midnight listening stats as JSON.')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--period', choices=tuple(PERIOD_DAYS), help='Rolling period: week, month, year, or all.')
    group.add_argument('--wrapped', type=int, metavar='YEAR', help='Calendar-year wrapped summary.')
    parser.add_argument('--tsv', action='store_true', help='Print rolling-period totals and rankings for Midnight desktop.')
    args = parser.parse_args(argv)
    if args.tsv and args.wrapped is not None:
        parser.error('--tsv requires a rolling period')
    if args.period is None and args.wrapped is None:
        args.period = 'week'

    db_path = os.path.join(data_dir(), 'taste.db')
    store = Store(db_path) if os.path.isfile(db_path) else Store()
    try:
        output = (wrapped(store, args.wrapped) if args.wrapped is not None
                  else period_stats(store, args.period, include_all_plays=args.tsv))
    except ValueError as err:
        print(str(err), file=sys.stderr)
        return 2
    finally:
        store.close()

    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    if args.tsv:
        print_tsv(output)
    else:
        print(json.dumps(output, ensure_ascii=False, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
