import json
import os
import tempfile
import unittest
from unittest import mock

import likes
from store import Store


class LikesIngest(unittest.TestCase):
    def test_missing_file_returns_zero(self):
        store = Store()
        self.addCleanup(store.close)
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(likes.ingest(store, os.path.join(folder, 'likes.jsonl')), 0)

    def test_imports_like_and_unlike_and_tracks_offset(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'likes.jsonl')
            song = 'C:\\Music\\a.flac'
            with open(path, 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': song, 'rating': 5, 'at': 100}) + '\n')
                f.write('not json\n')
                f.write(json.dumps({'path': 'C:\\Music\\b.flac', 'rating': 5, 'at': 101}) + '\n')

            store = Store()
            self.addCleanup(store.close)
            store.upsert_track(song, title='Slow Rain', artist='Mira Vale')

            self.assertEqual(likes.ingest(store, path), 2)
            by_id = {t['id']: t for t in store.tracks()}
            self.assertEqual(by_id[song]['rating'], 5.0)
            self.assertEqual(by_id[song]['title'], 'Slow Rain')
            self.assertEqual(by_id['C:\\Music\\b.flac']['rating'], 5.0)

            # Second run with no new lines does nothing
            self.assertEqual(likes.ingest(store, path), 0)

            # Half-written line is ignored until completed; unlike sets rating to None (NULL)
            with open(path, 'a', encoding='utf-8') as f:
                f.write(json.dumps({'path': song, 'rating': 0, 'at': 102}) + '\n')
                f.write('{"path": "C:\\\\Music\\\\c.flac", "rating": 5')
            self.assertEqual(likes.ingest(store, path), 1)
            by_id = {t['id']: t for t in store.tracks()}
            self.assertIsNone(by_id[song]['rating'])

            with open(path, 'a', encoding='utf-8') as f:
                f.write(', "at": 103}\n')
            self.assertEqual(likes.ingest(store, path), 1)
            by_id = {t['id']: t for t in store.tracks()}
            self.assertEqual(by_id['C:\\Music\\c.flac']['rating'], 5.0)

    def test_a_damaged_path_or_endless_rating_is_skipped_and_the_rest_imported(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'likes.jsonl')
            with open(path, 'w', encoding='utf-8') as f:
                f.write('{"path": "C:/\\udc80.flac", "rating": 5}\n')
                f.write('{"path": "C:/inf.flac", "rating": "1e999"}\n')
                f.write(json.dumps({'path': 'C:/ok.flac', 'rating': 5}) + '\n')
            store = Store()
            self.addCleanup(store.close)
            self.assertEqual(likes.ingest(store, path), 1)
            self.assertEqual([(t['id'], t['rating']) for t in store.tracks()], [('C:/ok.flac', 5.0)])

    def test_truncated_file_resets_offset(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'likes.jsonl')
            with open(path, 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': 'C:\\Music\\long_name_track.flac', 'rating': 5, 'at': 100}) + '\n')
            store = Store()
            self.addCleanup(store.close)
            self.assertEqual(likes.ingest(store, path), 1)

            with open(path, 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': 'C:\\x.flac', 'rating': 5, 'at': 200}) + '\n')
            self.assertEqual(likes.ingest(store, path), 1)
            by_id = {t['id']: t for t in store.tracks()}
            self.assertEqual(by_id['C:\\x.flac']['rating'], 5.0)

    def test_a_failure_before_saving_offset_rolls_back_ratings(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'likes.jsonl')
            song = 'C:\\Music\\a.flac'
            with open(path, 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': song, 'rating': 5, 'at': 100}) + '\n')
            store = Store()
            self.addCleanup(store.close)
            with mock.patch.object(store, 'set_meta', side_effect=OSError), self.assertRaises(OSError):
                likes.ingest(store, path)
            self.assertEqual(store.tracks(), [])
            self.assertEqual(likes.ingest(store, path), 1)
            self.assertEqual(store.tracks()[0]['rating'], 5.0)


if __name__ == '__main__':
    unittest.main()
