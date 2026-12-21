"""The listening stats of both engines, on made-up libraries and optionally a copy of a real data folder."""
import json
import pathlib
import random
import sys
import tempfile
import time

from compare_common import call  # noqa: F401
import stats
from compare import made_up, same
from store import Store


def check(folder, now, label):
    store = Store(str(pathlib.Path(folder) / 'taste.db'))
    try:
        for period in ('week', 'month', 'year', 'all'):
            python = stats.period_stats(store, period, now, include_all_plays=True)
            rust = call({'call': 'stats', 'data_dir': folder, 'period': period, 'now': now, 'include_all_plays': True})
            same(rust, json.loads(json.dumps(python)), f'{label} {period}')
        for year in (1970, 2025, 2026):
            same(call({'call': 'stats', 'data_dir': folder, 'wrapped': year}), json.loads(json.dumps(stats.wrapped(store, year))),
                 f'{label} wrapped {year}')
    finally:
        store.close()


for seed in range(150):
    rng = random.Random(seed)
    songs = rng.choice([0, 1, 5, 20, 80])
    tracks, plays, now = made_up(seed, songs, rng.choice([0, 1, 10, 100, 400]) if songs else 0)
    with tempfile.TemporaryDirectory() as folder:
        store = Store(str(pathlib.Path(folder) / 'taste.db'))
        for t in tracks:
            store.upsert_track(t['id'], **{k: t[k] for k in ('title', 'artist', 'album', 'genre', 'bpm', 'rating')},
                               duration=rng.choice([None, 0, 200]))
        for p in plays:
            store.upsert_track(p['track_id'])
            store.record_play(p['track_id'], p['listened'], p['duration'], p['at'])
        if seed % 3 == 0:    # a play of a song the library no longer knows
            store.record_play('gone.mp3', 120, 200, now - 3600)
        store.close()
        pathlib.Path(folder, 'artist_aliases.tsv').write_text('Prep\tD\n', encoding='utf-8')
        check(folder, now, f'seed {seed}')
print('OK: stats for 150 made-up libraries match')
if len(sys.argv) > 1:
    check(sys.argv[1], time.time(), 'yours')
    print('OK: stats for your library match')
