"""Tries hard to break the engine with synthetic data only: junk files, odd names, corrupt data files, 30000 songs,
two syncs at once, a sync killed halfway, random store input. Every test works in its own temp folder.

    python -I -B -m unittest discover -s engine -p stress_engine.py -v

(Written with Codex; each finding was checked by hand before it was kept.)"""
import json
import os
from pathlib import Path
import random
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

import bpm
import covers
import export
import ingest
import library
import likes
import lyrics
from store import Store
import sync
import taste


SCRIPT = Path(__file__).resolve()
NOW = 1_780_000_000
HUGE = 10**400


def play(path, **fields):
    return dict({"path": str(path), "listened": 40, "duration": 180, "at": NOW}, **fields)


def jsonl(*events):
    return "".join(json.dumps(event) + "\n" for event in events).encode()


def benchmark(folder):
    music = folder / "music"
    music.mkdir()
    plays = folder / "plays.jsonl"
    output = folder / "home.tsv"
    db = Store(folder / "taste.db")
    try:
        with db.all_or_nothing():
            for i in range(30_000):
                path = music / f"{i}.wav"
                path.touch()
                db.upsert_track(
                    str(path), title=f"Song {i}", artist=f"Artist {i % 1000}",
                    genre=("rock", "pop", "jazz", "ambient")[i % 4],
                    bpm=70 + i % 100, duration=180,
                )
        slow = []
        for name, operation in (
            ("sync", lambda: sync.sync(db, plays, roots=[music])),
            ("taste", lambda: taste.Taste(db, now=NOW)),
            ("export", lambda: export.write_home(db, plays, output, roots=[music])),
        ):
            started = time.perf_counter()
            with patch.object(bpm, "find_ffmpeg", return_value=None):
                result = operation()
            elapsed = time.perf_counter() - started
            print(f"{name}: {elapsed:.3f} s" + (" OVER 20 s" if elapsed > 20 else ""), flush=True)
            if elapsed > 20:
                slow.append(name)
        if slow:
            raise AssertionError(f"Over 20 s: {', '.join(slow)}")
    finally:
        db.close()


class EngineStress(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="mid-")))
        self.enterContext(patch.dict(os.environ, {"MIDNIGHT_DIR": str(self.folder)}))
        (self.folder / "no_online").touch()
        (self.folder / "music_dirs.txt").write_text("# Synthetic test\n", encoding="utf-8")
        self.plays = self.folder / "plays.jsonl"
        self.db_path = self.folder / "taste.db"

    def store(self, path=":memory:"):
        db = Store(path)
        self.addCleanup(db.close)
        return db

    def test_scan_junk_and_duplicate_copies(self):
        left = self.folder / "a"
        right = self.folder / "b"
        left.mkdir()
        right.mkdir()
        rng = random.Random(629)
        long_name = "z" * (240 - len(str(left)) - len(os.sep) - len(".wav")) + ".wav"
        for name, payload in (
            ("café \U0001F3B5 space.mp3", rng.randbytes(257)),
            ("empty.flac", b""),
            ("zero.m4a", b""),
            ("big.ogg", rng.randbytes(5 * 1024 * 1024)),
            (long_name, b"junk"),
        ):
            (left / name).write_bytes(payload)
        first = left / "same.flac"
        second = right / "same.flac"
        first.write_bytes(b"synthetic duplicate")
        shutil.copyfile(first, second)
        db = self.store()
        roots = [str(left), str(right)]
        files = [str(p) for folder in (left, right) for p in folder.iterdir()]

        def fake_probe(path):   # what a real ffprobe returns for a song with this name
            return {"duration": 100.0, "title": os.path.splitext(os.path.basename(path))[0]}

        self.assertEqual(library.scan(db, roots, probe=fake_probe), len(files))
        self.assertEqual(library.scan(db, roots, probe=fake_probe), 0)   # twice: nothing added again
        ids = [row["id"] for row in db.tracks()]
        self.assertEqual(len(ids), len(files))
        self.assertEqual(len({os.path.normcase(i) for i in ids}), len(ids))   # the copy in the other folder is its own song
        with patch.object(bpm, "find_ffmpeg", return_value=None):
            sync.sync(db, self.plays, roots=roots)   # a whole sync over the same odd files
        self.assertEqual(len(db.tracks()), len(files))
        for path in files:   # the real tag reader on junk: None or tags, never an exception
            result = library.probe_tags(path)
            self.assertTrue(result is None or isinstance(result, dict))

    def test_empty_and_garbage_database(self):
        self.db_path.touch()
        db = Store(self.db_path)
        try:
            self.assertEqual(db.tracks(), [])
            self.assertEqual(db.db.execute("pragma integrity_check").fetchone()[0], "ok")
        finally:
            db.close()
        self.db_path.write_bytes(b"not a database" * 400)
        with self.assertRaisesRegex(sqlite3.DatabaseError, "not a database|malformed"):
            db = Store(self.db_path)
            db.close()
        self.db_path.unlink()   # a leaked connection would keep the file locked on Windows

    def test_truncated_text_files(self):
        song = self.folder / "song.wav"
        song.touch()
        lyric = self.folder / "lyrics" / "song.lrc"
        lyric.parent.mkdir()
        lyric.write_text("synthetic", encoding="utf-8")
        added = self.folder / "added_songs.tsv"
        added.write_text(f"junk\nT\nT\t{song}\nT\t", encoding="utf-8")
        self.assertEqual(library.read_roots(self.folder), [str(song)])
        for path, read, value in (
            (lyric.parent / "index.tsv", lyrics.read_index, str(lyric)),
            (self.folder / "covers.tsv", covers.read_index, "https://example.invalid/cover"),
        ):
            with self.subTest(path=path.name):
                path.write_text(f"junk\n\tmissing\n{song}\t{value}\ntruncated\t", encoding="utf-8")
                self.assertEqual(read(self.folder), {os.path.normcase(song): (str(song), value)})
        home = self.folder / "home.tsv"
        home.write_text("junk\nP\tDJ\tdj\nT", encoding="utf-8")
        self.assertEqual(export.current_dj_set(home), [])

    def test_invalid_utf8_readers(self):
        db = self.store()
        index = self.folder / "lyrics" / "index.tsv"
        index.parent.mkdir()
        for path, read in (
            (self.folder / "music_dirs.txt", lambda: library.read_roots(self.folder)),
            (self.folder / "added_songs.tsv", lambda: library.read_added(self.folder)),
            (self.folder / "likes.txt", lambda: likes.apply_hearts(db, self.folder / "likes.txt")),
            (index, lambda: lyrics.read_index(self.folder)),
            (self.folder / "covers.tsv", lambda: covers.read_index(self.folder)),
            (self.folder / "home.tsv", lambda: export.current_dj_set(self.folder / "home.tsv")),
        ):
            with self.subTest(path=path.name):
                path.write_bytes(b"\xff")
                read()   # must not raise UnicodeDecodeError

    def test_broken_events_and_partial_last_line(self):
        db = self.store()
        song = self.folder / "song.wav"
        events = self.folder / "likes.jsonl"
        hearts = self.folder / "likes.txt"
        events.write_bytes(b"{broken\n[]\n" + jsonl({"path": str(song), "rating": 4}) + b"{")
        self.plays.write_bytes(b"junk\n[]\n" + jsonl(play(song)) + b"{")
        hearts.write_text(f"\nno matching path\n{song}\n", encoding="utf-8")
        self.assertEqual(ingest.ingest(db, self.plays), 1)
        self.assertEqual(ingest.ingest(db, self.plays), 0)
        self.assertEqual(likes.ingest(db, events), 1)
        self.assertEqual(likes.ingest(db, events), 0)
        likes.apply_hearts(db, hearts)
        self.assertEqual(db.tracks()[0]["rating"], 5)

    def test_huge_numbers_in_complete_events(self):
        song = self.folder / "song.wav"
        for field in ("listened", "duration", "bpm", "at"):
            with self.subTest(field=field):
                db = self.store()
                self.plays.write_bytes(jsonl(play(song, **{field: HUGE}), play(song)))
                self.assertGreaterEqual(ingest.ingest(db, self.plays), 1)
        with self.subTest(field="rating"):
            db = self.store()
            path = self.folder / "likes.jsonl"
            path.write_bytes(jsonl({"path": str(song), "rating": HUGE}, {"path": str(song), "rating": 5}))
            self.assertGreaterEqual(likes.ingest(db, path), 1)
            self.assertEqual(db.tracks()[0]["rating"], 5)

    def test_finite_out_of_range_timestamp(self):
        db = self.store()
        self.plays.write_bytes(jsonl(play(self.folder / "song.wav", at=1e100)))
        ingest.ingest(db, self.plays)
        taste.Taste(db, now=NOW)

    def test_store_fuzz(self):
        rng = random.Random(7624)
        db = self.store()
        ids = [str(self.folder / f"{i}.wav") for i in range(21)]
        fields = ["title", "artist", "album", "genre", "mood"]
        values = [None, "", "\U0001F3B5 café", "a\0b", "x" * 100_000]
        expected = {}
        for _ in range(350):
            track = rng.choice(ids)
            field = rng.choice(fields)
            value = rng.choice(values)
            db.upsert_track(track, **{field: value})
            expected.setdefault(track, dict.fromkeys(fields))[field] = value
        self.assertEqual(
            {row["id"]: {field: row[field] for field in fields} for row in db.tracks()},
            expected,
        )

    def test_odd_track_ids_never_corrupt_the_store(self):
        for track in (42, b"binary", None):
            with self.subTest(id_type=type(track).__name__):
                sample = self.store()
                try:
                    sample.upsert_track(track, title="one")
                    sample.upsert_track(track, title="two")
                except (TypeError, ValueError, sqlite3.Error):
                    self.assertEqual(sample.tracks(), [])
                else:
                    self.assertEqual(len(sample.tracks()), 1)
                    self.assertIsInstance(sample.tracks()[0]["id"], str)
                    taste.Taste(sample)

    def test_failed_upsert_does_not_commit_partial_row(self):
        db = self.store()
        song = str(self.folder / "song.wav")
        with self.assertRaises((sqlite3.Error, ValueError, TypeError)):
            db.upsert_track(song, title="partial", artist=[])
        db.set_meta("unrelated", 1)
        self.assertEqual(db.tracks(), [])

    def test_30000_tracks(self):
        command = [sys.executable, "-I", "-B", str(SCRIPT), "--bench"]
        try:
            result = subprocess.run(command, capture_output=True, text=True, timeout=100)
        except subprocess.TimeoutExpired as exc:
            self.fail(f"Benchmark exceeded 100 s. Completed timings: {exc.stdout!r}")
        print(result.stdout, end="", flush=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def start_sync(self, mode, *args):
        command = [sys.executable, "-I", "-B", str(SCRIPT), mode, *args]
        proc = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.addCleanup(proc.stdout.close)
        self.addCleanup(proc.wait, 5)
        self.addCleanup(proc.kill)
        return proc

    def check_sync(self, proc):
        output, _ = proc.communicate(timeout=15)
        self.assertEqual(proc.returncode, 0, output)

    def test_concurrent_sync_and_terminated_transaction(self):
        baseline = self.folder / "baseline.wav"
        db = Store(self.db_path)
        try:
            db.upsert_track(str(baseline), title="keep me", rating=5)
            db.record_play(str(baseline), 40, 180, NOW)
            db.set_meta("sentinel", "keep me")
        finally:
            db.close()

        first = self.folder / "first.wav"
        second = self.folder / "second.wav"
        self.plays.write_bytes(jsonl(play(first)) * 2500)
        pair = [self.start_sync("--race", str(i)) for i in range(2)]
        deadline = time.monotonic() + 8
        while not all((self.folder / f"ready{i}").exists() for i in range(2)):
            self.assertLess(time.monotonic(), deadline, "Sync children did not reach start gate")
            time.sleep(0.01)
        (self.folder / "go").touch()
        for i, proc in enumerate(pair):
            with self.subTest(child=i):
                self.check_sync(proc)
        self.check_database(baseline, first, second_count=0)

        with self.plays.open("ab") as stream:
            stream.write(jsonl(play(second)))
        proc = self.start_sync("--interrupt")
        with self.assertRaises(subprocess.TimeoutExpired):
            proc.wait(timeout=1)
        proc.terminate()
        proc.communicate(timeout=5)
        self.assertTrue((self.folder / "transaction").exists(), "Child never reached its open transaction")
        self.check_database(baseline, first, second_count=0)
        self.check_sync(self.start_sync("--sync"))
        self.check_database(baseline, first, second_count=1)

    def check_database(self, baseline, first, second_count):
        connection = sqlite3.connect(self.db_path)
        try:
            self.assertEqual(connection.execute("pragma integrity_check").fetchall(), [("ok",)])
            self.assertEqual(connection.execute(
                "select title, rating from tracks where id = ?", (str(baseline),)
            ).fetchone(), ("keep me", 5.0))
            self.assertEqual(connection.execute(
                "select value from meta where key = 'sentinel'"
            ).fetchone(), ("keep me",))
            expected = {str(baseline): 1, str(first): 2500}
            if second_count:
                expected[str(self.folder / "second.wav")] = second_count
            self.assertEqual(dict(connection.execute(
                "select track_id, count(*) from plays group by track_id"
            )), expected)
        finally:
            connection.close()


if __name__ == "__main__":
    folder = Path(os.environ["MIDNIGHT_DIR"]) if len(sys.argv) > 1 else None
    if len(sys.argv) == 1:
        unittest.main()
    elif sys.argv[1] == "--bench":
        benchmark(folder)
    elif sys.argv[1] == "--race":
        (folder / f"ready{sys.argv[2]}").touch()
        deadline = time.monotonic() + 10
        while not (folder / "go").exists():
            if time.monotonic() >= deadline:
                raise TimeoutError("Sync start gate did not open")
            time.sleep(0.01)
        sync.main()
    elif sys.argv[1] == "--interrupt":
        set_meta = Store.set_meta

        def pause_before_commit(db, key, value):
            set_meta(db, key, value)
            if key == ingest.OFFSET_KEY:
                (folder / "transaction").touch()
                time.sleep(30)

        with patch.object(Store, "set_meta", pause_before_commit):
            sync.main()
    elif sys.argv[1] == "--sync":
        sync.main()
    else:
        raise SystemExit(f"Unknown worker mode: {sys.argv[1]}")
