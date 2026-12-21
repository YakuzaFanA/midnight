"""Both engines import the same logs and scan the same music; the database must hold the same things afterwards.

    python scan_compare.py [folder of real songs]   (the songs are copied, never changed)
"""
import json
import os
import pathlib
import random
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time

from compare_common import call, engine  # noqa: F401
import art
import bpm
import library
import likes
from ingest import ingest
from store import Store


def python_sync(folder):
    store = Store(os.path.join(folder, 'taste.db'))
    try:
        ingest(store, os.path.join(folder, 'plays.jsonl'))
        likes.ingest(store, os.path.join(folder, 'likes.jsonl'))
        library.scan(store, library.read_roots(folder))
        likes.apply_hearts(store, os.path.join(folder, 'likes.txt'))
        bpm.scan(store, limit=120)
        art.scan(store, os.path.join(folder, 'art'), limit=120)
    finally:
        store.close()


def dump(folder):
    db = sqlite3.connect(os.path.join(folder, 'taste.db'))
    out = {table: sorted(db.execute(f'select * from {table}').fetchall(), key=repr) for table in ('tracks', 'plays', 'meta')}
    db.close()
    # each engine keeps covers in its own data folder, and notes under which name a song's cover was tried
    here = lambda v: v.replace(os.path.join(folder, 'art'), '<art>') if isinstance(v, str) else v  # noqa: E731
    out = {table: sorted((tuple(map(here, row)) for row in rows), key=repr) for table, rows in out.items()}
    pictures = os.path.join(folder, 'art')
    out['pictures'] = sorted(os.listdir(pictures)) if os.path.isdir(pictures) else []
    # a play with no usable date is stamped with the clock, which the two runs read a moment apart
    out['plays'] = sorted(((i, 'now' if abs(at - time.time()) < 900 else at, *rest) for i, at, *rest in out['plays']), key=repr)
    return out


def check(one, two, label):
    python_sync(one)
    answer = call({'call': 'sync', 'data_dir': two})
    assert 'error' not in answer, (label, answer)
    a, b = dump(one), dump(two)
    for table in a:
        if a[table] != b[table]:
            only = lambda x, y: [r for r in x[table] if r not in y[table]][:3]  # noqa: E731
            sys.exit(f'{label}: {table} differs ({len(a[table])}/{len(b[table])})\n python only {only(a, b)}\n rust only   {only(b, a)}')
    return a


def picture(path, colour):
    subprocess.run([bpm.find_ffmpeg(), '-v', 'error', '-y', '-f', 'lavfi', '-i', f'color=c={colour}:s=300x200', '-frames:v', '1', path], check=True)


def embed(path, colour):
    """An mp3 with a cover inside."""
    cover = path + '.png'
    picture(cover, colour)
    subprocess.run([bpm.find_ffmpeg(), '-v', 'error', '-y', '-f', 'lavfi', '-i', 'sine=d=3', '-i', cover, '-map', '0', '-map', '1',
                    '-metadata', 'album=Own', '-disposition:v', 'attached_pic', path], check=True)
    os.remove(cover)


def song(path, seconds, beat, **tags):
    """A short file with a click every 60/beat seconds, so there is a tempo to find."""
    meta = [x for k, v in tags.items() for x in ('-metadata', f'{k}={v}')]
    subprocess.run([bpm.find_ffmpeg(), '-v', 'error', '-y', '-f', 'lavfi', '-i',
                    f"aevalsrc=sin(2*PI*440*t)*lt(mod(t\\,{60 / beat})\\,0.05):d={seconds}:s=22050", *meta, path], check=True)


def play_lines(paths, rng, now):
    rows = []
    for i in range(300):
        path = rng.choice(paths + ['C:\\gone\\x.mp3'])
        row = {'path': path, 'listened': rng.choice([0, 3, 40, 200.5, '12', -1, None, 'x']), 'duration': rng.choice([0, 200, 240.25]),
               'at': rng.choice([now - i * 100, now - i, -5, 4e10, 'nan', '1700000000'])}
        if rng.random() < 0.5:
            row.update(title=rng.choice(['T', '', 'ü 曲']), artist='A', genre=rng.choice(['Pop', None]), bpm=rng.choice([0, 100, '99.5', 'x']))
        rows.append(json.dumps(row))
    rows += ['{broken', '[]', '"text"', json.dumps({'path': '  ', 'listened': 1, 'duration': 1})]
    rng.shuffle(rows)
    return rows


def like_lines(paths, rng):
    return [json.dumps({'path': rng.choice(paths + ['D:\\liked-only.mp3']), 'rating': rng.choice([5, 1, 0, -1, None, '4', 'x'])}) for _ in range(40)]


def append(folder, name, text):
    with open(os.path.join(folder, name), 'ab') as f:
        f.write(text.encode('utf-8'))


def main():
    now = 1_790_000_000
    with tempfile.TemporaryDirectory() as tmp:
        music, one, two = (os.path.join(tmp, n) for n in ('music', 'py', 'rs'))
        for d in (os.path.join(music, 'b', 'deep'), os.path.join(music, 'a'), one, two):
            os.makedirs(d)
        rng = random.Random(3)
        paths = []
        for i, (sub, ext) in enumerate([('a', 'mp3'), ('a', 'flac'), ('b', 'ogg'), ('b\\deep', 'wav'), ('', 'm4a'), ('', 'FLAC')] * 2):
            path = os.path.join(music, sub, f'{i} song.{ext}')
            tags = {} if i % 4 == 0 else {'title': f' Title {i} ', 'artist': '山下達郎', 'album': 'Al', 'genre': 'City Pop'}
            song(path, 40 if i % 5 else 5, 90 + 7 * i, **tags)
            paths.append(path)
        pathlib.Path(music, 'a', 'broken.mp3').write_bytes(b'not audio')
        pathlib.Path(music, 'a', 'note.txt').write_text('x')
        embed(os.path.join(music, 'a', 'with cover.mp3'), 'red')
        for folder_name, albums, image in (('one album', ('Same', 'Same'), 'cover.jpg'), ('two albums', ('X', 'Y'), 'folder.png'),
                                           ("it's", ('Same', 'Same'), 'Folder.JPG')):
            where = os.path.join(music, folder_name)
            os.makedirs(where)
            for n, album in enumerate(albums):
                song(os.path.join(where, f'{n}.mp3'), 3, 100, album=album)
            picture(os.path.join(where, image), 'blue')
        for folder in (one, two):
            pathlib.Path(folder, 'music_dirs.txt').write_text(f'﻿# mine\n{music}\n', encoding='utf-8')
        first, events = play_lines(paths, rng, now), like_lines(paths, rng)
        for folder in (one, two):
            append(folder, 'plays.jsonl', '\n'.join(first) + '\n{"path": "half')
            append(folder, 'likes.jsonl', '\n'.join(events) + '\n')
            append(folder, 'likes.txt', paths[2] + '\n' + paths[3].upper() + '\n')
        dumped = check(one, two, 'first run')
        print(f"OK: first run matches ({len(dumped['tracks'])} songs, {len(dumped['plays'])} plays, "
              f"{sum(r[5] is not None for r in dumped['tracks'])} with a tempo)")
        check(one, two, 'second run, nothing new')
        time.sleep(0.05)
        song(paths[1], 30, 140, title='Retagged', artist='New')
        for folder in (one, two):
            append(folder, 'plays.jsonl', '", "listened": 100, "duration": 200}\n' + '\n'.join(play_lines(paths, random.Random(4), now)) + '\n')
        resumed = check(one, two, 'after a retag and more plays')
        assert any('half' in str(p) for p in resumed['plays']), 'the finished half line was not read'
        song(os.path.join(music, 'one album', '1.mp3'), 3, 100, album='Changed')
        embed(os.path.join(music, 'a', 'with cover.mp3'), 'green')
        check(one, two, 'covers after files changed')
        for folder in (one, two):
            pathlib.Path(folder, 'plays.jsonl').write_text('\n'.join(first[:20]) + '\n', encoding='utf-8')
        check(one, two, 'log replaced')
        print(f"OK: a second run, a retagged file, changed covers ({len(dumped['pictures'])} pictures at first), more plays and a replaced log all match")

    if len(sys.argv) > 1:
        songs = [str(p) for p in pathlib.Path(sys.argv[1]).rglob('*') if p.suffix.lower() in library.EXTENSIONS]
        picked = random.Random(5).sample(songs, min(100, len(songs)))
        with tempfile.TemporaryDirectory() as tmp:
            music, one, two = (os.path.join(tmp, n) for n in ('music', 'py', 'rs'))
            for d in (music, one, two):
                os.makedirs(d)
            for i, path in enumerate(picked):
                shutil.copy(path, os.path.join(music, f'{i}{os.path.splitext(path)[1]}'))
            for folder in (one, two):
                pathlib.Path(folder, 'music_dirs.txt').write_text(music + '\n', encoding='utf-8')
            dumped = check(one, two, 'real songs')
            print(f"OK: {len(picked)} of your songs (copies): same tags and tempos "
                  f"({sum(r[5] is not None for r in dumped['tracks'])} with a tempo)")


if __name__ == "__main__":
    main()
