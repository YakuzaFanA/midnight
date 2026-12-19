import io
import os
import tempfile
import threading
import unittest
import urllib.error
from unittest import mock

import covers


class _FakeStore:
    def __init__(self, rows, meta):
        self.rows, self.meta = rows, meta

    def tracks(self):
        return [dict(r) for r in self.rows.values()]

    def get_meta(self, key):
        return self.meta.get(key)

    def set_meta(self, key, value):
        self.meta[key] = str(value)

    def set_art_if_missing(self, track_id, image):
        if self.rows[track_id].get('art'):
            return False
        self.rows[track_id]['art'] = image
        return True


class CoversTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def test_a_close_match_gives_the_archive_image_and_is_listed_for_the_plugin(self):
        asked = []

        def get(path, **query):
            asked.append(query['query'])
            return {'release-groups': [{'id': 'abc', 'score': 100}]}
        url = covers.musicbrainz('Daft Punk', 'Discovery', get=get, check=lambda u: u.replace('coverartarchive.org', 'img'))
        self.assertEqual(url, 'https://img/release-group/abc/front-250')
        self.assertEqual(asked, ['releasegroup:"Discovery" AND artist:"Daft Punk"'])
        self.assertEqual(covers.musicbrainz('A', 'B', get=lambda p, **q: {'release-groups': [{'id': 'x', 'score': 80}]}), '')

    def test_itunes_is_used_only_when_artist_and_album_match(self):
        results = {'results': [
            {'artistName': 'Yoon Jong Shin', 'collectionName': 'Manhattan in the Rain', 'artworkUrl100': 'https://a/x/100x100bb.jpg'},
            {'artistName': 'Kingo Hamada', 'collectionName': 'FEEL THE NIGHT', 'artworkUrl100': 'https://a/y/100x100bb.jpg'},
            {'artistName': 'Kingo Hamada', 'collectionName': 'Manhattan In The Rain (Remastered)',
             'artworkUrl100': 'https://a/z/100x100bb.jpg'}]}
        self.assertEqual(covers.itunes('Kingo Hamada', 'Manhattan in the Rain', get=lambda term: results),
                         'https://a/z/512x512bb.jpg')
        self.assertEqual(covers.itunes('Kingo Hamada', 'Midnight Cruisin', get=lambda term: results), '')
        self.assertEqual(covers.itunes('A', 'B', get=lambda term: None), '')

    def test_each_album_is_looked_up_once_and_misses_are_retried_after_a_month(self):
        calls = []
        look = lambda a, b: calls.append((a, b)) or 'https://img/cover.jpg'  # noqa: E731
        one = {'id': r'C:\Music\1.flac', 'artist': 'Katy Perry;Snoop Dogg', 'album': 'Teenage Dream'}
        two = dict(one, id=r'C:\Music\2.flac')
        self.assertEqual(covers.find(self.dir, one, look=look), 'https://img/cover.jpg')
        self.assertEqual(covers.find(self.dir, two, look=look), 'https://img/cover.jpg')
        self.assertEqual(calls, [('Katy Perry', 'Teenage Dream')])
        self.assertEqual(len(covers.read_index(self.dir)), 2)
        none = {'id': r'C:\Music\3.flac', 'artist': 'A', 'album': 'Rare'}
        self.assertIsNone(covers.find(self.dir, none, look=lambda a, b: '', now=1000.0))
        self.assertIsNone(covers.find(self.dir, none, look=lambda a, b: self.fail('asked again'), now=2000.0))
        self.assertEqual(covers.find(self.dir, none, look=lambda a, b: 'https://img/rare.jpg', now=1000.0 + 31 * 86400),
                         'https://img/rare.jpg')
        self.assertIsNone(covers.find(self.dir, {'id': r'C:\Music\4.flac', 'artist': 'A'}, look=lambda a, b: self.fail()))

    def test_a_song_without_an_album_is_found_by_artist_and_title(self):
        results = {'results': [
            {'artistName': 'Toby Fox', 'trackName': 'MEGALOVANIA (Pegboard Nerds Remix)', 'artworkUrl100': 'https://a/r/100x100bb.jpg'},
            {'artistName': 'Kenta Matsuba', 'trackName': 'Megalovania', 'artworkUrl100': 'https://a/k/100x100bb.jpg'},
            {'artistName': 'Toby Fox', 'trackName': 'Megalovania', 'artworkUrl100': 'https://a/t/100x100bb.jpg'}]}
        asked = []
        get = lambda term, entity: asked.append(entity) or results  # noqa: E731
        self.assertEqual(covers.itunes_song('Toby Fox', 'MEGALOVANIA', get=get), 'https://a/t/512x512bb.jpg')
        self.assertEqual(asked, ['song'])
        self.assertEqual(covers.itunes_song('Toby Fox', 'Spider Dance', get=get), '')
        song = {'id': 'megalovania.flac', 'artist': 'Toby Fox', 'title': 'Megalovania'}
        calls = []
        look_song = lambda a, t: calls.append(t) or 'https://a/t/512x512bb.jpg'  # noqa: E731
        self.assertEqual(covers.web_cover(self.dir, song, look=lambda a, b: self.fail(), look_song=look_song),
                         'https://a/t/512x512bb.jpg')
        covers.web_cover(self.dir, song, look=lambda a, b: self.fail(), look_song=look_song)
        self.assertEqual(calls, ['Megalovania'])  # looked up once

    def test_a_compilation_that_finds_nothing_is_looked_up_by_song(self):
        song = {'path': 'c.flac', 'artist': 'Weezer', 'title': 'Buddy Holly', 'album': 'Nu Rock'}
        found = covers.web_cover(self.dir, song, look=lambda artist, album: '', look_song=lambda artist, title: 'https://x/y.jpg')
        self.assertEqual(found, 'https://x/y.jpg')

    def test_fill_art_gives_songs_without_a_cover_their_web_cover_once(self):
        rows = {'own.flac': {'id': 'own.flac', 'art': 'own.jpg'},
                'none.flac': {'id': 'none.flac', 'artist': 'A', 'album': 'B'},
                'new.flac': {'id': 'new.flac', 'artist': 'A', 'album': 'C'}}
        store = _FakeStore(rows, {'art_tried:none.flac': '1', 'art_tried:own.flac': '1'})
        covered = []
        cover = lambda d, t: covered.append(t['id']) or 'https://img/b.jpg'  # noqa: E731
        found = covers.fill_art(store, self.dir, cover=cover, thumb=lambda link, folder: 'web_b.jpg', gap=0, now=1000.0)
        # only the song whose embedded cover was looked for and not found; never one with its own cover or not yet checked
        self.assertEqual((found, covered), (1, ['none.flac']))
        self.assertEqual(store.rows['none.flac']['art'], 'web_b.jpg')
        store.rows['none.flac'].pop('art')
        # tried a moment ago: not looked up again until a month has passed
        self.assertEqual(covers.fill_art(store, self.dir, cover=cover, thumb=lambda l, f: 'x', gap=0, now=2000.0), 0)
        self.assertEqual(covers.fill_art(store, self.dir, cover=cover, thumb=lambda l, f: 'x', gap=0,
                                         now=1000.0 + 31 * 86400), 1)

    def test_prefill_finds_every_cover_ahead_and_waits_only_after_real_lookups(self):
        songs = [{'id': 'a1.flac', 'artist': 'A', 'album': 'One'}, {'id': 'a2.flac', 'artist': 'A', 'album': 'One'},
                 {'id': 'b.flac', 'artist': 'B', 'title': 'Single'}, {'id': 'x.flac'}]
        looked, slept = [], []
        import time as real_time
        sleep, real_time.sleep = real_time.sleep, slept.append
        try:
            found = covers.prefill(self.dir, songs, look=lambda a, b: looked.append(b) or 'https://img/one.jpg',
                                   look_song=lambda a, t: looked.append(t) or 'https://img/single.jpg', gap=3.0)
        finally:
            real_time.sleep = sleep
        self.assertEqual((found, looked), (3, ['One', 'Single']))
        self.assertEqual(slept, [3.0, 3.0])  # two real lookups; the second song of the album and the untagged one wait for nothing
        self.assertEqual(len(covers.read_index(self.dir)), 3)

    def test_failed_lookup_is_not_cached_and_fill_art_does_not_mark_it_tried(self):
        store = _FakeStore({'a.flac': {'id': 'a.flac', 'artist': 'A', 'album': 'One'},
                            'b.flac': {'id': 'b.flac', 'artist': 'B', 'title': 'Single'}},
                           {'art_tried:a.flac': '1', 'art_tried:b.flac': '1'})
        err = urllib.error.HTTPError('https://itunes.apple.com/search', 429, 'Too Many Requests', {}, io.BytesIO())
        with mock.patch('urllib.request.urlopen', side_effect=err), mock.patch('time.sleep'):
            self.assertEqual(covers.album_cover(self.dir, store.rows['a.flac'], now=1000.0), '')
            self.assertEqual(covers.web_cover(self.dir, store.rows['b.flac'], now=1000.0), '')
            self.assertEqual(covers.fill_art(store, self.dir, thumb=lambda l, f: 'x', gap=0, now=1000.0), 0)
        self.assertEqual(covers.read_json(os.path.join(self.dir, covers.CACHE)), {})
        self.assertNotIn(covers.WEB_TRIED + 'a.flac', store.meta)
        self.assertNotIn(covers.WEB_TRIED + 'b.flac', store.meta)

        # an expired saved miss is not overwritten when a retry fails
        covers.write_json(os.path.join(self.dir, covers.CACHE), {'a|one': {'url': '', 'at': 1000.0}})
        store.set_meta(covers.WEB_TRIED + 'a.flac', 1000.0)
        with mock.patch('urllib.request.urlopen', side_effect=urllib.error.URLError('offline')):
            self.assertEqual(covers.fill_art(store, self.dir, thumb=lambda l, f: 'x', gap=0, now=1000.0 + 31 * 86400), 0)
        self.assertEqual(covers.read_json(os.path.join(self.dir, covers.CACHE))['a|one'], {'url': '', 'at': 1000.0})
        self.assertEqual(store.get_meta(covers.WEB_TRIED + 'a.flac'), '1000.0')

    def test_itunes_being_down_leaves_the_other_source(self):
        with mock.patch('covers.itunes', side_effect=covers.musicfacts.FetchError('down')):
            with mock.patch('covers.musicbrainz', return_value='https://img/a.jpg'):
                self.assertEqual(covers.lookup('A', 'One'), 'https://img/a.jpg')
            with mock.patch('covers.musicbrainz', return_value=''), self.assertRaises(covers.musicfacts.FetchError):
                covers.lookup('A', 'One')

    def test_a_cover_that_could_not_be_downloaded_is_tried_again(self):
        store = _FakeStore({'a.flac': {'id': 'a.flac', 'artist': 'A', 'album': 'One'}}, {'art_tried:a.flac': '1'})
        link = lambda d, t: 'https://img/a.jpg'
        self.assertEqual(covers.fill_art(store, self.dir, cover=link, thumb=lambda l, f: None, gap=0, now=1000.0), 0)
        self.assertEqual(covers.fill_art(store, self.dir, cover=link, thumb=lambda l, f: 'a.jpg', gap=0, now=1001.0), 1)

    def test_turning_online_off_stops_fill_art_and_prefill(self):
        store = _FakeStore({'a.flac': {'id': 'a.flac', 'artist': 'A', 'album': 'One'},
                            'b.flac': {'id': 'b.flac', 'artist': 'B', 'album': 'Two'}},
                           {'art_tried:a.flac': '1', 'art_tried:b.flac': '1'})
        looked = []

        def cover(d, t):
            looked.append(t['id'])
            open(os.path.join(self.dir, 'no_online'), 'w').close()
            return 'https://img/a.jpg'

        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir}):
            found = covers.fill_art(store, self.dir, cover=cover, thumb=lambda l, f: 'a.jpg', gap=0, now=1000.0)
        self.assertEqual((found, looked), (1, ['a.flac']))

        os.remove(os.path.join(self.dir, 'no_online'))
        prefilled = []

        def look(a, b):
            prefilled.append(b)
            open(os.path.join(self.dir, 'no_online'), 'w').close()
            return 'https://img/one.jpg'

        songs = [{'id': 'a.flac', 'artist': 'A', 'album': 'One'}, {'id': 'b.flac', 'artist': 'B', 'album': 'Two'}]
        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir}):
            count = covers.prefill(self.dir, songs, look=look, gap=0)
        self.assertEqual((count, prefilled), (1, ['One']))

    def test_fill_art_pauses_only_after_a_real_web_lookup(self):
        store = _FakeStore({'a1.flac': {'id': 'a1.flac', 'artist': 'A', 'album': 'One'},
                            'a2.flac': {'id': 'a2.flac', 'artist': 'A', 'album': 'One'},
                            'b.flac': {'id': 'b.flac', 'artist': 'B', 'album': 'Miss'}},
                           {'art_tried:a1.flac': '1', 'art_tried:a2.flac': '1', 'art_tried:b.flac': '1'})
        covers.write_json(os.path.join(self.dir, covers.CACHE), {'b|miss': {'url': '', 'at': 1000.0}})
        slept = []
        itunes_hit = b'{"results": [{"artistName": "A", "collectionName": "One", "artworkUrl100": "https://img/100x100bb.jpg"}]}'

        def fake_open(req, timeout=15):
            resp = mock.MagicMock()
            resp.__enter__.return_value.read.return_value = itunes_hit if b'One' in req.full_url.encode() else b'{"results": [], "release-groups": []}'
            return resp

        with mock.patch('urllib.request.urlopen', side_effect=fake_open) as opened, \
                mock.patch('time.sleep', side_effect=slept.append):
            found = covers.fill_art(store, self.dir, thumb=lambda l, f: 'one.jpg', gap=3.0, now=1005.0)
        self.assertEqual(found, 2)
        self.assertEqual(opened.call_count, 1)
        self.assertEqual(slept, [3.0])

    def test_prefill_reads_covers_json_once_per_run(self):
        covers.write_json(os.path.join(self.dir, covers.CACHE), {'a|one': {'url': 'https://img/one.jpg', 'at': 1000.0}})
        songs = [
            {'id': 'a1.flac', 'artist': 'A', 'album': 'One'},
            {'id': 'a2.flac', 'artist': 'A', 'album': 'One'},
            {'id': 'b1.flac', 'artist': 'B', 'album': 'Two'},
            {'id': 'b2.flac', 'artist': 'B', 'album': 'Two'},
            {'id': 'c1.flac', 'artist': 'C', 'title': 'Single'},
        ]
        with mock.patch.object(covers, 'read_json', wraps=covers.read_json) as reader:
            found = covers.prefill(
                self.dir, songs,
                look=lambda a, b: f'https://img/{b.lower()}.jpg',
                look_song=lambda a, t: f'https://img/{t.lower()}.jpg',
                gap=0,
            )
        self.assertEqual(found, 5)
        # one read at the start, then one more only after each real lookup (two of them: album Two and the single)
        self.assertEqual(reader.call_count, 3)

    def test_prefill_does_not_save_over_an_album_another_run_added(self):
        path = os.path.join(self.dir, covers.CACHE)
        covers.write_json(path, {'a|one': {'url': 'https://img/one.jpg', 'at': 1000.0}})
        songs = [{'id': 'a1.flac', 'artist': 'A', 'album': 'One'}, {'id': 'b1.flac', 'artist': 'B', 'album': 'Two'}]

        def look(artist, album):
            # another process (a song start) saves its own album while prefill is looking this one up
            saved = covers.read_json(path)
            saved['z|other'] = {'url': 'https://img/other.jpg', 'at': 1000.0}
            covers.write_json(path, saved)
            return f'https://img/{album.lower()}.jpg'

        covers.prefill(self.dir, songs, look=look, look_song=look, gap=0)
        saved = covers.read_json(path)
        self.assertIn('z|other', saved)
        self.assertIn('b|two', saved)
        self.assertIn('a|one', saved)

    def test_concurrent_finds_do_not_lose_index_entries(self):
        barrier = threading.Barrier(2)
        errors = []
        look = lambda a, b: 'https://img/cover.jpg'  # noqa: E731

        def worker(prefix):
            try:
                barrier.wait()
                for i in range(50):
                    track = {'id': rf'C:\Music\{prefix}_{i}.flac', 'artist': 'Artist', 'album': 'Album'}
                    cache = {'artist|album': {'url': 'https://img/cover.jpg', 'at': 1000.0}}
                    url = covers.find(self.dir, track, look=look, now=1000.0, cache=cache)
                    self.assertEqual(url, 'https://img/cover.jpg')
            except BaseException as err:
                errors.append(err)

        threads = [threading.Thread(target=worker, args=('a',)), threading.Thread(target=worker, args=('b',))]
        for t in threads:
            t.start()
        for t in threads:
            t.join(timeout=30)
            self.assertFalse(t.is_alive())
        self.assertEqual(errors, [])
        index = covers.read_index(self.dir)
        expected = {os.path.normcase(rf'C:\Music\{p}_{i}.flac') for p in ('a', 'b') for i in range(50)}
        self.assertEqual(set(index), expected)


if __name__ == '__main__':
    unittest.main()
