"""The awkward cases from the audit: both engines must end with the same database and lists."""
import json
import os
import pathlib
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time

from compare_common import call
import export
import library
from ingest import ingest
from scan_compare import dump, python_sync, song

failures = []


def folders(tmp):
    music, one, two = (os.path.join(tmp, n) for n in ('music', 'py', 'rs'))
    for d in (music, one, two):
        os.makedirs(d)
    return music, one, two


def write(folder, name, data):
    pathlib.Path(folder, name).write_bytes(data if isinstance(data, bytes) else data.encode('utf-8'))


def compare(label, one, two):
    python_sync(one)
    answer = call({'call': 'sync', 'data_dir': two})
    a, b = dump(one), dump(two)
    if 'error' in answer or a != b:
        bad = [t for t in a if a[t] != b[t]]
        failures.append(label)
        print(f'FAIL {label}: {answer.get("error", bad)} python {len(a["tracks"])}/{len(a["plays"])} rust {len(b["tracks"])}/{len(b["plays"])}')
    else:
        print(f'ok   {label}')


def case(label, setup):
    with tempfile.TemporaryDirectory() as tmp:
        music, one, two = folders(tmp)
        setup(music, (one, two))
        compare(label, one, two)


def odd_lines(music, both):
    at = 1_700_000_000
    play = lambda **k: json.dumps({'path': 'C:\\x\\a.mp3', 'listened': 100, 'duration': 200, 'at': at, **k})  # noqa: E731
    rows = ['﻿' + play(title='bom'), play(title='x\ud800y', artist='kept', at=at + 1), play(path='C:\\\ud800.mp3', at=at + 2),
            play(bpm=float('nan'), at=at + 3), play(bpm=float('inf'), at=at + 4), play(listened=float('nan'), at=at + 5),
            play(listened='1_000', at=at + 6), play(listened='_1', at=at + 7), play(title=float('nan'), at=at + 8),
            play(at=at + 9).replace('"listened": 100', '"listened": 1e400')]
    for folder in both:
        write(folder, 'plays.jsonl', '\n'.join(rows) + '\n')
        write(folder, 'likes.jsonl', '﻿{"path": "a", "rating": 5}\n{"path": "b", "rating": NaN}\n{"path": "c", "rating": -Infinity}\n')


def cr_only(music, both):
    paths = [os.path.join(music, f'{i}.mp3') for i in range(2)]
    for p in paths:
        song(p, 10, 100, title=os.path.basename(p))
    for folder in both:
        write(folder, 'music_dirs.txt', f'# mine\r{music}\r')
        write(folder, 'likes.txt', '\r'.join(paths) + '\r')


def old_file(music, both):
    path = os.path.join(music, 'old.mp3')
    song(path, 10, 100, title='Old')
    os.utime(path, (-1_000_000_000, -1_000_000_000))
    for folder in both:
        write(folder, 'music_dirs.txt', music + '\n')


def junction(music, both):
    other = os.path.join(os.path.dirname(music), 'elsewhere')
    os.makedirs(other)
    song(os.path.join(other, 'far.mp3'), 10, 100, title='Far')
    subprocess.run(['cmd', '/c', 'mklink', '/J', os.path.join(music, 'linked'), other], check=True, capture_output=True)
    for folder in both:
        write(folder, 'music_dirs.txt', music + '\n')


case('damaged and odd log lines', odd_lines)
case('CR-only line endings', cr_only)
case('a song dated before 1970', old_file)
case('a folder behind a junction', junction)

# a second sync must not read the old file again
with tempfile.TemporaryDirectory() as tmp:
    music, one, two = folders(tmp)
    old_file(music, (one, two))
    python_sync(one)
    again = call({'call': 'sync', 'data_dir': one})   # a database Python already stamped
    print(('ok  ' if again['songs'] == 0 else 'FAIL'), 'old file on a Python database:', again['songs'], 'reread')
    if again['songs']:
        failures.append('reread')

# another import commits while this one waits for the database
with tempfile.TemporaryDirectory() as tmp:
    music, one, two = folders(tmp)
    log = os.path.join(two, 'plays.jsonl')
    line = lambda i: json.dumps({'path': 'a.mp3', 'listened': 100, 'duration': 200, 'at': 1_700_000_000 + i}) + '\n'  # noqa: E731
    write(two, 'plays.jsonl', ''.join(line(i) for i in range(10)))
    call({'call': 'sync', 'data_dir': two})
    other = sqlite3.connect(os.path.join(two, 'taste.db'), isolation_level=None)
    other.execute('begin immediate')
    with open(log, 'a') as f:
        f.write(line(10))
    waiting = threading.Thread(target=call, args=({'call': 'sync', 'data_dir': two},))
    waiting.start()
    time.sleep(1)
    with open(log, 'a') as f:
        f.write(line(11))
    data = pathlib.Path(log).read_bytes()
    other.execute("update meta set value = ? where key = 'plays_offset'", (str(len(data)),))
    other.execute("delete from meta where key = 'plays_tail'")
    for i in (10, 11):
        other.execute("insert into plays values ('a.mp3', ?, 100, 200)", (1_700_000_000 + i,))
    other.execute('commit')
    waiting.join()
    count = other.execute('select count(*) from plays').fetchone()[0]
    other.close()
    print(('ok  ' if count == 12 else 'FAIL'), 'two imports at once:', count, 'plays, expected 12')
    if count != 12:
        failures.append('race')

# huge numbers in home.tsv
with tempfile.TemporaryDirectory() as tmp:
    music, one, two = folders(tmp)
    path = os.path.join(music, 'a.mp3')
    pathlib.Path(path).touch()
    for folder in (one, two):
        write(folder, 'music_dirs.txt', music + '\n')
        call({'call': 'sync', 'data_dir': folder})
        db = sqlite3.connect(os.path.join(folder, 'taste.db'))
        db.execute('insert or ignore into tracks (id) values (?)', (path,))
        db.execute('update tracks set title = ?, bpm = 1e20, duration = -0.5', ('A',))
        db.commit()
        db.close()
    from store import Store
    store = Store(os.path.join(one, 'taste.db'))
    export.write_home(store, os.path.join(one, 'plays.jsonl'), os.path.join(one, 'home.tsv'), library.read_roots(one))
    store.close()
    call({'call': 'export', 'data_dir': two})
    your = lambda f: pathlib.Path(f, 'home.tsv').read_text(encoding='utf-8').split('P\tYour songs\t')[1].split('\nP\t')[0]  # noqa: E731
    same = your(one) == your(two)
    print(('ok  ' if same else 'FAIL'), 'huge numbers in home.tsv')
    if not same:
        failures.append('numbers')

sys.exit(f'{len(failures)} failing' if failures else 0)
