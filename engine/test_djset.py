import datetime
import unittest
from collections import Counter

import djset
import taste
from store import Store

NOW = 1_000_000_000
DAY = 86400
TODAY = datetime.date(2026, 11, 20)


def seed_rich_library(store):
    # 12 strong favorites (folk/acoustic/classical across 8 artists)
    for i in range(12):
        tid = f'C:\\Music\\fav_{i}.flac'
        genre = 'folk' if i % 2 == 0 else 'acoustic'
        bpm = 85 if genre == 'folk' else 95
        store.upsert_track(tid, title=f'Fav {i}', artist=f'FavArtist{i % 8}', genre=genre, bpm=bpm, duration=200)
        for _ in range(3):
            store.record_play(tid, 195, 200, NOW - DAY)

    # 12 mood tracks (energetic/afternoon & late_night/night)
    for i in range(12):
        tid = f'C:\\Music\\en_{i}.flac'
        store.upsert_track(tid, title=f'Energy {i}', artist=f'MoodArtist{i % 6}', genre='electronic', bpm=132, duration=200)
        store.record_play(tid, 120, 200, NOW - 20 * DAY)  # light play so affinity < strong favs

    for i in range(12):
        tid = f'C:\\Music\\ln_{i}.flac'
        store.upsert_track(tid, title=f'Night {i}', artist=f'NightArtist{i % 6}', genre='synthwave', bpm=90, duration=200)
        store.record_play(tid, 120, 200, NOW - 20 * DAY)

    # 15 discovery tracks (unplayed, matching liked genres 'folk'/'acoustic')
    for i in range(15):
        tid = f'C:\\Music\\disc_{i}.flac'
        genre = 'folk' if i % 2 == 0 else 'acoustic'
        bpm = 85 if genre == 'folk' else 95
        store.upsert_track(tid, title=f'Disc {i}', artist=f'DiscArtist{i % 8}', genre=genre, bpm=bpm, duration=200)


class DjSet(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.addCleanup(self.store.close)

    def test_empty_library_returns_empty_list(self):
        self.assertEqual(djset.build(self.store, TODAY, NOW, hour=14), [])

    def test_small_and_single_artist_libraries(self):
        self.store.upsert_track('a', title='A', artist='Solo', genre='ambient', bpm=70, duration=200)
        self.store.upsert_track('b', title='B', artist='Solo', genre='rock', bpm=140, duration=200)
        self.store.upsert_track('c', title='C', artist='Solo', genre='jazz', bpm=80, duration=200)
        self.store.record_play('a', 190, 200, NOW)
        ids = djset.build(self.store, TODAY, NOW, hour=14)
        self.assertEqual(set(ids), {'a', 'b', 'c'})
        self.assertEqual(len(ids), 3)

        # 8 tracks across 5 artists: no artist within 4, all 8 included
        s2 = Store()
        self.addCleanup(s2.close)
        for i in range(8):
            s2.upsert_track(f't{i}', title=f'T{i}', artist=f'Art{i % 5}', genre='ambient', bpm=75, duration=200)
        s2.record_play('t0', 200, 200, NOW)
        ids2 = djset.build(s2, TODAY, NOW, hour=9)
        self.assertEqual(len(ids2), 8)
        self.assertEqual(len(set(ids2)), 8)

    def test_composition_ratios_interleaving_and_artist_spacing(self):
        seed_rich_library(self.store)
        ids = djset.build(self.store, TODAY, NOW, hour=14)
        self.assertEqual(len(ids), 30)
        self.assertEqual(len(set(ids)), 30)

        by_id = {t['id']: t for t in self.store.tracks()}
        # No artist twice within 4 songs
        artists = [(by_id[i].get('artist') or '').lower() for i in ids]
        for start in range(len(artists)):
            window = [a for a in artists[start:start + 4] if a]
            self.assertEqual(len(window), len(set(window)), f'Artist repeated within 4 at {start}: {artists[start:start + 4]}')

        # Classify by bucket origin
        counts = Counter()
        for tid in ids:
            name = tid.rsplit('\\', 1)[-1]
            if name.startswith('fav_'):
                counts['fav'] += 1
            elif name.startswith('en_'):
                counts['mood'] += 1
            elif name.startswith('disc_'):
                counts['disc'] += 1

        # ~40% fav (12), ~30% mood (9), ~30% disc (9) within reasonable tolerance
        self.assertGreaterEqual(counts['fav'], 9)
        self.assertLessEqual(counts['fav'], 15)
        self.assertGreaterEqual(counts['mood'], 6)
        self.assertLessEqual(counts['mood'], 12)
        self.assertGreaterEqual(counts['disc'], 6)
        self.assertLessEqual(counts['disc'], 12)

        # Interleaved: not all favorites clustered at the front
        first_ten_types = {tid.rsplit('\\', 1)[-1].split('_')[0] for tid in ids[:10]}
        self.assertEqual(first_ten_types, {'fav', 'en', 'disc'})

    def test_deterministic_per_day_and_changes_next_day(self):
        seed_rich_library(self.store)
        first = djset.build(self.store, TODAY, NOW, hour=14)
        second = djset.build(self.store, TODAY, NOW, hour=14)
        self.assertEqual(first, second)
        tomorrow = djset.build(self.store, TODAY + datetime.timedelta(days=1), NOW, hour=14)
        self.assertNotEqual(first, tomorrow)

    def test_time_of_day_selects_fitting_mood(self):
        seed_rich_library(self.store)
        late = djset.build(self.store, TODAY, NOW, hour=23)
        by_id = {t['id']: t for t in self.store.tracks()}
        late_night_hits = sum(1 for tid in late if taste.in_mood(by_id[tid], 'late_night'))
        self.assertGreaterEqual(late_night_hits, 6)

    def test_respects_music_roots(self):
        for i in range(10):
            self.store.upsert_track(f'C:\\Music\\in_{i}.flac', title=f'In {i}', artist=f'A{i}', genre='ambient', bpm=70, duration=200)
            self.store.upsert_track(f'D:\\Other\\out_{i}.flac', title=f'Out {i}', artist=f'B{i}', genre='ambient', bpm=70, duration=200)
        ids = djset.build(self.store, TODAY, NOW, hour=10, roots=['C:\\Music'])
        self.assertEqual(len(ids), 10)
        self.assertTrue(all(tid.startswith('C:\\Music\\') for tid in ids))

    def test_uses_learned_hourly_mood_profile(self):
        seed_rich_library(self.store)
        morning = datetime.datetime(2026, 11, 20, 9, 0).timestamp()
        evening = datetime.datetime(2026, 11, 20, 21, 0).timestamp()
        for i in range(6):
            self.store.upsert_track(f'C:\\Music\\cm_{i}.flac', title=f'Calm {i}', artist=f'CalmArtist{i}', genre='ambient', bpm=70, duration=200)
            for j in range(2):
                self.store.record_play(f'C:\\Music\\cm_{i}.flac', 200, 200, evening - j * 10 - i)
                self.store.record_play(f'C:\\Music\\en_{i}.flac', 200, 200, morning - j * 10 - i)
        for i in range(6, 12):
            self.store.upsert_track(f'C:\\Music\\cm_{i}.flac', title=f'Calm {i}', artist=f'CalmArtist{i}', genre='ambient', bpm=70, duration=200)
        ids = djset.build(self.store, TODAY, morning, hour=9)
        by_id = {t['id']: t for t in self.store.tracks()}
        en_picks = sum(1 for tid in ids if '\\en_' in tid)
        cm_picks = sum(1 for tid in ids if '\\cm_' in tid)
        self.assertGreater(en_picks, cm_picks)
        self.assertGreaterEqual(sum(1 for tid in ids if taste.in_mood(by_id[tid], 'energetic')), 8)

    def test_caps_artists_at_twenty_percent_and_smooths_bpm(self):
        for i in range(15):
            self.store.upsert_track(f'C:\\Music\\big_{i}.flac', title=f'Big {i}', artist='Dominant', genre='ambient', bpm=70 + (i % 4) * 5, duration=200)
            for _ in range(4):
                self.store.record_play(f'C:\\Music\\big_{i}.flac', 200, 200, NOW - i)
        for i in range(25):
            self.store.upsert_track(f'C:\\Music\\oth_{i}.flac', title=f'Oth {i}', artist=f'Other{i % 10}', genre='ambient', bpm=70 + (i % 10) * 8, duration=200)
            if i < 15:
                self.store.record_play(f'C:\\Music\\oth_{i}.flac', 200, 200, NOW - 20 - i)
        ids = djset.build(self.store, TODAY, NOW, hour=10)
        self.assertEqual(len(ids), 30)
        by_id = {t['id']: t for t in self.store.tracks()}
        artists = [(by_id[i].get('artist') or '').lower() for i in ids]
        self.assertLessEqual(artists.count('dominant'), int(30 * taste.ARTIST_CAP_RATIO))
        bpms = [by_id[i]['bpm'] for i in ids]
        mean_jump = sum(abs(bpms[k + 1] - bpms[k]) for k in range(len(bpms) - 1)) / (len(bpms) - 1)
        self.assertLess(mean_jump, 25.0)

    def test_exploration_never_picks_disliked_artists_or_genres(self):
        s = Store()
        self.addCleanup(s.close)
        for i in range(15):
            s.upsert_track(f'C:\\Music\\fav_{i}.flac', title=f'Fav {i}', artist=f'FavArt{i}', genre='folk', bpm=85, duration=200)
            for _ in range(4):
                s.record_play(f'C:\\Music\\fav_{i}.flac', 200, 200, NOW - DAY)
        for i in range(15):
            s.upsert_track(f'C:\\Music\\disc_{i}.flac', title=f'Disc {i}', artist=f'DiscArt{i}', genre='folk', bpm=85, duration=200)
        s.upsert_track('C:\\Music\\hate_seed.flac', title='HateSeed', artist='HateArtist', genre='folk', bpm=85, duration=200)
        s.record_play('C:\\Music\\hate_seed.flac', 2, 200, NOW - 20 * DAY)
        for i in range(10):
            s.upsert_track(f'C:\\Music\\hate_{i}.flac', title=f'Hate {i}', artist='HateArtist', genre='folk', bpm=85, duration=200)
        ids = djset.build(s, TODAY, NOW, hour=14)
        self.assertEqual(len(ids), 30)
        self.assertFalse(any('\\hate_' in tid for tid in ids))

    def test_build_without_session_is_unchanged(self):
        seed_rich_library(self.store)
        expected = [
            'C:\\Music\\fav_3.flac', 'C:\\Music\\en_6.flac', 'C:\\Music\\disc_2.flac', 'C:\\Music\\fav_0.flac',
            'C:\\Music\\en_4.flac', 'C:\\Music\\fav_7.flac', 'C:\\Music\\disc_1.flac', 'C:\\Music\\en_5.flac',
            'C:\\Music\\fav_9.flac', 'C:\\Music\\disc_7.flac', 'C:\\Music\\fav_11.flac', 'C:\\Music\\en_8.flac',
            'C:\\Music\\en_3.flac', 'C:\\Music\\fav_10.flac', 'C:\\Music\\en_0.flac', 'C:\\Music\\fav_5.flac',
            'C:\\Music\\disc_12.flac', 'C:\\Music\\en_9.flac', 'C:\\Music\\fav_4.flac', 'C:\\Music\\disc_0.flac',
            'C:\\Music\\fav_6.flac', 'C:\\Music\\en_2.flac', 'C:\\Music\\disc_9.flac', 'C:\\Music\\fav_8.flac',
            'C:\\Music\\en_11.flac', 'C:\\Music\\fav_1.flac', 'C:\\Music\\disc_13.flac', 'C:\\Music\\en_7.flac',
            'C:\\Music\\fav_2.flac', 'C:\\Music\\disc_6.flac',
        ]
        self.assertEqual(djset.build(self.store, TODAY, NOW, hour=14), expected)
        self.assertEqual(djset.build(self.store, TODAY, NOW, hour=14, session=None, avoid=()), expected)

    def test_build_with_session_is_reproducible_and_varies_by_session(self):
        seed_rich_library(self.store)
        base = djset.build(self.store, TODAY, NOW, hour=14)
        s0 = djset.build(self.store, TODAY, NOW, hour=14, session=0)
        s1 = djset.build(self.store, TODAY, NOW, hour=14, session=1)
        s1_again = djset.build(self.store, TODAY, NOW, hour=14, session=1)
        s2 = djset.build(self.store, TODAY, NOW, hour=14, session=2)
        self.assertEqual(s1, s1_again)
        self.assertEqual(len({tuple(base), tuple(s0), tuple(s1), tuple(s2)}), 4)
        self.assertEqual(len(s1), 30)
        self.assertEqual(len(set(s1)), 30)

        by_id = {t['id']: t for t in self.store.tracks()}
        artists = [(by_id[i].get('artist') or '').lower() for i in s1]
        for start in range(len(artists)):
            window = [a for a in artists[start:start + 4] if a]
            self.assertEqual(len(window), len(set(window)))
        counts = Counter(tid.rsplit('\\', 1)[-1].split('_')[0] for tid in s1)
        self.assertGreaterEqual(counts['fav'], 9)
        self.assertGreaterEqual(counts['en'], 6)
        self.assertGreaterEqual(counts['disc'], 6)

    def test_build_avoids_recent_songs_while_enough_other_songs_exist(self):
        seed_rich_library(self.store)
        first = djset.build(self.store, TODAY, NOW, hour=14, session=1)
        avoid = [p.lower() for p in first[:15]]
        second = djset.build(self.store, TODAY, NOW, hour=14, session=2, avoid=avoid)
        self.assertEqual(len(second), 30)
        self.assertTrue(set(second).isdisjoint(first[:15]))
        by_id = {t['id']: t for t in self.store.tracks()}
        artists = [(by_id[i].get('artist') or '').lower() for i in second]
        for start in range(len(artists)):
            window = [a for a in artists[start:start + 4] if a]
            self.assertEqual(len(window), len(set(window)))

    def test_build_falls_back_to_avoided_songs_only_to_reach_set_size(self):
        for i in range(8):
            tid = f'C:\\Music\\fav_{i}.flac'
            self.store.upsert_track(tid, title=f'Fav {i}', artist=f'FA{i}', genre='folk', bpm=85, duration=200)
            for _ in range(3):
                self.store.record_play(tid, 200, 200, NOW - DAY)
        for i in range(6):
            self.store.upsert_track(f'C:\\Music\\en_{i}.flac', title=f'En {i}', artist=f'EA{i}', genre='electronic', bpm=132, duration=200)
        for i in range(6):
            self.store.upsert_track(f'C:\\Music\\disc_{i}.flac', title=f'Disc {i}', artist=f'DA{i}', genre='folk', bpm=85, duration=200)
        all_ids = [t['id'] for t in self.store.tracks()]
        avoid = all_ids[:12]
        expected_fresh = set(all_ids[12:])
        ids = djset.build(self.store, TODAY, NOW, hour=14, session=1, avoid=avoid)
        self.assertEqual(len(ids), 20)
        self.assertEqual(len(set(ids)), 20)
        self.assertEqual(set(ids[:len(expected_fresh)]), expected_fresh)

        # When every song is in avoid, the full small set is still returned
        small = Store()
        self.addCleanup(small.close)
        for i in range(8):
            small.upsert_track(f'C:\\Music\\s_{i}.flac', title=f'S {i}', artist=f'SA{i}', genre='ambient', bpm=75, duration=200)
        small_all = [t['id'] for t in small.tracks()]
        small_ids = djset.build(small, TODAY, NOW, hour=14, session=2, avoid=small_all)
        self.assertEqual(len(small_ids), 8)
        self.assertEqual(set(small_ids), set(small_all))

    def test_deduplicates_song_copies_preferring_liked_then_plays_then_flac(self):
        self.store.upsert_track('C:\\Music\\d1.mp3', title='Die With a Smile', artist='Lady Gaga', genre='pop', bpm=105, duration=200, rating=5)
        self.store.upsert_track('C:\\Music\\d1.flac', title='Die With A Smile (Single Version)', artist='Lady Gaga & Bruno Mars', genre='pop', bpm=105, duration=200)
        for i in range(3):
            self.store.record_play('C:\\Music\\d1.flac', 200, 200, NOW - i * 10)

        self.store.upsert_track('C:\\Music\\d2.mp3', title='Track Two', artist='Artist B', genre='pop', bpm=108, duration=200)
        self.store.upsert_track('C:\\Music\\d2.flac', title='Track Two (Remaster)', artist='Artist B; Guest', genre='pop', bpm=108, duration=200)
        for i in range(2):
            self.store.record_play('C:\\Music\\d2.mp3', 200, 200, NOW - i * 10)

        self.store.upsert_track('C:\\Music\\d3.mp3', title='Track Three', artist='Artist C', genre='pop', bpm=110, duration=200)
        self.store.upsert_track('C:\\Music\\d3.flac', title='Track Three (Album Version)', artist='Artist C, Guest', genre='pop', bpm=110, duration=200)

        ids = djset.build(self.store, TODAY, NOW, hour=14)
        self.assertEqual(len(ids), 3)
        self.assertIn('C:\\Music\\d1.mp3', ids)
        self.assertIn('C:\\Music\\d2.mp3', ids)
        self.assertIn('C:\\Music\\d3.flac', ids)


if __name__ == '__main__':
    unittest.main()
