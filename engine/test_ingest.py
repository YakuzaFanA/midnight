import json
import math
import os
import tempfile
import unittest
from unittest import mock

from ingest import ingest
from store import Store

PLAY = {'at': 1_000_000_000, 'path': 'C:\\Music\\a.flac', 'title': 'Slow Rain', 'artist': 'Mira Vale', 'album': '',
        'genre': 'ambient', 'bpm': 70, 'duration': 200, 'listened': 190}


class Ingest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.path = os.path.join(self.dir.name, 'plays.jsonl')
        self.store = Store()
        self.addCleanup(self.store.close)

    def append(self, *lines, newline=True):
        with open(self.path, 'ab') as f:
            for line in lines:
                f.write((line if isinstance(line, str) else json.dumps(line)).encode() + (b'\n' if newline else b''))

    def test_missing_file_is_fine(self):
        self.assertEqual(ingest(self.store, self.path), 0)

    def test_imports_track_and_play(self):
        self.append(PLAY)
        self.assertEqual(ingest(self.store, self.path), 1)
        track = self.store.tracks()[0]
        self.assertEqual((track['id'], track['artist'], track['genre'], track['bpm']), (PLAY['path'], 'Mira Vale', 'ambient', 70))
        self.assertEqual(self.store.plays()[0]['listened'], 190)
        self.assertEqual(self.store.plays()[0]['at'], PLAY['at'])

    def test_each_play_is_imported_once(self):
        self.append(PLAY)
        ingest(self.store, self.path)
        self.assertEqual(ingest(self.store, self.path), 0)
        self.append(dict(PLAY, listened=5))
        self.assertEqual(ingest(self.store, self.path), 1)
        self.assertEqual(len(self.store.plays()), 2)

    def test_half_written_line_waits_for_the_next_call(self):
        self.append(PLAY)
        self.append('{"path": "C:\\\\Music\\\\b.flac", "dura', newline=False)
        self.assertEqual(ingest(self.store, self.path), 1)
        with open(self.path, 'ab') as f:
            f.write(b'tion": 100, "listened": 50}\n')
        self.assertEqual(ingest(self.store, self.path), 1)
        self.assertEqual(len(self.store.plays()), 2)

    def test_bad_lines_are_skipped(self):
        self.append('not json', {'path': 'x'}, {'path': 'y', 'duration': 'abc', 'listened': 1}, PLAY)
        self.assertEqual(ingest(self.store, self.path), 1)

    def test_empty_tags_do_not_erase_known_ones(self):
        self.append(PLAY, dict(PLAY, genre='', artist='', bpm=0, listened=10))
        ingest(self.store, self.path)
        track = self.store.tracks()[0]
        self.assertEqual((track['genre'], track['artist'], track['bpm']), ('ambient', 'Mira Vale', 70))

    def test_truncated_file_is_read_from_the_start(self):
        self.append(PLAY, PLAY)
        ingest(self.store, self.path)
        os.remove(self.path)
        self.append(PLAY)
        self.assertEqual(ingest(self.store, self.path), 1)

    def test_a_log_replaced_by_one_of_equal_length_is_read_from_the_start(self):
        self.append(PLAY)
        self.assertEqual(ingest(self.store, self.path), 1)
        with open(self.path, 'w', encoding='utf-8') as f:
            f.write(json.dumps(dict(PLAY, path='C:\\Music\\b.flac')) + '\n')   # same length: only a/b differ
        self.assertEqual(ingest(self.store, self.path), 1)
        self.assertEqual(ingest(self.store, self.path), 0)
        self.assertEqual(sorted(p['track_id'] for p in self.store.plays()), ['C:\\Music\\a.flac', 'C:\\Music\\b.flac'])

    def test_a_log_saved_before_the_fingerprint_keeps_its_place(self):
        self.append(PLAY)
        self.store.set_meta('plays_offset', os.path.getsize(self.path))   # read by an older build
        self.append(dict(PLAY, path='C:\\Music\\b.flac'))
        self.assertEqual(ingest(self.store, self.path), 1)

    def test_invalid_numbers_and_empty_paths_are_skipped(self):
        self.append(
            {'path': '', 'duration': 200, 'listened': 10},
            {'path': 'C:\\Music\\neg.flac', 'duration': 200, 'listened': -5},
            {'path': 'C:\\Music\\nan.flac', 'duration': 200, 'listened': float('nan')},
            PLAY,
        )
        self.assertEqual(ingest(self.store, self.path), 1)
        self.assertEqual(len(self.store.plays()), 1)
        self.assertTrue(math.isfinite(self.store.plays()[0]['listened']))

    def test_a_line_the_database_cannot_hold_is_skipped_and_the_rest_imported(self):
        with open(self.path, 'w', encoding='utf-8') as f:
            f.write(json.dumps(PLAY) + '\n')
            f.write('{"path": "C:\\\\Music\\\\bad.flac", "title": "\\ud800", "duration": 200, "listened": 190}\n')
            f.write('{"path": "C:\\\\Music\\\\\\udc80.flac", "duration": 200, "listened": 190}\n')
            f.write(json.dumps(dict(PLAY, path='C:\\Music\\b.flac')) + '\n')
        self.assertEqual(ingest(self.store, self.path), 3)
        self.assertEqual(ingest(self.store, self.path), 0)
        titles = {t['id']: t['title'] for t in self.store.tracks()}
        self.assertEqual(titles['C:\\Music\\bad.flac'], None)
        self.assertEqual(sorted(titles), ['C:\\Music\\a.flac', 'C:\\Music\\b.flac', 'C:\\Music\\bad.flac'])

    def test_zero_duration_or_non_positive_bpm_keeps_existing_metadata(self):
        self.append(PLAY, dict(PLAY, duration=0, bpm=-10, listened=0))
        self.assertEqual(ingest(self.store, self.path), 2)
        track = self.store.tracks()[0]
        self.assertEqual((track['duration'], track['bpm']), (200.0, 70.0))


class HalfWay(unittest.TestCase):
    def test_a_scan_that_dies_half_way_counts_no_play_twice(self):
        with tempfile.TemporaryDirectory() as folder:
            plays = os.path.join(folder, 'plays.jsonl')
            with open(plays, 'w', encoding='utf-8') as f:
                for n in range(3):
                    f.write(json.dumps({'path': f's{n}', 'listened': 60, 'duration': 100, 'at': n + 1}) + chr(10))
            store = Store()
            self.addCleanup(store.close)
            with mock.patch.object(store, 'set_meta', side_effect=OSError), self.assertRaises(OSError):
                ingest(store, plays)
            self.assertEqual(ingest(store, plays), 3)
            self.assertEqual(len(store.plays()), 3)


if __name__ == '__main__':
    unittest.main()
