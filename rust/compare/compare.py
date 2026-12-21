"""Checks the DLL gives the same answers as Midnight's Python. Run after: cargo build --release

    python compare.py             made-up libraries
    python compare.py <folder>    also a COPY of a real Midnight data folder

export_compare.py does the same for the lists written to home.tsv.
"""
import ctypes
import json
import math
import pathlib
import random
import sys
import time

here = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent.parent / 'Midnight-preAlpha' / 'aimp-spotify-wt-audio' / 'engine'))
import taste  # noqa: E402

dll = ctypes.CDLL(str(here.parent / 'target' / 'release' / 'midnight_taste.dll'))
dll.mt_call.argtypes, dll.mt_call.restype = [ctypes.c_char_p], ctypes.c_void_p
dll.mt_free.argtypes = [ctypes.c_void_p]


def call(request):
    pointer = dll.mt_call(json.dumps(request).encode())
    answer = json.loads(ctypes.string_at(pointer))
    dll.mt_free(pointer)
    return answer


def same(rust, python, where):
    if isinstance(python, float) or (isinstance(rust, float) and isinstance(python, int)):
        assert rust is not None and math.isclose(rust, python, rel_tol=1e-12, abs_tol=1e-12), (where, rust, python)
    elif isinstance(python, dict):
        assert isinstance(rust, dict) and rust.keys() == python.keys(), (where, set(rust) ^ set(python))
        for key in python:
            same(rust[key], python[key], f'{where}/{key}')
    elif isinstance(python, (list, tuple)):
        assert isinstance(rust, list) and len(rust) == len(python), (where, rust, python)
        for i, (a, b) in enumerate(zip(rust, python)):
            same(a, b, f'{where}[{i}]')
    else:
        assert rust == python, (where, rust, python)


class Store:
    def __init__(self, tracks, plays):
        self._tracks, self._plays = tracks, plays

    def tracks(self):
        return [dict(t) for t in self._tracks]

    def plays(self):
        return [dict(p) for p in self._plays]


def check(tracks, plays, now, hour, size, seed, label):
    py = taste.Taste(Store(tracks, plays), now=now)
    rust = call({'call': 'taste', 'tracks': tracks, 'plays': plays, 'now': now, 'hour': hour, 'size': size, 'seed': seed})
    assert 'error' not in rust, rust
    per_track = {t['id']: {
        'score': py.score(t, hour=hour),
        'moods': [m for m in taste.MOODS if taste.in_mood(t, m)],
        'artist_key': taste.artist_key(t),
        'spread_key': taste.spread_key(t),
        'song_key': taste.song_key(t),
        'discoverable': py.is_discoverable(t),
    } for t in py.tracks}
    expected = {
        'track': dict(py.track), 'artist': py.artist, 'genre': py.genre, 'streaked': sorted(py.skip_streaked),
        'hour_moods': [py.hour_moods[h] for h in range(24)], 'moods_for_hour': [list(py.moods_for_hour(h)) for h in range(24)],
        'genre_priors': py.genre_priors, 'preferred_bpm': py.preferred_bpm, 'hour_bpm': [py.hour_bpm[h] for h in range(24)],
        'tracks': per_track,
        'mixes': {m: py.generate(m, size, random.Random(seed), hour=hour) for m in taste.MOODS},
        'picked': py.pick(py.tracks, size, random.Random(seed), hour=hour),
    }
    rust['streaked'] = sorted(rust['streaked'])
    for key, value in expected.items():
        same(rust[key], value, f'{label}:{key}')
    return sum(len(v) for v in expected['mixes'].values()) + len(expected['picked'])


TITLES = ['Alone', 'Stay', 'Stay (Live)', 'Stand Alone (Version)', 'Acoustic Love', 'プラスティック・ラブ', "Don't Cry", 'Don’t Cry',
          'Re-Start', 'Re Start', 'Gone', 'Night_Drive', '...', '(Intro)', '', None, 'Piano Ballad', 'Song_(Vocals)', 'Beat (Drums)']
ARTISTS = ['Prep', 'PREP ', '山下達郎', 'Tatsuro Yamashita (山下達郎)', 'A & B', 'A, C', 'Zed feat. Q', 'Featherweight', 'Zed Feat Q',
           'X;Y', '(only brackets)', 'Kingo Hamada', 'D', 'E', 'F', '', None]
GENRES = ['City Pop', 'Soul; R&B', 'Hip-Hop/Rap', 'électronique', 'jpop', 'Rock', 'Soft Rock', 'Post-Rock', 'Jazz', 'Ambient',
          'Pop', 'Dance Pop', 'Blues, Ballad', 'Metal', 'Bosses', 'Video Game Music', 'Popcorn', 'Love Songs', '', None]


def made_up(seed, songs, listens):
    rng = random.Random(seed)
    now = 1_790_000_000.0
    tracks = []
    for i in range(songs):
        folder = rng.choice(['C:\\Music\\a', 'C:\\Music\\b', 'C:\\Music\\Zelda Ocarina of Time' if rng.random() < 0.3 else 'D:/x'])
        track = {'id': f'{folder}\\{i}{rng.choice([".flac", ".mp3", ".FLAC"])}', 'title': rng.choice(TITLES),
                 'artist': rng.choice(ARTISTS), 'album': rng.choice(['Album', 'Album (Deluxe)', 'Other -', '', None]),
                 'genre': rng.choice(GENRES), 'bpm': rng.choice([None, 0, 70, 95, 104, 118, 126, 140, rng.uniform(50, 210)]),
                 'rating': rng.choice([None] * 12 + [1, 2, 3, 4, 5]),
                 'mood': rng.choice([None] * 15 + ['calm', 'Workout ', '']),
                 'feeling': rng.choice([None] * 6 + ['heartbreak', 'love', 'neutral'])}
        if track['feeling'] is None:
            del track['feeling']
        tracks.append(track)
    plays, at = [], now - rng.uniform(1, 60) * 86400
    for _ in range(listens):
        at += rng.choice([5, 20, 35, 200, 4000, 90000]) if at < now else -rng.uniform(0, 30) * 86400
        duration = rng.choice([0, 25, 180, 240.5])
        plays.append({'track_id': rng.choice(tracks[:max(3, songs // 3)])['id'] if rng.random() < 0.95 else 'gone.mp3',
                      'at': at, 'listened': rng.choice([0, 3, 9.9, 10, 29, 30, 100, duration * 0.8, duration]), 'duration': duration})
    return tracks, plays, now


if __name__ == '__main__':
    started, lists = time.time(), 0
    for seed in range(300):
        rng = random.Random(seed)
        songs = rng.choice([0, 1, 2, 5, 12, 40, 90])
        tracks, plays, now = made_up(seed, songs, rng.choice([0, 1, 8, 19, 20, 60, 300]) if songs else 0)
        lists += check(tracks, plays, now, rng.choice([None, 0, 7, 13, 19, 23]), rng.choice([1, 3, 10, 30]), seed, f'seed {seed}')
    print(f'OK: 300 made-up libraries match ({lists} listed songs compared) in {time.time() - started:.0f} s')

    CUES = list(taste.HEARTBREAK_CUES + taste.LOVE_CUES) + ['the sun', 'scry', 'pained', 'honeycomb', '君の', '[Chorus]', 'É']
    rng = random.Random(2)
    texts = ['\n'.join(' '.join(rng.choice(CUES) for _ in range(rng.randint(1, 3))) for _ in range(rng.randint(0, 30))) for _ in range(3000)]
    same(call({'call': 'lyric_feeling', 'texts': texts}), [taste.lyric_feeling(t) for t in texts], 'lyrics')
    print(f'OK: {len(texts)} made-up lyrics match')

    assert 'error' in call({'call': 'nope'}) and 'error' in call({'call': 'taste'})
    print('OK: bad requests answer with an error')

    if len(sys.argv) > 1:
        from store import Store as Real
        real = Real(str(pathlib.Path(sys.argv[1]) / 'taste.db'))
        keys = ('id', 'title', 'artist', 'album', 'genre', 'bpm', 'rating', 'mood')
        tracks = [{k: t.get(k) for k in keys} for t in real.tracks()]
        plays = real.plays()
        now = time.time()
        for hour in (None, 8, 15, 20, 2):
            check(tracks, plays, now, hour, 50, 1, f'real hour {hour}')
        print(f'OK: your library ({len(tracks)} songs, {len(plays)} plays) matches at 5 hours of the day')
