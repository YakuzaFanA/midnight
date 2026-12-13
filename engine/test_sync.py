import json
import os
import tempfile
import unittest

import sync
from store import Store


class Sync(unittest.TestCase):
    def test_imports_plays_then_measures_missing_tempos_once(self):
        with tempfile.TemporaryDirectory() as folder:
            song = os.path.join(folder, 'a.flac')
            open(song, 'wb').close()
            plays = os.path.join(folder, 'plays.jsonl')
            with open(plays, 'w') as f:
                f.write(json.dumps({'path': song, 'title': 'T', 'artist': 'A', 'genre': 'rock', 'bpm': 0,
                                    'duration': 200, 'listened': 100, 'at': 1}) + '\n')
            store = Store()
            self.addCleanup(store.close)
            self.assertEqual(sync.sync(store, plays, lambda path: 120), (1, 1))
            self.assertEqual(store.tracks()[0]['bpm'], 120)
            self.assertEqual(sync.sync(store, plays, lambda path: 99), (0, 0))
            self.assertEqual(store.tracks()[0]['bpm'], 120)

    def test_imports_likes_on_sync(self):
        with tempfile.TemporaryDirectory() as folder:
            plays = os.path.join(folder, 'plays.jsonl')
            open(plays, 'wb').close()
            with open(os.path.join(folder, 'likes.jsonl'), 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': 'C:\\Music\\liked.flac', 'rating': 5, 'at': 10}) + '\n')
                f.write(json.dumps({'path': 'C:\\Music\\unliked.flac', 'rating': 5, 'at': 11}) + '\n')
                f.write(json.dumps({'path': 'C:\\Music\\unliked.flac', 'rating': 0, 'at': 12}) + '\n')
            store = Store()
            self.addCleanup(store.close)
            sync.sync(store, plays, lambda path: 0)
            by_id = {t['id']: t for t in store.tracks()}
            self.assertEqual(by_id['C:\\Music\\liked.flac']['rating'], 5.0)
            self.assertIsNone(by_id['C:\\Music\\unliked.flac']['rating'])

    def test_a_hearted_song_counts_as_liked_without_an_event(self):
        # Likes synced from the phone are only in likes.txt
        with tempfile.TemporaryDirectory() as folder:
            plays = os.path.join(folder, 'plays.jsonl')
            open(plays, 'wb').close()
            with open(os.path.join(folder, 'likes.txt'), 'w', encoding='utf-8') as f:
                f.write('C:\\Music\\FromPhone.flac\nC:\\Music\\not-in-library.flac\n')
            store = Store()
            self.addCleanup(store.close)
            store.upsert_track('C:\\Music\\fromphone.flac', title='A')
            store.upsert_track('C:\\Music\\other.flac', title='B')
            sync.sync(store, plays, lambda path: 0)
            self.assertEqual({t['id']: t['rating'] for t in store.tracks()},
                             {'C:\\Music\\fromphone.flac': 5.0, 'C:\\Music\\other.flac': None})

    def test_data_dir_can_be_overridden(self):
        from unittest import mock
        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': 'Y:/midnight'}):
            self.assertEqual(sync.data_dir(), 'Y:/midnight')
        with mock.patch.dict(os.environ, {'APPDATA': 'Z:/AppData'}, clear=True):
            self.assertEqual(sync.data_dir(), os.path.join('Z:/AppData', 'Midnight'))

    def test_main_prints_midnight_summary(self):
        import io
        from contextlib import redirect_stdout
        from unittest import mock
        with tempfile.TemporaryDirectory() as folder:
            open(os.path.join(folder, 'plays.jsonl'), 'wb').close()
            open(os.path.join(folder, sync.library.ROOTS_FILE), 'wb').close()
            buf = io.StringIO()
            with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}), mock.patch.object(sync.bpm, 'estimate_file', return_value=None):
                with redirect_stdout(buf):
                    sync.main()
            self.assertIn('Midnight: 0 new plays, 0 tempos measured, home.tsv written', buf.getvalue())

    def test_fresh_data_dir_uses_known_music_folder_or_falls_back_to_home_music(self):
        import io
        from contextlib import redirect_stdout
        from unittest import mock

        def run_fresh(patch_kwargs):
            with tempfile.TemporaryDirectory() as folder:
                open(os.path.join(folder, 'plays.jsonl'), 'wb').close()
                open(os.path.join(folder, 'no_online'), 'wb').close()
                with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}), \
                        mock.patch.object(sync, '_windows_music_folder', **patch_kwargs), \
                        mock.patch.object(sync.library, 'scan'), \
                        mock.patch.object(sync.bpm, 'estimate_file', return_value=None), \
                        redirect_stdout(io.StringIO()):
                    sync.main()
                with open(os.path.join(folder, sync.library.ROOTS_FILE), encoding='utf-8') as f:
                    return [line.strip() for line in f if line.strip() and not line.startswith('#')]

        custom = r'D:\Media\Music'
        self.assertEqual(run_fresh({'return_value': custom}), [custom])
        fallback = os.path.join(os.path.expanduser('~'), 'Music')
        self.assertEqual(run_fresh({'side_effect': OSError('unavailable')}), [fallback])
        self.assertEqual(run_fresh({'return_value': None}), [fallback])


if __name__ == '__main__':
    unittest.main()
