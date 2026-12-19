import os
import subprocess
import tempfile
import unittest

import bpm
import library
from store import Store

FFMPEG = bpm.find_ffmpeg()


def make_song(path, **tags):
    metadata = [arg for k, v in tags.items() for arg in ('-metadata', f'{k}={v}')]
    subprocess.run([FFMPEG, '-v', 'error', '-y', '-f', 'lavfi', '-i', 'sine=d=2', '-c:a', 'flac', *metadata, path], check=True)


class Roots(unittest.TestCase):
    def test_reads_folders_and_ignores_blanks_comments_and_missing_ones(self):
        with tempfile.TemporaryDirectory() as folder:
            music = os.path.join(folder, 'music')
            os.mkdir(music)
            with open(os.path.join(folder, library.ROOTS_FILE), 'w', encoding='utf-8') as f:
                f.write(f'# my songs\n\n{music}\n{os.path.join(folder, "missing")}\n')
            self.assertEqual(library.read_roots(folder), [music])

    def test_a_folder_list_saved_with_a_bom_keeps_its_first_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            first, second = os.path.join(folder, 'a'), os.path.join(folder, 'b')
            os.mkdir(first)
            os.mkdir(second)
            with open(os.path.join(folder, library.ROOTS_FILE), 'w', encoding='utf-8-sig') as f:
                f.write(f'{first}\n{second}\n')
            self.assertEqual(library.read_roots(folder), [first, second])

    def test_songs_added_one_by_one_count_even_outside_the_folders(self):
        with tempfile.TemporaryDirectory() as folder:
            music, other = os.path.join(folder, 'music'), os.path.join(folder, 'other')
            os.mkdir(music)
            os.mkdir(other)
            inside, outside = os.path.join(music, 'a.flac'), os.path.join(other, 'New Song.flac')
            for path in (inside, outside):
                open(path, 'wb').close()
            with open(os.path.join(folder, library.ROOTS_FILE), 'w', encoding='utf-8') as f:
                f.write(music + '\n')
            with open(os.path.join(folder, library.ADDED_FILE), 'w', encoding='utf-8') as f:
                f.write(f'P\tYour songs\tlibrary\nT\t{inside}\ta\nT\t{outside}\tNew Song\nT\t{other}\\gone.flac\tGone\n')
            roots = library.read_roots(folder)
            self.assertEqual(roots, [music, outside])           # the inside one is already covered, a missing one dropped
            self.assertEqual(sorted(library.audio_files(roots)), sorted([inside, outside]))
            self.assertTrue(library.in_roots(outside, roots))
            self.assertFalse(library.in_roots(os.path.join(other, 'not added.flac'), roots))

    def test_removing_the_last_folder_does_not_bring_its_songs_back(self):
        with tempfile.TemporaryDirectory() as folder:
            gone, other = os.path.join(folder, 'removed', 'a.flac'), os.path.join(folder, 'New Song.flac')
            open(other, 'wb').close()
            with open(os.path.join(folder, library.ROOTS_FILE), 'w', encoding='utf-8') as f:
                f.write('# One music folder per line.\n')
            self.assertFalse(library.in_roots(gone, library.read_roots(folder)))
            self.assertEqual(list(library.audio_files(library.read_roots(folder))), [])
            with open(os.path.join(folder, library.ADDED_FILE), 'w', encoding='utf-8') as f:
                f.write(f'T\t{other}\tNew Song\n')   # a song added one by one still counts
            roots = library.read_roots(folder)
            self.assertEqual(roots, [other])
            self.assertFalse(library.in_roots(gone, roots))

    def test_no_file_means_no_folders(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(library.read_roots(folder), [])


class Scan(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.store = Store()
        self.addCleanup(self.store.close)

    def fake(self, path):
        return {'duration': 100.0, 'title': os.path.basename(path)}

    def touch(self, *names):
        for name in names:
            full = os.path.join(self.dir.name, name)
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, 'wb'):
                pass

    def test_adds_audio_files_from_subfolders_only(self):
        self.touch('a.flac', 'sub/b.mp3', 'sub/notes.txt', 'cover.jpg')
        self.assertEqual(library.scan(self.store, [self.dir.name], self.fake), 2)
        self.assertEqual(sorted(os.path.basename(t['id']) for t in self.store.tracks()), ['a.flac', 'b.mp3'])

    def test_known_songs_are_not_probed_again(self):
        self.touch('a.flac')
        calls = []
        library.scan(self.store, [self.dir.name], lambda p: calls.append(p) or self.fake(p))
        library.scan(self.store, [self.dir.name], lambda p: calls.append(p) or self.fake(p))
        self.assertEqual(len(calls), 1)

    def test_equivalent_folder_paths_scan_each_song_once(self):
        self.touch('music/a.flac', 'music/sub/b.mp3')
        folder = os.path.join(self.dir.name, 'music')
        alias = os.path.join(folder, 'sub', '..')
        self.assertEqual(library.scan(self.store, [folder, alias], self.fake), 2)
        self.assertEqual(library.scan(self.store, [alias], self.fake), 0)

    def test_limit_spreads_a_big_library_over_several_runs(self):
        self.touch(*[f'{n}.flac' for n in range(5)])
        self.assertEqual(library.scan(self.store, [self.dir.name], self.fake, limit=2), 2)
        self.assertEqual(library.scan(self.store, [self.dir.name], self.fake, limit=2), 2)
        self.assertEqual(library.scan(self.store, [self.dir.name], self.fake, limit=2), 1)

    def test_unreadable_files_are_skipped_and_title_falls_back_to_the_file_name(self):
        self.touch('bad.flac', 'plain.flac')
        probe = lambda p: None if 'bad' in p else {'duration': 5.0}
        self.assertEqual(library.scan(self.store, [self.dir.name], probe), 1)
        self.assertEqual(self.store.tracks()[0]['title'], 'plain')

    def test_existing_info_is_kept(self):
        self.touch('a.flac')
        path = os.path.join(self.dir.name, 'a.flac')
        self.store.upsert_track(path, title='Played already', bpm=120)
        self.assertEqual(library.scan(self.store, [self.dir.name], self.fake), 0)
        self.assertEqual((self.store.tracks()[0]['title'], self.store.tracks()[0]['bpm']), ('Played already', 120))

    def test_a_changed_or_replaced_file_is_read_again(self):
        self.touch('a.flac')
        path = os.path.join(self.dir.name, 'a.flac')
        library.scan(self.store, [self.dir.name], lambda p: {'duration': 100.0, 'title': 'Old'})
        self.assertEqual(library.scan(self.store, [self.dir.name], lambda p: {'duration': 200.0, 'title': 'New'}), 0)
        with open(path, 'wb') as f:
            f.write(b'retagged')
        os.utime(path, ns=(os.stat(path).st_atime_ns, os.stat(path).st_mtime_ns + 2_000_000_000))
        self.assertEqual(library.scan(self.store, [self.dir.name], lambda p: {'duration': 200.0, 'title': 'New'}), 1)
        self.assertEqual((self.store.tracks()[0]['title'], self.store.tracks()[0]['duration']), ('New', 200.0))

    def test_a_song_liked_before_its_first_scan_still_gets_its_tags(self):
        self.touch('a.flac')
        path = os.path.join(self.dir.name, 'a.flac')
        self.store.upsert_track(path, rating=5.0)
        self.assertEqual(library.scan(self.store, [self.dir.name], lambda p: {'duration': 180.0, 'title': 'Real'}), 1)
        row = self.store.tracks()[0]
        self.assertEqual((row['title'], row['duration'], row['rating']), ('Real', 180.0, 5.0))

    def test_songs_known_before_stamps_are_not_all_read_again(self):
        self.touch('a.flac')
        self.store.upsert_track(os.path.join(self.dir.name, 'a.flac'), title='Known', duration=100.0)
        calls = []
        library.scan(self.store, [self.dir.name], lambda p: calls.append(p) or self.fake(p))
        library.scan(self.store, [self.dir.name], lambda p: calls.append(p) or self.fake(p))
        self.assertEqual(calls, [])


@unittest.skipUnless(FFMPEG and library.find_probe(), 'ffmpeg and ffprobe not found')
class RealFiles(unittest.TestCase):
    def test_reads_tags_whatever_their_letter_case(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'song.flac')
            make_song(path, TITLE='Slow Rain', ARTIST='Mira Vale', genre='ambient')
            tags = library.probe_tags(path)
            self.assertEqual((tags['title'], tags['artist'], tags['genre']), ('Slow Rain', 'Mira Vale', 'ambient'))
            self.assertAlmostEqual(tags['duration'], 2.0, delta=0.2)

    def test_a_file_that_is_not_audio_gives_none(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'broken.flac')
            with open(path, 'wb') as f:
                f.write(b'not audio')
            self.assertIsNone(library.probe_tags(path))


if __name__ == '__main__':
    unittest.main()
