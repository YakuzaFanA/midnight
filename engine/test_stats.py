import contextlib
import datetime
import io
import json
import os
import tempfile
import unittest
from unittest import mock

import stats
from store import Store

DAY = 86400


def ts(year, month, day, hour=12, minute=0, second=0):
    return datetime.datetime(year, month, day, hour, minute, second).timestamp()


class StatsTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.addCleanup(self.store.close)

    def add_track(self, track_id, title, artist, genre='', duration=200, rating=None):
        self.store.upsert_track(track_id, title=title, artist=artist, genre=genre, duration=duration, rating=rating)

    def test_empty_library_and_no_plays(self):
        now = ts(2026, 6, 15, 12, 0)
        for period in ('week', 'month', 'year', 'all'):
            result = stats.period_stats(self.store, period, now=now)
            self.assertEqual(result, {
                'period': period,
                'total_minutes': 0.0,
                'plays': 0,
                'skips': 0,
                'distinct_songs': 0,
                'top_artists': [],
                'top_songs': [],
                'top_genres': [],
                'busiest_hour': None,
                'busiest_weekday': None,
                'longest_streak_days': 0,
                'most_skipped': [],
            })

        self.add_track('a1', 'Slow Rain', 'Mira Vale', 'ambient')
        result = stats.period_stats(self.store, 'all', now=now)
        self.assertEqual(result['plays'], 0)
        self.assertEqual(result['distinct_songs'], 0)

        summary = stats.wrapped(self.store, 2026)
        self.assertEqual(summary, {
            'year': 2026,
            'total_minutes': 0.0,
            'plays': 0,
            'distinct_songs': 0,
            'listening_days': 0,
            'top_song': None,
            'top_artist': None,
            'top_genre': None,
            'longest_streak_days': 0,
            'busiest_hour': None,
            'busiest_weekday': None,
            'busiest_month': None,
        })

    def test_single_play(self):
        self.add_track('a1', 'Slow Rain', 'Mira Vale', 'Ambient', duration=180)
        when = ts(2026, 6, 10, 21, 15)  # Wednesday
        self.store.record_play('a1', 180, 180, when)

        result = stats.period_stats(self.store, 'week', now=when + 60)
        self.assertEqual(result['period'], 'week')
        self.assertEqual(result['total_minutes'], 3.0)
        self.assertEqual(result['plays'], 1)
        self.assertEqual(result['skips'], 0)
        self.assertEqual(result['distinct_songs'], 1)
        self.assertEqual(result['top_artists'], [{'artist': 'Mira Vale', 'minutes': 3.0, 'plays': 1}])
        self.assertEqual(result['top_songs'], [{
            'track_id': 'a1', 'title': 'Slow Rain', 'artist': 'Mira Vale', 'plays': 1, 'minutes': 3.0,
        }])
        self.assertEqual(result['top_genres'], [{'genre': 'ambient', 'minutes': 3.0, 'plays': 1}])
        self.assertEqual(result['busiest_hour'], 21)
        self.assertEqual(result['busiest_weekday'], 'Wednesday')
        self.assertEqual(result['longest_streak_days'], 1)
        self.assertEqual(result['most_skipped'], [])

    def test_listened_time_caps_at_duration(self):
        self.add_track('a1', 'Slow Rain', 'Mira Vale', 'ambient', duration=180)
        now = ts(2026, 6, 10, 12, 0)
        self.store.record_play('a1', 5000, 180, now)
        result = stats.period_stats(self.store, 'week', now=now)
        self.assertEqual(result['total_minutes'], 3.0)
        self.assertEqual(result['top_artists'][0]['minutes'], 3.0)
        self.assertEqual(result['top_songs'][0]['minutes'], 3.0)

    def test_finished_short_song_counts_but_stopping_early_is_a_skip(self):
        self.add_track('intro', 'Intro', 'Mira Vale', duration=20)
        now = ts(2026, 6, 10)
        self.store.record_play('intro', 20, 20, now - 60)
        self.store.record_play('intro', 19, 20, now - 30)

        result = stats.period_stats(self.store, 'week', now=now, include_all_plays=True)
        self.assertEqual(result['plays'], 1)
        self.assertEqual(result['skips'], 1)
        self.assertEqual(result['total_minutes'], 0.3)
        self.assertEqual(result['all_plays'], 1)
        self.assertEqual(stats.wrapped(self.store, 2026)['plays'], 1)

    def test_missing_play_duration_uses_track_length_or_thirty_seconds(self):
        play = {'listened': 20, 'duration': 0}
        self.assertFalse(stats.is_skip(play, {'duration': 20}))
        self.assertTrue(stats.is_skip(play))
        self.assertFalse(stats.is_skip({'listened': 30}))

    def test_skips_noise_and_thirty_second_threshold(self):
        self.add_track('a1', 'Slow Rain', 'Mira Vale', 'ambient', duration=200)
        self.add_track('b1', 'Open Roads', 'Kestrel', 'acoustic', duration=200)
        now = ts(2026, 6, 10, 14, 0)

        # Under 2 s: hidden by Store.plays() as noise (neither play nor skip)
        self.store.record_play('a1', 1.5, 200, now - 100)
        # Between 2 s and 30 s: skips, not listening
        self.store.record_play('a1', 2.0, 200, now - 80)
        self.store.record_play('a1', 29.9, 200, now - 60)

        only_skips = stats.period_stats(self.store, 'week', now=now)
        self.assertEqual(only_skips['total_minutes'], 0.0)
        self.assertEqual(only_skips['plays'], 0)
        self.assertEqual(only_skips['skips'], 2)
        self.assertEqual(only_skips['distinct_songs'], 0)
        self.assertEqual(only_skips['top_artists'], [])
        self.assertEqual(only_skips['top_songs'], [])
        self.assertEqual(only_skips['top_genres'], [])
        self.assertIsNone(only_skips['busiest_hour'])
        self.assertIsNone(only_skips['busiest_weekday'])
        self.assertEqual(only_skips['longest_streak_days'], 0)
        self.assertEqual(only_skips['most_skipped'], [{
            'track_id': 'a1', 'title': 'Slow Rain', 'artist': 'Mira Vale', 'skips': 2,
        }])

        # Exactly 30 s counts as listening, not a skip
        self.store.record_play('b1', 30.0, 200, now - 20)
        mixed = stats.period_stats(self.store, 'week', now=now)
        self.assertEqual(mixed['plays'], 1)
        self.assertEqual(mixed['skips'], 2)
        self.assertEqual(mixed['total_minutes'], 0.5)
        self.assertEqual(mixed['distinct_songs'], 1)
        self.assertEqual(mixed['top_songs'][0]['track_id'], 'b1')

    def test_duplicate_songs_artists_and_genre_aliases_merge(self):
        self.add_track('C:\\Music\\s1.mp3', 'Die With a Smile', 'Lady Gaga', 'Électronique', duration=240, rating=5)
        self.add_track('C:\\Music\\s1.flac', 'Die With A Smile (Single Version)', 'Lady Gaga & Bruno Mars', 'Electronic', duration=240)
        self.add_track('C:\\Music\\k1.flac', 'Midnight Cruise', 'Kingo Hamada', 'City Pop', duration=240)
        self.add_track('C:\\Music\\k2.flac', 'Night Lights', 'Kingo Hamada (濱田金吾)', 'City Pop', duration=240)
        now = ts(2026, 6, 10, 20, 0)

        self.store.record_play('C:\\Music\\s1.mp3', 240, 240, now - 600)
        self.store.record_play('C:\\Music\\s1.flac', 120, 240, now - 300)
        self.store.record_play('C:\\Music\\s1.mp3', 10, 240, now - 200)
        self.store.record_play('C:\\Music\\s1.flac', 15, 240, now - 150)

        self.store.record_play('C:\\Music\\k1.flac', 240, 240, now - 100)
        self.store.record_play('C:\\Music\\k2.flac', 240, 240, now - 50)

        result = stats.period_stats(self.store, 'week', now=now)
        # s1.mp3 + s1.flac count as 1 song; k1 + k2 are 2 distinct songs => 3 total
        self.assertEqual(result['distinct_songs'], 3)
        self.assertEqual(result['plays'], 4)
        self.assertEqual(result['skips'], 2)
        self.assertEqual(result['total_minutes'], 14.0)

        # Merged song prefers liked copy s1.mp3 and combines plays + minutes + skips
        self.assertEqual(result['top_songs'][0], {
            'track_id': 'C:\\Music\\s1.mp3',
            'title': 'Die With a Smile',
            'artist': 'Lady Gaga',
            'plays': 2,
            'minutes': 6.0,
        })
        self.assertEqual(result['most_skipped'], [{
            'track_id': 'C:\\Music\\s1.mp3',
            'title': 'Die With a Smile',
            'artist': 'Lady Gaga',
            'skips': 2,
        }])

        # Kingo Hamada variants merge into one artist with unbracketed display name
        self.assertEqual(result['top_artists'][0], {
            'artist': 'Kingo Hamada', 'minutes': 8.0, 'plays': 2,
        })

        # Genre alias 'Électronique' merges with 'Electronic'
        genres = {g['genre']: g['minutes'] for g in result['top_genres']}
        self.assertEqual(genres['city pop'], 8.0)
        self.assertEqual(genres['electronic'], 6.0)

    def test_artist_spellings_from_one_album_count_as_one_artist(self):
        for n in range(3):
            self.add_track(f'C:\\Music\\t{n}.flac', f'Song {n}', 'Tatsuro Yamashita', duration=240)
            self.store.upsert_track(f'C:\\Music\\t{n}.flac', album='For You')
        self.add_track('C:\\Music\\t3.flac', 'Song 3', '山下達郎', duration=240)
        self.store.upsert_track('C:\\Music\\t3.flac', album='For You')
        now = ts(2026, 6, 10, 20, 0)
        for n in range(4):
            self.store.record_play(f'C:\\Music\\t{n}.flac', 240, 240, now - 100 * (n + 1))
        result = stats.period_stats(self.store, 'week', now=now)
        self.assertEqual(len(result['top_artists']), 1)
        self.assertEqual(result['top_artists'][0]['plays'], 4)

    def test_artists_and_genres_rank_by_plays_not_minutes(self):
        self.add_track('C:\\Music\\long.flac', 'Long', 'Long Artist', 'prog', duration=1200)
        self.add_track('C:\\Music\\a.flac', 'A', 'Short Artist', 'pop', duration=100)
        self.add_track('C:\\Music\\b.flac', 'B', 'Short Artist', 'pop', duration=100)
        now = ts(2026, 6, 10, 20, 0)
        self.store.record_play('C:\\Music\\long.flac', 1200, 1200, now - 500)
        self.store.record_play('C:\\Music\\a.flac', 100, 100, now - 400)
        self.store.record_play('C:\\Music\\b.flac', 100, 100, now - 300)
        result = stats.period_stats(self.store, 'week', now=now)
        self.assertEqual([a['artist'] for a in result['top_artists']], ['Short Artist', 'Long Artist'])
        self.assertEqual([g['genre'] for g in result['top_genres']], ['pop', 'prog'])

    def test_period_edges(self):
        for i in range(8):
            self.add_track(f't{i}', f'Song {i}', 'Artist', 'pop', duration=60)
        now = ts(2026, 6, 15, 12, 0)

        self.store.record_play('t0', 60, 60, now + 1)                 # future: excluded from rolling
        self.store.record_play('t1', 60, 60, now)                     # in week
        self.store.record_play('t2', 60, 60, now - 7 * DAY)           # exact week edge: in week
        self.store.record_play('t3', 60, 60, now - 7 * DAY - 1)       # out of week, in month
        self.store.record_play('t4', 60, 60, now - 30 * DAY)          # exact month edge: in month
        self.store.record_play('t5', 60, 60, now - 30 * DAY - 1)      # out of month, in year
        self.store.record_play('t6', 60, 60, now - 365 * DAY)         # exact year edge: in year
        self.store.record_play('t7', 60, 60, now - 365 * DAY - 1)     # out of year, in all

        self.assertEqual(stats.period_stats(self.store, 'week', now=now)['plays'], 2)
        self.assertEqual(stats.period_stats(self.store, 'month', now=now)['plays'], 4)
        self.assertEqual(stats.period_stats(self.store, 'year', now=now)['plays'], 6)
        self.assertEqual(stats.period_stats(self.store, 'all', now=now)['plays'], 7)

        with self.assertRaises(ValueError):
            stats.period_stats(self.store, 'decade', now=now)

    def test_streak_across_day_boundary_and_breaks(self):
        self.add_track('a1', 'Slow Rain', 'Mira Vale', 'ambient', duration=200)
        # 2-day streak across midnight (10 minutes apart)
        self.store.record_play('a1', 120, 200, ts(2026, 5, 31, 23, 55))
        self.store.record_play('a1', 120, 200, ts(2026, 6, 1, 0, 5))
        # Second play on same day does not add a day
        self.store.record_play('a1', 120, 200, ts(2026, 6, 1, 23, 50))
        # Skip-only day on June 2 breaks the streak
        self.store.record_play('a1', 10, 200, ts(2026, 6, 2, 12, 0))
        # Later 3-day streak June 3, 4, 5 beats the earlier 2-day streak
        self.store.record_play('a1', 120, 200, ts(2026, 6, 3, 23, 59))
        self.store.record_play('a1', 120, 200, ts(2026, 6, 4, 0, 1))
        self.store.record_play('a1', 120, 200, ts(2026, 6, 5, 18, 0))

        june1 = stats.period_stats(self.store, 'all', now=ts(2026, 6, 1, 23, 59))
        self.assertEqual(june1['longest_streak_days'], 2)

        june3 = stats.period_stats(self.store, 'all', now=ts(2026, 6, 3, 23, 59))
        self.assertEqual(june3['longest_streak_days'], 2)

        june5 = stats.period_stats(self.store, 'all', now=ts(2026, 6, 5, 23, 59))
        self.assertEqual(june5['longest_streak_days'], 3)

    def test_top_limits_and_busiest_time(self):
        now = ts(2026, 6, 12, 18, 0)  # Friday
        for i in range(12):
            self.add_track(f't{i}', f'Track {i:02d}', f'Artist {i:02d}', f'genre{i % 7}', duration=600)
            # Artist/Track i gets (i + 1) plays of (i + 1) * 30s
            for j in range(i + 1):
                self.store.record_play(f't{i}', (i + 1) * 30, 600, now - (j + 1) * 60)
        for i in range(7):
            for _ in range(i + 1):
                self.store.record_play(f't{i}', 10, 600, ts(2026, 6, 11, 3, 0))  # skips on Thursday at 3 AM

        result = stats.period_stats(self.store, 'week', now=now)
        self.assertEqual(len(result['top_artists']), 10)
        self.assertEqual(result['top_artists'][0]['artist'], 'Artist 11')
        self.assertEqual(len(result['top_songs']), 10)
        self.assertEqual(result['top_songs'][0]['title'], 'Track 11')
        self.assertEqual(len(result['top_genres']), 5)
        self.assertEqual(len(result['most_skipped']), 5)
        self.assertEqual(result['most_skipped'][0]['title'], 'Track 06')
        self.assertEqual(result['most_skipped'][0]['skips'], 7)
        # Skips at 3 AM Thursday must not override Friday 17:xx listening
        self.assertEqual(result['busiest_hour'], 17)
        self.assertEqual(result['busiest_weekday'], 'Friday')

    def test_wrapped_calendar_year_and_edges(self):
        self.add_track('a1', 'Slow Rain', 'Mira Vale', 'ambient', duration=300)
        self.add_track('b1', 'Open Roads', 'Kestrel', 'acoustic', duration=180)

        # Outside 2026
        self.store.record_play('b1', 180, 180, ts(2025, 12, 31, 23, 59, 59))
        self.store.record_play('b1', 180, 180, ts(2027, 1, 1, 0, 0, 0))
        # Inside 2026
        self.store.record_play('a1', 300, 300, ts(2026, 1, 1, 0, 0, 0))      # Thursday, January
        self.store.record_play('a1', 300, 300, ts(2026, 1, 2, 22, 0, 0))      # Friday, January
        self.store.record_play('b1', 180, 180, ts(2026, 12, 31, 23, 59, 59))  # Thursday, December

        summary = stats.wrapped(self.store, 2026)
        self.assertEqual(summary['year'], 2026)
        self.assertEqual(summary['total_minutes'], 13.0)
        self.assertEqual(summary['plays'], 3)
        self.assertEqual(summary['distinct_songs'], 2)
        self.assertEqual(summary['listening_days'], 3)
        self.assertEqual(summary['top_song']['title'], 'Slow Rain')
        self.assertEqual(summary['top_song']['plays'], 2)
        self.assertEqual(summary['top_artist'], {'artist': 'Mira Vale', 'minutes': 10.0, 'plays': 2})
        self.assertEqual(summary['top_genre'], {'genre': 'ambient', 'minutes': 10.0, 'plays': 2})
        self.assertEqual(summary['longest_streak_days'], 2)
        self.assertEqual(summary['busiest_month'], 'January')
        self.assertEqual(summary['busiest_weekday'], 'Thursday')
        self.assertEqual(summary['busiest_hour'], 0)

        self.assertEqual(stats.wrapped(self.store, 2024)['plays'], 0)
        with self.assertRaises(ValueError):
            stats.wrapped(self.store, 1800)

    def test_missing_track_row_and_zero_duration(self):
        now = ts(2026, 6, 10, 10, 0)
        self.store.record_play('ghost.flac', 90, 0, now)
        result = stats.period_stats(self.store, 'all', now=now)
        self.assertEqual(result['plays'], 1)
        self.assertEqual(result['total_minutes'], 1.5)
        self.assertEqual(result['distinct_songs'], 1)
        self.assertEqual(result['top_artists'], [])
        self.assertEqual(result['top_songs'][0]['track_id'], 'ghost.flac')

    def test_cli_prints_tsv_with_all_time_plays_and_ranked_rows(self):
        with tempfile.TemporaryDirectory() as tmp:
            now = ts(2026, 7, 4)
            db = Store(os.path.join(tmp, 'taste.db'))
            try:
                db.upsert_track('a', title='Slow\tRain', artist='Míra\nVale', genre='ambient', duration=180)
                for _ in range(9):
                    db.record_play('a', 180, 180, now - 14 * DAY)
                db.record_play('a', 180, 180, now)
                db.record_play('a', 10, 180, now)
            finally:
                db.close()

            buf = io.StringIO()
            with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': tmp}), mock.patch.object(stats.time, 'time', return_value=now), contextlib.redirect_stdout(buf):
                self.assertEqual(stats.main(['--period', 'week', '--tsv']), 0)
            self.assertEqual(buf.getvalue().splitlines(), [
                'summary\t10\t3.0\t1\t1\t1',
                'artist\t1\tMíra Vale',
                'song\t1\tSlow Rain · Míra Vale',
                'genre\t1\tambient',
            ])

    def test_cli_prints_json_for_period_wrapped_and_missing_db(self):
        with tempfile.TemporaryDirectory() as tmp:
            # Missing taste.db must not create a file and still prints valid empty JSON
            buf = io.StringIO()
            with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': tmp}), contextlib.redirect_stdout(buf):
                code = stats.main(['--period', 'week'])
            self.assertEqual(code, 0)
            self.assertFalse(os.path.exists(os.path.join(tmp, 'taste.db')))
            self.assertEqual(json.loads(buf.getvalue())['plays'], 0)

            # Populated taste.db
            db = Store(os.path.join(tmp, 'taste.db'))
            try:
                db.upsert_track('a1', title='Slow Rain', artist='Mira Vale', genre='ambient', duration=180)
                db.record_play('a1', 180, 180, ts(2026, 7, 4, 20, 0))
            finally:
                db.close()

            buf = io.StringIO()
            with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': tmp}), contextlib.redirect_stdout(buf):
                code = stats.main(['--wrapped', '2026'])
            self.assertEqual(code, 0)
            parsed = json.loads(buf.getvalue())
            self.assertEqual(parsed['year'], 2026)
            self.assertEqual(parsed['total_minutes'], 3.0)
            self.assertEqual(parsed['top_artist']['artist'], 'Mira Vale')


if __name__ == '__main__':
    unittest.main()
