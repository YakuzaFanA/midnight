import os
import shutil
import subprocess
import tempfile
import threading
import time
import unittest
from unittest import mock

import art
import bpm
import covers
import library
from store import Store

FFMPEG = bpm.find_ffmpeg()


def make_song(folder, name, with_art, album=''):
    song = os.path.join(folder, name)
    tags = ['-metadata', f'album={album}'] if album else []
    if with_art:
        picture = os.path.join(folder, name + '.jpg')
        subprocess.run([FFMPEG, '-v', 'error', '-y', '-f', 'lavfi', '-i', 'color=c=red:s=300x180', '-frames:v', '1', picture], check=True)
        subprocess.run([FFMPEG, '-v', 'error', '-y', '-f', 'lavfi', '-i', 'sine=d=1', '-i', picture, '-map', '0:a', '-map', '1:v',
                        '-c:a', 'flac', '-c:v', 'copy', '-disposition:v', 'attached_pic', *tags, song], check=True)
        os.remove(picture)
    else:
        subprocess.run([FFMPEG, '-v', 'error', '-y', '-f', 'lavfi', '-i', 'sine=d=1', '-c:a', 'flac', *tags, song], check=True)
    return song


@unittest.skipUnless(FFMPEG, 'ffmpeg not found')
class Extract(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.cache = os.path.join(self.dir.name, 'art')

    def test_extracts_a_square_jpeg_from_the_embedded_picture(self):
        out = art.extract_art(make_song(self.dir.name, 'with.flac', True), self.cache)
        self.assertTrue(out.endswith('.jpg'))
        with open(out, 'rb') as f:
            self.assertEqual(f.read(2), b'\xff\xd8')
        probe = shutil.which('ffprobe') or os.path.join(os.path.dirname(FFMPEG), 'ffprobe.exe')
        size = subprocess.run([probe, '-v', 'error', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', out],
                              capture_output=True, text=True).stdout.strip()
        self.assertEqual(size, f'{art.SIZE},{art.SIZE}')

    def test_no_embedded_picture_gives_none_and_leaves_nothing_behind(self):
        self.assertIsNone(art.extract_art(make_song(self.dir.name, 'plain.flac', False), self.cache))
        self.assertEqual(os.listdir(self.cache), [])

    def test_a_neighbouring_image_file_is_not_used(self):
        song = make_song(self.dir.name, 'plain.flac', False)
        with open(os.path.join(self.dir.name, 'cover.jpg'), 'wb') as f:
            f.write(b'\xff\xd8not a cover for this song')
        self.assertIsNone(art.extract_art(song, self.cache))

    def test_the_cover_is_cached_and_refreshed_when_the_file_changes(self):
        song = make_song(self.dir.name, 'with.flac', True)
        first = art.extract_art(song, self.cache)
        stamp = os.path.getmtime(first)
        self.assertEqual(art.extract_art(song, self.cache), first)
        self.assertEqual(os.path.getmtime(first), stamp)
        os.utime(song, (1, 1))
        self.assertNotEqual(art.extract_art(song, self.cache), first)

    def test_missing_and_broken_files_give_none(self):
        self.assertIsNone(art.extract_art(os.path.join(self.dir.name, 'gone.flac'), self.cache))
        broken = os.path.join(self.dir.name, 'broken.flac')
        with open(broken, 'wb') as f:
            f.write(b'not audio')
        self.assertIsNone(art.extract_art(broken, self.cache))

    def album_folder(self, cover='FoLdEr.PnG'):
        folder = os.path.join(self.dir.name, 'Beyonc\u00e9')
        os.mkdir(folder)
        picture = os.path.join(folder, cover)
        subprocess.run([FFMPEG, '-v', 'error', '-f', 'lavfi', '-i', 'color=c=blue:s=300x180',
                        '-frames:v', '1', picture], check=True)
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        self.addCleanup(store.close)
        return store, folder, picture

    def test_single_album_uses_one_cached_folder_cover_after_embedded_art(self):
        store, folder, _ = self.album_folder()
        plain = make_song(folder, 'a\u00e9.flac', False, 'One')
        second = make_song(folder, 'b.flac', False, 'One')
        embedded = make_song(folder, 'c.flac', True, 'One')
        self.assertEqual(library.scan(store, [folder], limit=1), 1)
        image = art.scan(store, self.cache)[plain]
        self.assertTrue(os.path.isfile(image))
        stamp = os.stat(image).st_mtime_ns
        self.assertEqual(library.scan(store, [folder]), 2)
        self.assertEqual(art.scan(store, self.cache), {second: image, embedded: art.extract_art(embedded, self.cache)})
        self.assertEqual(len(os.listdir(self.cache)), 2)
        with mock.patch.object(library, 'probe_tags', side_effect=AssertionError('unchanged album was probed again')):
            self.assertEqual(art.scan(store, self.cache), {})
        self.assertEqual(os.stat(image).st_mtime_ns, stamp)
        self.assertEqual(covers.fill_art(store, self.dir.name, cover=lambda *_: self.fail('looked online'), gap=0), 0)

    def test_songs_outside_the_batch_block_folder_art_for_mixed_or_unknown_albums(self):
        store, folder, _ = self.album_folder('Cover.JPG')
        first = make_song(folder, 'a.flac', False, 'One')
        other = make_song(folder, 'b.flac', False, 'Two')
        self.assertEqual(library.scan(store, [folder], limit=1), 1)
        self.assertEqual(art.scan(store, self.cache), {})
        make_song(folder, 'b.flac', False)
        self.assertEqual(art.scan(store, self.cache), {})
        make_song(folder, 'b.flac', False, 'One')
        with mock.patch.object(library, 'probe_tags', side_effect=lambda path: None if path == other else {'album': 'One'}):
            self.assertEqual(art.scan(store, self.cache), {})
        self.assertIn(first, art.scan(store, self.cache))

    def test_folder_art_replaces_web_art_and_is_cleared_if_the_folder_becomes_mixed(self):
        store, folder, picture = self.album_folder('cover.jpg')
        song = make_song(folder, 'a.flac', False, 'One')
        library.scan(store, [folder])
        os.rename(picture, picture + '.off')
        self.assertEqual(art.scan(store, self.cache), {})
        cover = lambda *_: 'https://example.com/image.jpg'  # noqa: E731
        thumb = lambda *_: 'web_cached.jpg'  # noqa: E731
        self.assertEqual(covers.fill_art(store, self.dir.name, cover=cover, thumb=thumb, gap=0), 1)
        os.rename(picture + '.off', picture)
        self.assertNotEqual(art.scan(store, self.cache)[song], 'web_cached.jpg')
        make_song(folder, 'b.flac', False, 'Two')
        self.assertEqual(art.scan(store, self.cache), {song: None})
        self.assertEqual(covers.fill_art(store, self.dir.name, cover=cover, thumb=thumb, gap=0), 1)

    def test_a_web_download_finishing_after_the_local_scan_keeps_the_folder_cover(self):
        store, folder, picture = self.album_folder()
        song = make_song(folder, 'a.flac', False, 'One')
        library.scan(store, [folder])
        os.rename(picture, picture + '.off')
        art.scan(store, self.cache)

        def download(*_):
            os.rename(picture + '.off', picture)
            self.assertIn(song, art.scan(store, self.cache))
            return 'web_cached.jpg'

        background = Store(store.path)
        self.addCleanup(background.close)
        self.assertEqual(covers.fill_art(background, self.dir.name, cover=lambda *_: 'https://example.com/image.jpg',
                                         thumb=download, gap=0), 0)
        self.assertNotEqual(store.tracks()[0]['art'], 'web_cached.jpg')

    def test_web_fill_checks_for_a_folder_cover_beyond_the_scan_limit(self):
        store, folder, picture = self.album_folder()
        song = make_song(folder, 'a.flac', False, 'One')
        library.scan(store, [folder])
        os.rename(picture, picture + '.off')
        art.scan(store, self.cache)
        os.rename(picture + '.off', picture)
        self.assertEqual(art.scan(store, self.cache, limit=0), {})
        self.assertEqual(covers.fill_art(store, self.dir.name, cover=lambda *_: self.fail('looked online'), gap=0), 1)
        self.assertTrue(os.path.isfile(store.tracks()[0]['art']))

    def test_unusable_cover_files_fall_through_to_the_next_name(self):
        store, folder, picture = self.album_folder('folder.png')
        song = make_song(folder, 'a.flac', False, 'One')
        library.scan(store, [folder])
        for name, contents in [('cover.jpg', b''), ('cover.png', b'\x89PNG\r\n\x1a\ntruncated')]:
            with open(os.path.join(folder, name), 'wb') as f:
                f.write(contents)
        with open(os.path.join(folder, 'folder.jpg'), 'wb') as f:
            f.truncate(64 * 1024 * 1024)
        with mock.patch.object(art, 'MAX_COVER_PIXELS', 100, create=True):
            self.assertEqual(art.scan(store, self.cache), {})
        self.assertIn(song, art.scan(store, self.cache))
        self.assertEqual(len(os.listdir(self.cache)), 1)
        os.rename(picture, picture + '.off')
        self.assertEqual(art.scan(store, self.cache), {song: None})

    def test_unreadable_cover_and_missing_folder_clear_folder_art(self):
        store, folder, picture = self.album_folder()
        song = make_song(folder, 'a.flac', False, 'One')
        library.scan(store, [folder])
        self.assertIn(song, art.scan(store, self.cache))
        def read(path, *args, **kwargs):
            if path == picture:
                raise PermissionError(path)
            return open_file(path, *args, **kwargs)

        open_file = open
        with mock.patch('builtins.open', side_effect=read):
            self.assertEqual(art.scan(store, self.cache), {song: None})
        self.assertIn(song, art.scan(store, self.cache))
        os.rename(folder, folder + '.gone')
        self.assertEqual(art.scan(store, self.cache), {song: None})


class Scan(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.store = Store()
        self.addCleanup(self.store.close)
        self.calls = []

    def song(self, name, **fields):
        path = os.path.join(self.dir.name, name)
        with open(path, 'wb'):
            pass
        self.store.upsert_track(path, **fields)
        return path

    def extractor(self, result):
        def extract(path, cache):
            self.calls.append(path)
            return result
        return extract

    def test_zero_limit_does_not_check_prefetch_candidates(self):
        self.song('song.flac')
        with mock.patch.object(art, '_wants_embedded', wraps=art._wants_embedded) as wants:
            art._prefetch(self.store, 'cache', limit=0)
        wants.assert_not_called()

    def test_stores_the_cover_path_and_skips_songs_that_have_one(self):
        has = self.song('a.flac', art='x.jpg')
        needs = self.song('b.flac')
        found = art.scan(self.store, 'cache', self.extractor('c.jpg'))
        self.assertEqual(found, {needs: 'c.jpg'})
        self.assertNotIn(has, self.calls)
        self.assertEqual({t['id']: t['art'] for t in self.store.tracks()}, {has: 'x.jpg', needs: 'c.jpg'})

    def test_covers_found_again_after_the_data_folder_moved(self):
        cache = os.path.join(self.dir.name, 'art')
        os.makedirs(cache)
        with open(os.path.join(cache, 'c.jpg'), 'wb'):
            pass
        old = os.path.join(self.dir.name, 'old-folder', 'art', 'c.jpg')   # where the folder used to be
        song = self.song('a.flac', art=old)
        self.assertEqual(art.scan(self.store, cache, self.extractor(None)), {song: os.path.join(cache, 'c.jpg')})
        self.assertEqual(self.store.tracks()[0]['art'], os.path.join(cache, 'c.jpg'))

    def test_an_unrelated_file_with_the_same_name_is_not_taken_as_the_cover(self):
        cache = os.path.join(self.dir.name, 'art')
        os.makedirs(cache)
        with open(os.path.join(cache, 'cover.jpg'), 'wb'):
            pass
        elsewhere = os.path.join(self.dir.name, 'somewhere-else', 'cover.jpg')   # gone, and never in the cover folder
        self.song('a.flac', art=elsewhere)
        art.scan(self.store, cache, self.extractor(None))
        self.assertEqual(self.store.tracks()[0]['art'], elsewhere)

    def test_each_song_is_tried_once(self):
        self.song('a.flac')
        art.scan(self.store, 'cache', self.extractor(None))
        art.scan(self.store, 'cache', self.extractor(None))
        self.assertEqual(len(self.calls), 1)

    def test_a_song_whose_file_changed_is_looked_at_again(self):
        song = self.song('a.flac')
        art.scan(self.store, 'cache', self.extractor(None))
        os.utime(song, (1, 1))   # a picture was added to the file
        self.assertEqual(art.scan(self.store, 'cache', self.extractor('new.jpg')), {song: 'new.jpg'})
        os.utime(song, (2, 2))   # and later replaced
        self.assertEqual(art.scan(self.store, 'cache', self.extractor('newer.jpg')), {song: 'newer.jpg'})
        self.assertEqual(art.scan(self.store, 'cache', self.extractor('other.jpg')), {})   # unchanged file
        os.utime(song, (3, 3))   # no picture to read this time: the cover it had stays
        self.assertEqual(art.scan(self.store, 'cache', self.extractor(None)), {})
        self.assertEqual(self.store.tracks()[0]['art'], 'newer.jpg')

    def test_songs_marked_tried_by_older_versions_are_checked_once_more(self):
        song = self.song('a.flac')
        self.store.set_meta(art.TRIED_PREFIX + song, 1)
        self.assertEqual(art.scan(self.store, 'cache', self.extractor('c.jpg')), {song: 'c.jpg'})

    def test_missing_ffmpeg_does_not_mark_songs_as_tried(self):
        song = self.song('a.flac')
        with mock.patch.object(bpm, 'find_ffmpeg', return_value=None):
            self.assertEqual(art.scan(self.store, os.path.join(self.dir.name, 'art')), {})
            self.assertIsNone(self.store.get_meta(art.TRIED_PREFIX + song))
            self.assertEqual(art.scan(self.store, 'cache', self.extractor('c.jpg')), {song: 'c.jpg'})

    def test_old_databases_get_the_new_column(self):
        import sqlite3
        path = os.path.join(self.dir.name, 'old.db')
        old = sqlite3.connect(path)
        old.executescript('create table tracks (id text primary key, title text, artist text, album text, genre text, bpm real, '
                          'duration real, rating real, mood text); insert into tracks (id, title) values (\'x\', \'T\');')
        old.commit()
        old.close()
        store = Store(path)
        self.addCleanup(store.close)
        store.upsert_track('x', art='a.jpg')
        self.assertEqual(store.tracks()[0]['art'], 'a.jpg')


class BatchLimit(unittest.TestCase):
    def test_songs_without_a_picture_count_toward_the_batch_limit(self):
        with tempfile.TemporaryDirectory() as folder:
            store = Store()
            self.addCleanup(store.close)
            for i in range(6):
                song = os.path.join(folder, f'{i}.flac')
                open(song, 'wb').close()
                store.upsert_track(song)
            calls = []
            art.scan(store, os.path.join(folder, 'art'), extract=lambda song, cache: calls.append(song), limit=2)
            self.assertEqual(len(calls), 2)
            art.scan(store, os.path.join(folder, 'art'), extract=lambda song, cache: calls.append(song), limit=10)
            self.assertEqual(len(set(calls)), 6)


@unittest.skipUnless(FFMPEG, 'ffmpeg not found')
class ParallelScan(unittest.TestCase):
    """The first scan of a big library was one ffmpeg after another: songs are now extracted several at a time."""

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.store = Store()
        self.addCleanup(self.store.close)
        self.cache = os.path.join(self.dir.name, 'art')

    def songs(self, count):
        songs = []
        for i in range(count):
            song = make_song(self.dir.name, f'song{i}.flac', True)
            self.store.upsert_track(song)
            songs.append(song)
        return songs

    def test_songs_are_extracted_at_the_same_time_and_every_cover_is_found(self):
        songs = self.songs(8)
        running, most, lock = [0], [0], threading.Lock()
        real = art._thumbnail

        def slow(*args, **kwargs):
            with lock:
                running[0] += 1
                most[0] = max(most[0], running[0])
            time.sleep(0.2)
            try:
                return real(*args, **kwargs)
            finally:
                with lock:
                    running[0] -= 1

        with mock.patch.object(art, '_thumbnail', slow):
            found = art.scan(self.store, self.cache)
        self.assertGreater(most[0], 1)
        self.assertEqual(sorted(found), sorted(songs))
        for song in songs:
            self.assertTrue(os.path.isfile(found[song]))

    def test_the_batch_limit_still_holds_and_nothing_extra_is_marked_tried(self):
        songs = self.songs(6)
        found = art.scan(self.store, self.cache, limit=2)
        self.assertEqual(len(found), 2)
        tried = [s for s in songs if self.store.get_meta(art.TRIED_PREFIX + s)]
        self.assertEqual(len(tried), 2)  # the rest wait for the next run, as before
        self.assertEqual(len(art.scan(self.store, self.cache, limit=10)), 4)

    def test_a_song_without_a_picture_is_still_tried_once(self):
        plain = make_song(self.dir.name, 'plain.flac', False)
        self.store.upsert_track(plain)
        self.songs(3)
        self.assertEqual(len(art.scan(self.store, self.cache)), 3)
        self.assertTrue(self.store.get_meta(art.TRIED_PREFIX + plain))
        self.assertEqual(art.scan(self.store, self.cache), {})


if __name__ == '__main__':
    unittest.main()
