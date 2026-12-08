import json
import os
import tempfile
import time
import unittest
from unittest import mock

import dj
import djcache
from store import Store

os.environ['MIDNIGHT_DJ_NO_PREFETCH'] = '1'


class FakeClient:
    provider = 'local'

    def __init__(self):
        self.calls = 0

    def complete(self, system, user, max_tokens=0):
        self.calls += 1
        return 'Quiet one number %d.' % self.calls


class Cache(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.data = self.dir.name

    def wav(self, path):
        out = djcache.audio_file(self.data, path)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, 'wb') as f:
            f.write(b'RIFF')
        return out

    def test_put_get_and_take_once(self):
        song = 'C:\\Music\\One.flac'
        djcache.put(self.data, song, 'Hello there.', self.wav(song))
        self.assertEqual(djcache.get(self.data, 'c:\\music\\one.flac')['text'], 'Hello there.')
        taken = djcache.take(self.data, song)
        self.assertEqual(taken['text'], 'Hello there.')
        self.assertIsNone(djcache.get(self.data, song))
        self.assertTrue(os.path.exists(taken['audio']))

    def test_entry_without_audio_is_not_used(self):
        song = 'C:\\Music\\Two.flac'
        djcache.put(self.data, song, 'No voice.', djcache.audio_file(self.data, song))
        self.assertIsNone(djcache.get(self.data, song))

    def test_never_more_than_ten_and_the_oldest_go_first(self):
        for i in range(14):
            song = 'C:\\Music\\%02d.flac' % i
            djcache.put(self.data, song, 'Line %d.' % i, self.wav(song))
            os.utime(djcache.entry_file(self.data, song), (1000 + i, 1000 + i))
            djcache.evict(self.data)
        self.assertEqual(djcache.count(self.data), djcache.MAX_ENTRIES)
        self.assertIsNone(djcache.get(self.data, 'C:\\Music\\00.flac'))
        self.assertFalse(os.path.exists(djcache.audio_file(self.data, 'C:\\Music\\00.flac')))
        self.assertIsNotNone(djcache.get(self.data, 'C:\\Music\\13.flac'))

    def test_upcoming_follows_the_list_order_and_wraps(self):
        order = ['a', 'b', 'c', 'd']
        self.assertEqual(djcache.upcoming(order, 'b', 10), ['c', 'd', 'a'])
        self.assertEqual(djcache.upcoming(order, 'd', 2), ['a', 'b'])
        self.assertEqual(djcache.upcoming(order, 'zzz', 2), ['a', 'b'])
        self.assertEqual(djcache.upcoming([], 'a'), [])

    def test_only_one_prefetcher_and_a_stale_lock_is_taken_over(self):
        self.assertTrue(djcache.acquire_lock(self.data))
        self.assertFalse(djcache.acquire_lock(self.data))
        djcache.release_lock(self.data)
        self.assertTrue(djcache.acquire_lock(self.data))
        self.assertTrue(djcache.acquire_lock(self.data, now=time.time() + djcache.LOCK_STALE_SECONDS + 5))
        djcache.release_lock(self.data)

    def test_spent_audio_is_pruned_but_cached_audio_is_kept(self):
        kept = 'C:\\Music\\Kept.flac'
        djcache.put(self.data, kept, 'Kept.', self.wav(kept))
        spent = self.wav('C:\\Music\\Spent.flac')
        djcache.prune_spent_audio(self.data, now=time.time() + djcache.SPENT_AUDIO_SECONDS + 5)
        self.assertFalse(os.path.exists(spent))
        self.assertTrue(os.path.exists(djcache.audio_file(self.data, kept)))

    def test_keep_only_removes_stale_entries_and_keeps_set_entries(self):
        self.assertEqual(djcache.keep_only(self.data, []), 0)
        songs = [f'C:\\Music\\Track{i}.flac' for i in range(4)]
        for i, song in enumerate(songs):
            djcache.put(self.data, song, f'Intro {i}.', self.wav(song))
        spent_wav = self.wav('C:\\Music\\PlayingNow.flac')
        self.assertTrue(djcache.acquire_lock(self.data))

        removed = djcache.keep_only(self.data, [songs[1].lower(), songs[3], 'C:\\Music\\Unfetched.flac'])
        self.assertEqual(removed, 2)
        self.assertEqual(djcache.count(self.data), 2)
        for stale in (songs[0], songs[2]):
            self.assertIsNone(djcache.get(self.data, stale))
            self.assertFalse(os.path.exists(djcache.entry_file(self.data, stale)))
            self.assertFalse(os.path.exists(djcache.audio_file(self.data, stale)))
        for kept in (songs[1], songs[3]):
            self.assertIsNotNone(djcache.get(self.data, kept))
            self.assertTrue(os.path.exists(djcache.audio_file(self.data, kept)))
        self.assertTrue(os.path.exists(spent_wav))
        self.assertTrue(os.path.exists(os.path.join(djcache.folder(self.data), djcache.LOCK_FILE)))
        djcache.release_lock(self.data)


class Prefetch(unittest.TestCase):
    def setUp(self):
        # These tests are about the stock itself, so here Midnight talks on every song (how often he talks in a set
        # has its own test in test_dj)
        every_song = mock.patch.multiple(dj, TALK_CYCLE=1, TALK_SLOTS=(0,))
        every_song.start()
        self.addCleanup(every_song.stop)
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.data = self.dir.name
        self.store = Store()
        self.addCleanup(self.store.close)
        self.songs = ['C:\\Music\\s%02d.flac' % i for i in range(14)]
        rows = ['P\tDJ\tdj']
        for i, song in enumerate(self.songs):
            self.store.upsert_track(song, title='Song %d' % i, artist='Artist %d' % i, genre='ambient', bpm=80)
            rows.append('T\t%s\tSong %d\tArtist %d\tambient\t80\t200\t' % (song, i, i))
        with open(os.path.join(self.data, 'home.tsv'), 'w', encoding='utf-8') as f:
            f.write('\n'.join(rows) + '\n')
        self.spoken = []

    def speak(self, text, out):
        self.spoken.append(out)
        with open(out, 'wb') as f:
            f.write(b'RIFF')
        return out

    def test_fills_the_cache_ahead_up_to_ten_in_list_order(self):
        made = dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak, hour=21)
        self.assertEqual(made, djcache.MAX_ENTRIES)
        self.assertEqual(djcache.count(self.data), djcache.MAX_ENTRIES)
        for song in self.songs[1:11]:
            self.assertIsNotNone(djcache.get(self.data, song))
        self.assertIsNone(djcache.get(self.data, self.songs[11]))
        self.assertEqual(dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak), 0)

    def test_stale_intros_never_block_the_next_songs(self):
        # A full cache of intros for songs already passed (or far behind) must not stop the next intros being made
        dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak, hour=21)   # songs 1..10
        self.spoken.clear()
        made = dj.prefetch(self.store, self.data, FakeClient(), self.songs[9], speak=self.speak, hour=21)
        # The next ten after song 9 (the list wraps): 10..13 and 0..5; 10 and 1..5 were ready, so 11, 12, 13 are made
        # (song 0 starts the set and only ever gets the opening)
        self.assertEqual(made, 3)
        self.assertIsNone(djcache.get(self.data, self.songs[0]))
        djcache_full = djcache.MAX_ENTRIES - 1                          # the window minus the set's first song
        self.assertEqual(self.spoken[0], djcache.audio_file(self.data, self.songs[11]))  # the very next missing one first
        self.assertIsNotNone(djcache.get(self.data, self.songs[10]))     # the next song is ready
        for passed in self.songs[6:9]:
            self.assertIsNone(djcache.get(self.data, passed))            # passed songs are dropped
        self.assertEqual(djcache.count(self.data), djcache_full)

    def test_the_ready_index_lists_every_ready_intro_for_instant_skips(self):
        dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak, hour=21)
        index = os.path.join(djcache.folder(self.data), djcache.INDEX_FILE)

        def rows():
            with open(index, encoding='utf-8') as f:
                return [line.rstrip('\n').split('\t') for line in f]
        listed = rows()
        self.assertEqual(sorted(r[0] for r in listed), sorted(self.songs[1:11]))
        self.assertTrue(all(len(r) == 3 and os.path.exists(r[1]) and r[2] for r in listed))
        djcache.take(self.data, self.songs[3])                   # used by the engine: gone from the index
        self.assertNotIn(self.songs[3], [r[0] for r in rows()])
        djcache.keep_only(self.data, self.songs[5:8])
        self.assertEqual(sorted(r[0] for r in rows()), sorted(self.songs[5:8]))

    def test_stops_when_the_voice_is_not_ready_or_the_dj_is_off(self):
        self.assertEqual(dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=lambda t, o: None), 0)
        self.assertEqual(djcache.count(self.data), 0)
        open(os.path.join(self.data, dj.OFF_FILE), 'w').close()
        self.assertEqual(dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak), 0)
        self.assertEqual(self.spoken, [])

    def test_does_not_run_while_another_prefetcher_holds_the_lock(self):
        self.assertTrue(djcache.acquire_lock(self.data))
        self.assertEqual(dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak), 0)
        djcache.release_lock(self.data)

    def test_run_serves_a_cached_intro_at_once_without_asking_the_model(self):
        dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak, hour=21)
        open(os.path.join(self.data, dj.SET_FILE), 'w').close()
        client = FakeClient()
        spoken = []
        line = dj.run(self.store, self.data, self.songs[1], client, now=500, hour=21, tts=lambda *a: spoken.append(a))
        self.assertTrue(line)
        self.assertEqual(client.calls, 0)
        self.assertEqual(spoken, [])
        with open(os.path.join(self.data, dj.LINE_FILE), encoding='utf-8') as f:
            entry = json.load(f)
        self.assertEqual(entry['path'], self.songs[1])
        self.assertEqual(entry['audio'], djcache.audio_file(self.data, self.songs[1]))
        self.assertIsNone(djcache.get(self.data, self.songs[1]))

    def test_the_next_intro_is_left_ready_with_the_id_the_next_line_will_get(self):
        dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], speak=self.speak, hour=21)
        with open(os.path.join(self.data, dj.NEXT_FILE), encoding='utf-8') as f:
            ready = json.load(f)
        self.assertEqual(ready['path'], self.songs[1])
        self.assertEqual(ready['audio'], djcache.audio_file(self.data, self.songs[1]))
        self.assertTrue(ready['text'])
        open(os.path.join(self.data, dj.SET_FILE), 'w').close()
        dj.run(self.store, self.data, self.songs[1], FakeClient(), now=500, hour=21)
        with open(os.path.join(self.data, dj.LINE_FILE), encoding='utf-8') as f:
            spoken = json.load(f)
        self.assertEqual(spoken['id'], ready['id'])
        self.assertEqual(spoken['text'], ready['text'])
        with open(os.path.join(self.data, dj.NEXT_FILE), encoding='utf-8') as f:
            after = json.load(f)
        self.assertEqual(after['path'], self.songs[2])
        self.assertEqual(after['id'], spoken['id'] + 1)

    def test_no_ready_intro_leaves_no_next_file(self):
        with open(os.path.join(self.data, dj.NEXT_FILE), 'w') as f:
            f.write('{}')
        self.assertIsNone(dj.write_next(self.data, self.songs[0]))
        self.assertFalse(os.path.exists(os.path.join(self.data, dj.NEXT_FILE)))

    def test_prefetch_never_uses_the_cloud_voice(self):
        with open(dj.__file__, encoding='utf-8') as f:
            source = f.read()
        body = source[source.index('def prefetch('):source.index('def spawn_prefetch(')]
        self.assertIn('_wait_for_local_voice', body)
        self.assertNotIn('tts_api.synthesize(', body)
        waiter = source[source.index('def _wait_for_local_voice('):source.index('def prewarm(')]
        self.assertIn('synthesize_local', waiter)
        self.assertNotIn('tts_api.synthesize(', waiter)

    def test_waits_for_a_voice_that_shut_down_to_load_again(self):
        # The voice frees the graphics card soon after its last line; the next top-up must wait for it, not give up
        starting = [None, None, None]   # the voice is still loading for the first three tries

        def restarting(text, out):
            return starting.pop() if starting else self.speak(text, out)
        with mock.patch.object(dj.tts_api, 'synthesize_local', side_effect=restarting), \
                mock.patch.object(dj.time, 'sleep') as sleep:
            made = dj.prefetch(self.store, self.data, FakeClient(), self.songs[0], hour=21)
        self.assertEqual(made, djcache.MAX_ENTRIES)
        self.assertEqual(sleep.call_count, 3)


if __name__ == '__main__':
    unittest.main()
