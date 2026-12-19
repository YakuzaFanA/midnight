import io
import os
import tempfile
import threading
import unittest
import urllib.error
from unittest import mock

import lyrics

TIMED = '[00:24.09] Last night, I had a dream about you\n[00:27.70] In this dream\n[00:31.46] And it looked like\n'


class LyricsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def test_timed_lyrics_are_saved_as_lrc_and_indexed_for_the_plugin(self):
        track = {'id': r'C:\Music\Daft Punk - Digital Love.flac', 'artist': 'Daft Punk', 'title': 'Digital Love',
                 'album': 'Discovery', 'duration': 301.2}
        asked = []
        file = lyrics.find(self.dir, track, fetch=lambda *a: asked.append(a) or TIMED, probe=lambda p: None)
        self.assertTrue(file.endswith('.lrc'))
        self.assertEqual(asked, [('Daft Punk', 'Digital Love', 'Discovery', 301.2)])
        with open(os.path.join(self.dir, 'lyrics', 'index.tsv'), encoding='utf-8') as f:
            self.assertEqual(f.read(), track['id'] + '\t' + file + '\n')
        # known songs are never fetched again, whatever the case of the path
        again = lyrics.find(self.dir, dict(track, id=track['id'].upper()), fetch=lambda *a: self.fail('fetched'))
        self.assertEqual(again, file)

    def test_saved_lyrics_are_found_after_the_data_folder_moved(self):
        track = {'id': r'C:\Music\moved.flac', 'artist': 'A', 'title': 'T'}
        file = lyrics.find(self.dir, track, fetch=lambda *a: TIMED, probe=lambda p: None)
        index = os.path.join(self.dir, 'lyrics', 'index.tsv')
        with open(index, 'w', encoding='utf-8') as f:   # the index still points into the folder it was in
            f.write(track['id'] + '\t' + os.path.join(r'C:\old', 'lyrics', os.path.basename(file)) + '\n')
        again = lyrics.find(self.dir, track, fetch=lambda *a: self.fail('fetched'), probe=lambda p: self.fail('probed'))
        self.assertEqual(again, file)

    def test_embedded_lyrics_win_and_plain_text_is_saved_as_txt(self):
        track = {'id': r'C:\Music\a.mp3', 'artist': 'A', 'title': 'Words', 'duration': 10}
        file = lyrics.find(self.dir, track, fetch=lambda *a: self.fail('fetched'), probe=lambda p: 'Just words\nno times')
        self.assertTrue(file.endswith('.txt'))

    def test_late_embedded_lyrics_give_way_to_online_lyrics(self):
        track = {'id': 'song.flac', 'title': 'dream', 'duration': 30}
        late = TIMED + '[00:12][00:35:001] A dream\n[00:29] Last line\n'
        file = lyrics.find(self.dir, track, fetch=lambda *a: TIMED, probe=lambda p: late)
        with open(file, encoding='utf-8') as f:
            self.assertEqual(f.read(), TIMED)

    def test_late_online_lyrics_record_a_miss_without_saving(self):
        track = {'id': 'song.flac', 'title': 'dream', 'duration': 30}
        late = '[offset:+4000]\n' + TIMED
        self.assertIsNone(lyrics.find(self.dir, track, fetch=lambda *a: late, probe=lambda p: None, now=1000))
        self.assertEqual(lyrics.read_index(self.dir), {})
        self.assertIsNone(lyrics.find(self.dir, track, fetch=lambda *a: self.fail('retried'),
                                      probe=lambda p: self.fail('probed'), now=1001))

    def test_timed_lyrics_that_fit_are_saved(self):
        for i, (duration, text) in enumerate([
            (31.46, TIMED), (26.46, TIMED), (0, TIMED), (None, TIMED), (358, TIMED),
            (25, TIMED + '[offset:-1460]\n'), (25, TIMED + '[offset:+1000]\n[OFFSET: -1460 ]\n'),
        ]):
            with self.subTest(duration=duration, text=text):
                track = {'id': f'song{i}.flac', 'title': 'dream', 'duration': duration}
                file = lyrics.find(self.dir, track, fetch=lambda *a: self.fail('fetched'), probe=lambda p: text)
                self.assertTrue(file.endswith('.lrc'))

    def test_embedded_lyrics_of_another_version_give_way_to_online_ones_that_sing_the_title(self):
        track = {'id': r'C:\Music\forget.flac', 'artist': 'CeeLo Green', 'title': 'Forget You'}
        file = lyrics.find(self.dir, track, fetch=lambda *a: 'and I am like forget you', probe=lambda p: 'and I am like f you')
        with open(file, encoding='utf-8') as f:
            self.assertIn('forget you', f.read())
        # nothing better online: the embedded words are kept
        other = {'id': r'C:\Music\b.flac', 'artist': 'A', 'title': 'Untitled Mood'}
        file = lyrics.find(self.dir, other, fetch=lambda *a: None, probe=lambda p: 'some words here')
        with open(file, encoding='utf-8') as f:
            self.assertIn('some words', f.read())

    def test_words_put_in_the_file_after_a_miss_are_found_at_once_even_offline(self):
        song = os.path.join(self.dir, 'x.flac')
        open(song, 'wb').close()
        os.utime(song, (500.0, 500.0))
        track = {'id': song, 'artist': 'A', 'title': 'Hello', 'duration': 100}
        self.assertIsNone(lyrics.find(self.dir, track, fetch=lambda *a: None, probe=lambda p: None, now=1000.0))
        words = '[00:01.00] Hello hello\n[00:30.00] Hello world\n[01:20.00] end'
        self.assertIsNone(lyrics.find(self.dir, track, fetch=None, probe=lambda p: words, now=2000.0))   # file unchanged
        os.utime(song, (3000.0, 3000.0))   # the words were put in the file after the miss
        file = lyrics.find(self.dir, track, fetch=lambda *a: self.fail('asked online'), probe=lambda p: words, now=4000.0)
        self.assertIsNotNone(file)
        with open(file, encoding='utf-8') as f:
            self.assertIn('Hello world', f.read())

    def test_a_damaged_miss_date_does_not_stop_the_lookup(self):
        track = {'id': r'C:\Music\x.flac', 'artist': 'A', 'title': 'Hello', 'duration': 100}
        os.makedirs(os.path.join(self.dir, 'lyrics'), exist_ok=True)
        lyrics.write_json(os.path.join(self.dir, 'lyrics', lyrics.MISSES), {track['id']: '2024-01-01'})
        words = '[00:01.00] Hello hello\n[00:30.00] Hello world\n[01:20.00] end'
        self.assertIsNotNone(lyrics.find(self.dir, track, fetch=None, probe=lambda p: words, now=2000.0))

    def test_a_miss_is_remembered_and_retried_after_a_month(self):
        track = {'id': r'C:\Music\x.flac', 'artist': 'A', 'title': 'B'}
        calls = []
        fetch = lambda *a: calls.append(1)  # noqa: E731
        self.assertIsNone(lyrics.find(self.dir, track, fetch=fetch, probe=lambda p: None, now=1000.0))
        self.assertIsNone(lyrics.find(self.dir, track, fetch=fetch, probe=lambda p: None, now=1000.0 + 86400))
        self.assertEqual(len(calls), 1)
        lyrics.find(self.dir, track, fetch=fetch, probe=lambda p: None, now=1000.0 + 31 * 86400)
        self.assertEqual(len(calls), 2)

    def test_lrclib_tries_the_exact_recording_then_searches_without_extras(self):
        asked = []

        def get(endpoint, **query):
            asked.append((endpoint, query.get('track_name')))
            if endpoint == 'search' and query['track_name'] == 'Everything She Wants':
                return [{'duration': 400, 'syncedLyrics': TIMED},          # another version: too long
                        {'duration': 371, 'plainLyrics': 'plain words'},
                        {'duration': 372, 'syncedLyrics': TIMED}]
            return None
        found = lyrics.lrclib('Wham!', 'Everything She Wants (Remix)', None, 370.0, get=get)
        self.assertEqual(found, TIMED.strip())
        self.assertEqual(asked, [('get', 'Everything She Wants (Remix)'), ('search', 'Everything She Wants (Remix)'),
                                 ('search', 'Everything She Wants')])
        self.assertEqual(lyrics.lrclib('A', 'B', get=lambda e, **q: {'instrumental': True}), 'Instrumental')
        self.assertIsNone(lyrics.lrclib('', 'B', get=lambda e, **q: self.fail('asked')))

    def test_explicit_lyrics_filed_under_the_clean_title_give_way_to_the_clean_ones(self):
        explicit = '[00:01.00] I see you driving round town\n[00:02.00] and I am like f you\n[00:03.00] ooh\n'
        clean = '[00:01.00] I see you driving round town\n[00:02.00] and I am like forget you\n[00:03.00] ooh\n'

        def get(endpoint, **query):
            if endpoint == 'get':
                return {'syncedLyrics': explicit}
            return [{'duration': 223, 'syncedLyrics': explicit}, {'duration': 223, 'syncedLyrics': clean}]
        self.assertEqual(lyrics.lrclib('CeeLo Green', 'Forget You', 'The Lady Killer', 223.0, get=get), clean.strip())
        # a song that never sings its title keeps the exact lyrics
        self.assertEqual(lyrics.lrclib('A', 'Untitled Mood', None, 223.0,
                                       get=lambda e, **q: {'syncedLyrics': TIMED} if e == 'get' else []), TIMED.strip())

    def test_remaster_and_feature_extras_are_dropped_for_the_loose_search(self):
        for title, plain in [('Communication (2012 Remastered)', 'Communication'), ('Sunny - 2012 Remaster', 'Sunny'),
                             ('Forget You [feat. X]', 'Forget You'), ('Africa', 'Africa')]:
            self.assertEqual(lyrics.EXTRAS.sub('', title).strip(), plain)

    def test_recheck_swaps_lyrics_that_never_sing_the_title_and_leaves_the_rest(self):
        wrong = {'id': r'C:\Music\forget.flac', 'artist': 'CeeLo Green', 'title': 'Forget You'}
        fine = {'id': r'C:\Music\fine.flac', 'artist': 'A', 'title': 'Fine'}
        old = lyrics.save(self.dir, wrong['id'], 'and I am like f you')
        lyrics.save(self.dir, fine['id'], 'it is all fine today')
        asked = []
        looked, replaced = lyrics.recheck(self.dir, [wrong, fine], gap=0,
                                          fetch=lambda a, t, *r: asked.append(t) or TIMED.replace('In this dream', 'forget you'))
        self.assertEqual((looked, replaced, asked), (1, 1, ['Forget You']))
        self.assertFalse(os.path.exists(old))  # plain words were swapped for timed ones in a new .lrc
        self.assertTrue(lyrics.known(self.dir, wrong['id']).endswith('.lrc'))

    def test_only_a_version_within_two_seconds_counts_and_the_closest_wins(self):
        radio_edit = {'duration': 202.5, 'syncedLyrics': '[00:01.00] a'}
        near = {'duration': 200.8, 'syncedLyrics': '[00:01.00] b'}
        closest = {'duration': 200.2, 'syncedLyrics': '[00:01.00] c'}
        self.assertIsNone(lyrics.best_match([radio_edit], 200.0))
        self.assertIs(lyrics.best_match([radio_edit, near, closest], 200.0), closest)

    def test_fill_library_skips_songs_that_already_have_lyrics(self):
        songs = [{'id': rf'C:\Music\{n}.flac', 'artist': 'A', 'title': n} for n in 'abc']
        lyrics.save(self.dir, songs[0]['id'], TIMED)
        fetched = []
        found = lyrics.fill_library(self.dir, songs, fetch=lambda a, t, *r: fetched.append(t) or 'Plain words here',
                                    probe=lambda p: None, gap=0)
        self.assertEqual((found, fetched), (2, ['b', 'c']))
        self.assertEqual(len(lyrics.read_index(self.dir)), 3)

    def test_failed_lookup_is_not_saved_as_a_miss_and_does_not_overwrite_an_old_one(self):
        track = {'id': r'C:\Music\x.flac', 'artist': 'A', 'title': 'B'}
        err = urllib.error.URLError('offline')
        with mock.patch('urllib.request.urlopen', side_effect=err), mock.patch('time.sleep'):
            self.assertIsNone(lyrics.find(self.dir, track, probe=lambda p: None, now=1000.0))
        self.assertEqual(lyrics.read_json(os.path.join(self.dir, 'lyrics', lyrics.MISSES)), {})
        # a real 404 is saved as a miss, and a failed retry later leaves the old timestamp untouched
        not_found = urllib.error.HTTPError('https://lrclib.net/api/get', 404, 'Not Found', {}, io.BytesIO())
        empty = mock.MagicMock()
        empty.__enter__.return_value.read.return_value = b'[]'
        with mock.patch('urllib.request.urlopen', side_effect=[not_found, empty, empty, empty]):
            self.assertIsNone(lyrics.find(self.dir, track, probe=lambda p: None, now=1000.0))
        misses_file = os.path.join(self.dir, 'lyrics', lyrics.MISSES)
        self.assertEqual(lyrics.read_json(misses_file), {track['id']: 1000.0})
        forbidden = urllib.error.HTTPError('https://lrclib.net/api/get', 403, 'Forbidden', {}, io.BytesIO())
        with mock.patch('urllib.request.urlopen', side_effect=forbidden):
            self.assertIsNone(lyrics.find(self.dir, track, probe=lambda p: None, now=1000.0 + 31 * 86400))
        self.assertEqual(lyrics.read_json(misses_file), {track['id']: 1000.0})

    def test_turning_online_off_stops_fill_library_and_recheck(self):
        songs = [{'id': rf'C:\Music\{n}.flac', 'artist': 'A', 'title': n} for n in 'ab']
        looked = []

        def fetch(artist, title, *rest):
            looked.append(title)
            open(os.path.join(self.dir, 'no_online'), 'w').close()
            return TIMED

        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir}):
            found = lyrics.fill_library(self.dir, songs, fetch=fetch, probe=lambda p: None, gap=0)
        self.assertEqual((found, looked), (1, ['a']))

        os.remove(os.path.join(self.dir, 'no_online'))
        for song in songs:
            lyrics.save(self.dir, song['id'], 'wrong words')
        rechecked = []

        def refetch(artist, title, *rest):
            rechecked.append(title)
            open(os.path.join(self.dir, 'no_online'), 'w').close()
            return TIMED.replace('In this dream', title)

        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir}):
            looked_n, replaced = lyrics.recheck(self.dir, songs, fetch=refetch, gap=0)
        self.assertEqual((looked_n, replaced, rechecked), (1, 1, ['a']))

    def test_fill_library_pauses_only_after_a_real_web_lookup(self):
        songs = [{'id': r'C:\Music\miss.flac', 'artist': 'A', 'title': 'Miss'},
                 {'id': r'C:\Music\tag.flac', 'artist': 'A', 'title': 'Tag'},
                 {'id': r'C:\Music\web.flac', 'artist': 'A', 'title': 'Web'}]
        lyrics.write_json(os.path.join(self.dir, 'lyrics', lyrics.MISSES), {songs[0]['id']: 1000.0})
        with mock.patch('time.time', return_value=1005.0), mock.patch('time.sleep') as sleep:
            found = lyrics.fill_library(self.dir, songs,
                                        fetch=lambda a, t, *r: 'Web lyrics here',
                                        probe=lambda p: 'Tag lyrics here' if 'tag.flac' in p else None,
                                        gap=1.0)
        self.assertEqual(found, 2)
        sleep.assert_called_once_with(1.0)

    def test_concurrent_saves_do_not_lose_index_entries(self):
        barrier = threading.Barrier(2)
        errors = []

        def worker(prefix):
            try:
                barrier.wait()
                for i in range(50):
                    lyrics.save(self.dir, rf'C:\Music\{prefix}_{i}.flac', f'words for {prefix} {i}')
            except BaseException as err:
                errors.append(err)

        threads = [threading.Thread(target=worker, args=('a',)), threading.Thread(target=worker, args=('b',))]
        for t in threads:
            t.start()
        for t in threads:
            t.join(timeout=30)
            self.assertFalse(t.is_alive())
        self.assertEqual(errors, [])
        index = lyrics.read_index(self.dir)
        expected = {os.path.normcase(rf'C:\Music\{p}_{i}.flac') for p in ('a', 'b') for i in range(50)}
        self.assertEqual(set(index), expected)


if __name__ == '__main__':
    unittest.main()
