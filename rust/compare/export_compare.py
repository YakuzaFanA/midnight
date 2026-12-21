"""Both engines export the same data folder; home.tsv, artist_merge.tsv and the stored playlists must be identical.

    python export_compare.py             made-up data folders
    python export_compare.py <folder>    also copies of a real Midnight data folder
"""
import datetime
import json
import os
import pathlib
import random
import shutil
import sqlite3
import sys
import tempfile
import time
from unittest import mock

from compare_common import call, engine  # noqa: F401  (engine puts Midnight's Python on the path)
import export
import library
from store import Store

SEED, RANDOM = 12345, random.Random


class Seeded(RANDOM):
    """random.Random() without a seed gets a fixed one, as the DLL's browse_seed does."""

    def __init__(self, x=None):
        super().__init__(SEED if x is None else x)


def python_export(folder, now, today, hour):
    with mock.patch('time.time', lambda: now), mock.patch('random.Random', Seeded):
        store = Store(os.path.join(folder, 'taste.db'))
        try:
            export.write_home(store, os.path.join(folder, 'plays.jsonl'), os.path.join(folder, 'home.tsv'),
                              library.read_roots(folder), today=today, hour=hour)
        finally:
            store.close()


def result(folder):
    def text(name):
        return (pathlib.Path(folder) / name).read_bytes().decode('utf-8')

    db = sqlite3.connect(os.path.join(folder, 'taste.db'))
    rows = [(n, k, d, json.loads(t), s) for n, k, d, t, s in db.execute('select * from auto_playlists order by rowid')]
    db.close()
    return text('home.tsv'), text('artist_merge.tsv'), rows


def differ(python, rust, label):
    for name, a, b in zip(('home.tsv', 'artist_merge.tsv', 'playlists'), python, rust):
        if a != b:
            x, y = (a.split('\n'), b.split('\n')) if isinstance(a, str) else (a, b)
            i = next((i for i, (p, q) in enumerate(zip(x, y)) if p != q), min(len(x), len(y)))
            sys.exit(f'{label}: {name} differs at {i} of {len(x)}/{len(y)}\n python {str(x[i:i + 1])[:300]}\n rust   {str(y[i:i + 1])[:300]}')


def check(source, now, hour, label):
    today = datetime.date.fromtimestamp(now)
    with tempfile.TemporaryDirectory() as tmp:
        one, two = os.path.join(tmp, 'py'), os.path.join(tmp, 'rs')
        shutil.copytree(source, one)
        shutil.copytree(source, two)
        # first export builds the day's lists; the second keeps them and the DJ set, ordered for another hour
        for n, (at, h) in enumerate(((now, hour), (now + 600, (hour + 7) % 24))):
            python_export(one, at, today, h)
            answer = call({'call': 'export', 'data_dir': two, 'now': at, 'today': today.isoformat(), 'hour': h, 'browse_seed': SEED})
            assert 'error' not in answer, (label, answer)
            differ(result(one), result(two), f'{label} export {n + 1}')
        return result(one)[0]


def made_up(folder, music, seed, songs, listens, artists, now):
    rng = random.Random(seed)
    names = ['Prep', '山下達郎', 'Tatsuro Yamashita', 'A & B', 'Zed feat. Q', 'X;Y', 'Kingo Hamada'] + [f'Artist {i}' for i in range(artists)]
    genres = ['City Pop', 'Soul; R&B', 'Hip-Hop/Rap', 'Rock', 'Jazz', 'Ambient', 'Pop', 'Blues, Ballad', 'Metal', 'Indie Pop', '', None]
    os.makedirs(os.path.join(folder, 'lyrics'))
    store = Store(os.path.join(folder, 'taste.db'))
    ids = []
    for i in range(songs):
        track_id = os.path.join(music, f'{seed}-{i}{rng.choice([".flac", ".mp3"])}')
        if rng.random() < 0.95:
            pathlib.Path(track_id).touch()   # the rest are songs that were deleted
        ids.append(track_id)
        store.upsert_track(track_id, title=rng.choice([f'Song {rng.randrange(songs)}', 'Alone', 'Stay (Live)', 'Stay', None]),
                           artist=rng.choice(names), album=rng.choice(['One', 'One (2020 Remaster)', 'Ｔｗｏ', f'Album {rng.randrange(30)}', None]),
                           genre=rng.choice(genres), bpm=rng.choice([None, 0, 70.4, 95, 118, 126, 160]),
                           duration=rng.choice([None, 0, 180.7, 181.5, 240]), rating=rng.choice([None] * 15 + [1, 3, 4, 5]),
                           art=rng.choice([None, 'C:\\art\\a.jpg']))
    favourites = ids[:max(3, songs // 4)]
    at = now - rng.uniform(40, 120) * 86400
    for _ in range(listens):
        at += rng.choice([20, 200, 200, 200, 4000, 40000, 200000])
        if at > now:
            at = now - rng.uniform(0, 120) * 86400
        store.record_play(rng.choice(favourites if rng.random() < 0.7 else ids), rng.choice([0, 3, 12, 31, 150, 180, 200]), 200, at=at)
    store.close()
    lines = lambda name, rows: (pathlib.Path(folder) / name).write_text('\n'.join(rows) + '\n', encoding='utf-8')  # noqa: E731
    if rng.random() < 0.7:
        lines('music_dirs.txt', ['# mine', music])
    lines('likes.txt', rng.sample(ids, min(5, len(ids))))
    lines('artist_aliases.tsv', ['Kingo Hamada\tArtist 1', 'Artist 1\tArtist 2'])
    lines('feelings.json', [json.dumps({os.path.normcase(i): rng.choice(['love', 'heartbreak', 'neutral']) for i in ids[::4]})])
    words = pathlib.Path(folder) / 'lyrics' / 'a.lrc'
    words.write_text('\n'.join('[00:01.00]goodbye my tears' for _ in range(12)), encoding='utf-8')
    lines(os.path.join('lyrics', 'index.tsv'), [f'{i}\t{words}' for i in ids[1::9]])


if __name__ == '__main__':
    now = datetime.datetime(2026, 12, 20, 15, 0).timestamp()
    started, shown = time.time(), 0
    sizes = [(0, 0, 1), (1, 3, 1), (8, 30, 3), (40, 200, 5), (120, 600, 10), (250, 900, 25), (320, 1500, 30), (600, 3000, 60)]
    for seed in range(48):
        songs, listens, artists = sizes[seed % len(sizes)]
        with tempfile.TemporaryDirectory() as tmp:
            folder, music = os.path.join(tmp, 'data'), os.path.join(tmp, 'music')
            os.makedirs(music)
            os.makedirs(folder)
            os.rmdir(folder)
            made_up(folder, music, seed, songs, listens if songs else 0, artists, now)
            shown += check(folder, now, seed % 24, f'seed {seed} ({songs} songs)').count('\nT\t')
    print(f'OK: 48 made-up data folders export identically, twice each ({shown} song rows) in {time.time() - started:.0f} s')

    if len(sys.argv) > 1:
        for days, hour in ((0, 8), (1, 15), (2, 21), (3, 2), (30, 12), (90, 19)):
            text = check(sys.argv[1], time.time() + days * 86400, hour, f'your library, {days} days on')
        kinds = [line.split('\t')[1] for line in text.split('\n') if line.startswith('P\t')]
        print(f'OK: your library exports identically on 6 days ({len(kinds)} lists, {sum(k.startswith("Daily") for k in kinds)} Daily Mixes on the last)')
