import argparse
import datetime
import hashlib
import json
import math
import os
from collections import defaultdict

import sync
import taste


def _is_full_play(play):
    duration = float(play.get('duration') or 0)
    listened = float(play.get('listened') or 0)
    return duration > 0 and listened / duration >= taste.FINISH_RATIO


def _play_weight_v1(listened, duration):
    if duration <= 0:
        return 0.0
    if listened < min(30, duration):
        return -1.0
    return 1.0 if listened / duration >= 0.8 else 0.4


def _score_v1(tracks, plays, now, hour=None):
    sums = defaultdict(float)
    for p in plays:
        age_days = max(0.0, (now - p['at']) / 86400)
        sums[p['track_id']] += _play_weight_v1(p['listened'], p['duration']) * 0.5 ** (age_days / 30)
    track_aff = {}
    for t in tracks:
        total = sums.get(t['id'])
        if total is None and t.get('rating') is None:
            continue
        val = min(total or 0.0, 4.0) + ((t['rating'] - 3) * 2.0 if t.get('rating') is not None else 0.0)
        track_aff[t['id']] = math.tanh(val / 2)

    def group_avg(key):
        groups = defaultdict(list)
        for t in tracks:
            if t['id'] in track_aff and t.get(key):
                groups[t[key].lower()].append(track_aff[t['id']])
        return {k: sum(v) / len(v) for k, v in groups.items()}

    artist_aff = group_avg('artist')
    genre_aff = group_avg('genre')
    return {
        t['id']: (
            0.6 * track_aff.get(t['id'], 0.0)
            + 0.25 * artist_aff.get((t.get('artist') or '').lower(), 0.0)
            + 0.15 * genre_aff.get((t.get('genre') or '').lower(), 0.0)
            + (0.1 if t['id'] not in track_aff else 0.0)
        )
        for t in tracks
    }


class _ReplayStore:
    def __init__(self, tracks, plays):
        self._tracks = tracks
        self._plays = plays

    def tracks(self):
        return self._tracks

    def plays(self):
        return self._plays


def _score_v2(tracks, plays, now, hour=None):
    user_taste = taste.Taste(_ReplayStore(tracks, plays), now=now)
    return {t['id']: user_taste.score(t, hour=hour) for t in tracks}


SCORERS = {
    'old_v1': _score_v1,
    'new_v2': _score_v2,
}


def load_plays(path):
    """Read valid play events from plays.jsonl sorted chronologically."""
    plays = []
    with open(path, encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                raw = json.loads(line)
                track_id = raw['path']
                listened = float(raw['listened'])
                duration = float(raw['duration'])
                at = float(raw.get('at') or 0)
            except (ValueError, KeyError, TypeError):
                continue
            if not isinstance(track_id, str) or not track_id.strip():
                continue
            if not (math.isfinite(listened) and math.isfinite(duration) and math.isfinite(at)):
                continue
            if listened < 0 or duration < 0:
                continue
            plays.append({
                'path': track_id,
                'title': raw.get('title') or '',
                'artist': raw.get('artist') or '',
                'album': raw.get('album') or '',
                'genre': raw.get('genre') or '',
                'bpm': float(raw['bpm']) if raw.get('bpm') and float(raw['bpm']) > 0 else 0.0,
                'duration': duration,
                'listened': listened,
                'at': at,
            })
    plays.sort(key=lambda p: p['at'])
    return plays


def build_catalog(plays):
    """Build deterministic hash-ordered track catalog from plays without rating or play leakage."""
    by_id = {}
    for p in plays:
        tid = p['path']
        tr = by_id.setdefault(tid, {
            'id': tid, 'title': '', 'artist': '', 'album': '', 'genre': '',
            'bpm': 0.0, 'duration': 0.0, 'rating': None, 'mood': None,
        })
        for field in ('title', 'artist', 'album', 'genre'):
            if p.get(field):
                tr[field] = p[field]
        if p.get('bpm', 0) > 0:
            tr['bpm'] = p['bpm']
        if p.get('duration', 0) > 0:
            tr['duration'] = p['duration']
    return sorted(by_id.values(), key=lambda t: hashlib.sha256(t['id'].encode('utf-8')).hexdigest())


def evaluate(plays, cutoffs=(5, 10, 20, 30), scorers=None):
    """Replay plays in time order and return hit rates at each N against the next full play."""
    scorers = scorers or SCORERS
    catalog = build_catalog(plays)
    results = {name: {'hits': {n: 0 for n in cutoffs}, 'trials': 0, 'reciprocal_rank_sum': 0.0} for name in scorers}
    history = []

    for play in plays:
        if _is_full_play(play):
            now = play['at']
            hour = datetime.datetime.fromtimestamp(now).hour
            for name, fn in scorers.items():
                scores = fn(catalog, history, now, hour)
                ranked = [t['id'] for t in sorted(catalog, key=lambda t: scores[t['id']], reverse=True)]
                rank = ranked.index(play['path']) + 1
                results[name]['trials'] += 1
                results[name]['reciprocal_rank_sum'] += 1.0 / rank
                for n in cutoffs:
                    if rank <= n:
                        results[name]['hits'][n] += 1
        history.append({
            'track_id': play['path'],
            'at': play['at'],
            'listened': play['listened'],
            'duration': play['duration'],
        })

    for stats in results.values():
        trials = stats['trials']
        stats['rates'] = {n: (stats['hits'][n] / trials if trials else 0.0) for n in cutoffs}
        stats['mrr'] = stats['reciprocal_rank_sum'] / trials if trials else 0.0
    return {'events': len(plays), 'tracks': len(catalog), 'cutoffs': list(cutoffs), 'versions': results}


def main():
    parser = argparse.ArgumentParser(description='Offline replay evaluation of taste scoring on plays.jsonl')
    parser.add_argument('plays_path', nargs='?', default=os.path.join(sync.data_dir(), 'plays.jsonl'))
    args = parser.parse_args()

    plays = load_plays(args.plays_path)
    report = evaluate(plays)
    print(f"Events: {report['events']}, Unique tracks: {report['tracks']}, Full plays evaluated: {next(iter(report['versions'].values()))['trials']}")
    for name, stats in report['versions'].items():
        parts = [f"top-{n}: {stats['hits'][n]}/{stats['trials']} ({stats['rates'][n]:.1%})" for n in report['cutoffs']]
        print(f"{name}: " + ', '.join(parts) + f", MRR: {stats['mrr']:.3f}")


if __name__ == '__main__':
    main()
