import array
import math
import os
import random
import tempfile
import unittest
from unittest import mock
import wave

import bpm
from store import Store


def click_track(tempo, seconds, rate=bpm.RATE):
    samples = array.array('h', [0]) * int(rate * seconds)
    period = rate * 60 / tempo
    rng = random.Random(1)
    beat = 0
    while True:
        start = int(beat * period)
        if start + 400 >= len(samples):
            break
        for i in range(400):
            samples[start + i] = int(18000 * math.exp(-i / 60) * math.sin(i * 0.6) + rng.gauss(0, 300))
        beat += 1
    return samples


def write_wav(path, samples, rate=bpm.RATE):
    with wave.open(path, 'wb') as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(samples.tobytes())


class Estimate(unittest.TestCase):
    def test_finds_the_tempo_of_a_steady_beat(self):
        for tempo in (75, 90, 100, 128, 150):
            with self.subTest(tempo=tempo):
                found = bpm.estimate(click_track(tempo, 40).tobytes())
                self.assertAlmostEqual(found, tempo, delta=2)

    def test_very_fast_beats_may_come_back_at_half_speed(self):
        found = bpm.estimate(click_track(175, 40).tobytes())
        self.assertTrue(abs(found - 175) <= 2 or abs(found - 87.5) <= 2, found)

    def test_silence_has_no_tempo(self):
        self.assertIsNone(bpm.estimate(bytes(2 * bpm.RATE * 30)))

    def test_too_short_has_no_tempo(self):
        self.assertIsNone(bpm.estimate(click_track(120, 3).tobytes()))

    def test_noise_without_a_beat_does_not_crash(self):
        rng = random.Random(2)
        noise = array.array('h', [int(rng.gauss(0, 3000)) for _ in range(bpm.RATE * 20)])
        result = bpm.estimate(noise.tobytes())
        self.assertTrue(result is None or bpm.MIN_BPM <= result <= bpm.MAX_BPM)

    @unittest.skipUnless(bpm.find_ffmpeg(), 'ffmpeg not found')
    def test_decodes_a_real_file_through_ffmpeg(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'click.wav')
            write_wav(path, click_track(128, 60))
            self.assertAlmostEqual(bpm.estimate_file(path), 128, delta=2)

    @unittest.skipUnless(bpm.find_ffmpeg(), 'ffmpeg not found')
    def test_unreadable_files_give_none(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'broken.flac')
            with open(path, 'wb') as f:
                f.write(b'not audio')
            self.assertIsNone(bpm.estimate_file(path))


class Scan(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.store = Store()
        self.addCleanup(self.store.close)
        self.calls = []

    def file(self, name, **fields):
        path = os.path.join(self.folder.name, name)
        open(path, 'wb').close()
        self.store.upsert_track(path, **fields)
        return path

    def analyzer(self, tempo):
        def analyze(path):
            self.calls.append(path)
            return tempo
        return analyze

    def test_fills_in_missing_tempos_only(self):
        tagged = self.file('a.flac', bpm=129)
        untagged = self.file('b.flac')
        found = bpm.scan(self.store, self.analyzer(100))
        self.assertEqual(found, {untagged: 100})
        self.assertNotIn(tagged, self.calls)
        self.assertEqual({t['id']: t['bpm'] for t in self.store.tracks()}, {tagged: 129, untagged: 100})

    def test_each_track_is_tried_once_even_when_nothing_is_found(self):
        self.file('a.flac')
        bpm.scan(self.store, self.analyzer(None))
        bpm.scan(self.store, self.analyzer(None))
        self.assertEqual(len(self.calls), 1)

    def test_missing_files_are_skipped(self):
        self.store.upsert_track(os.path.join(self.folder.name, 'gone.flac'))
        self.assertEqual(bpm.scan(self.store, self.analyzer(100)), {})
        self.assertEqual(self.calls, [])

    def test_songs_with_no_tempo_count_toward_the_limit(self):
        for name in 'abcd':
            self.file(name + '.flac')
        bpm.scan(self.store, self.analyzer(None), limit=2)
        self.assertEqual(len(self.calls), 2)

    def test_limit(self):
        for name in 'abc':
            self.file(name + '.flac')
        self.assertEqual(len(bpm.scan(self.store, self.analyzer(100), limit=2)), 2)

    def test_a_configured_ffmpeg_that_is_gone_counts_as_missing(self):
        with mock.patch.dict(os.environ, {'FFMPEG': os.path.join('gone', 'ffmpeg.exe')}):
            self.assertIsNone(bpm.find_ffmpeg())

    def test_missing_ffmpeg_does_not_mark_tracks_as_tried(self):
        song = self.file('a.flac')
        with mock.patch.object(bpm, 'find_ffmpeg', return_value=None):
            self.assertEqual(bpm.scan(self.store), {})
            self.assertIsNone(self.store.get_meta(bpm.TRIED_PREFIX + song))
            self.assertEqual(bpm.scan(self.store, self.analyzer(120)), {song: 120})


if __name__ == '__main__':
    unittest.main()
