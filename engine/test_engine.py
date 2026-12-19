import datetime
import json
import random
import unittest

import ai
import taste
from store import Store

DAY = 86400
NOW = 1_000_000_000


def library(store):
    rows = [
        ('a1', 'Slow Rain', 'Mira Vale', 'ambient', 70),
        ('a2', 'Soft Light', 'Mira Vale', 'ambient', 72),
        ('a3', 'Still Water', 'Mira Vale', 'ambient', 65),
        ('b1', 'Open Roads', 'Kestrel', 'acoustic', 90),
        ('c1', 'Static Bloom', 'The Quiet Hours', 'jazz', 80),
        ('e1', 'Midnight Drive', 'Nova Lines', 'electronic', 128),
        ('e2', 'Overdrive', 'Nova Lines', 'rock', 150),
    ]
    for track_id, title, artist, genre, bpm in rows:
        store.upsert_track(track_id, title=title, artist=artist, genre=genre, bpm=bpm, duration=200)


class Affinity(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.addCleanup(self.store.close)
        library(self.store)

    def affinity(self, track_id):
        return taste.Taste(self.store, NOW).track.get(track_id)

    def test_finished_plays_raise_and_skips_lower(self):
        for _ in range(3):
            self.store.record_play('a1', 190, 200, NOW)
        self.store.record_play('b1', 5, 200, NOW)
        self.assertGreater(self.affinity('a1'), 0.8)
        self.assertLess(self.affinity('b1'), 0)

    def test_a_song_replaced_within_two_seconds_is_not_a_skip(self):
        # testing the DJ or a set starting loads and replaces songs at once: that must not read as disliking them
        self.store.record_play('a1', 190, 200, NOW)
        clean = self.affinity('a1')
        for _ in range(5):
            self.store.record_play('a1', 0, 200, NOW)
            self.store.record_play('a1', 1.5, 200, NOW)
        self.assertAlmostEqual(self.affinity('a1'), clean)
        self.assertGreater(clean, 0)
        self.assertEqual(len(self.store.plays()), 1)
        self.assertEqual(len(self.store.plays(with_noise=True)), 11)

    def test_skips_made_while_browsing_count_less_than_a_deliberate_skip(self):
        self.store.record_play('b1', 5, 200, NOW - 3600)  # one deliberate skip
        alone = self.affinity('b1')
        for i, tid in enumerate(['a1', 'a2', 'b2', 'c1']):  # skipping through songs one after another
            self.store.record_play(tid, 5, 200, NOW - 600 + i * 10)
        self.assertLess(alone, 0)
        self.assertLess(abs(self.affinity('a1')), abs(alone))
        self.assertLess(self.affinity('a1'), 0)

    def test_more_plays_means_higher_affinity(self):
        self.store.record_play('a1', 200, 200, NOW)
        self.store.record_play('a2', 200, 200, NOW)
        self.store.record_play('a2', 200, 200, NOW)
        self.assertGreater(self.affinity('a2'), self.affinity('a1'))

    def test_old_plays_count_less(self):
        self.store.record_play('a1', 200, 200, NOW - 90 * DAY)
        self.store.record_play('a2', 200, 200, NOW)
        self.assertLess(self.affinity('a1'), self.affinity('a2'))

    def test_unplayed_tracks_have_no_affinity(self):
        self.assertIsNone(self.affinity('a3'))

    def test_rating_counts(self):
        self.store.upsert_track('a3', rating=5)
        self.assertGreater(self.affinity('a3'), 0)

    def test_one_star_beats_a_pile_of_plays(self):
        for _ in range(20):
            self.store.record_play('a1', 200, 200, NOW)
        self.store.upsert_track('a1', rating=1)
        self.assertLessEqual(self.affinity('a1'), 0.1)

    def test_a_play_counts_from_thirty_seconds(self):
        self.assertEqual(taste.play_weight(29, 600), taste.LATE_SKIP_WEIGHT)
        self.assertEqual(taste.play_weight(9, 600), taste.EARLY_SKIP_WEIGHT)
        self.assertLess(taste.EARLY_SKIP_WEIGHT, taste.LATE_SKIP_WEIGHT)
        self.assertLess(taste.LATE_SKIP_WEIGHT, 0)
        self.assertEqual(taste.play_weight(30, 600), taste.PARTIAL_WEIGHT)
        self.assertEqual(taste.play_weight(30, 200), taste.PARTIAL_WEIGHT)
        self.assertEqual(taste.play_weight(180, 200), 1.0)

    def test_tracks_shorter_than_thirty_seconds_count_when_finished(self):
        self.assertEqual(taste.play_weight(20, 20), 1.0)
        self.assertEqual(taste.play_weight(5, 20), -1.0)

    def test_unknown_duration_is_neutral(self):
        self.assertEqual(taste.play_weight(5, 0), 0.0)

    def test_likes_weigh_most_and_repeated_full_listens_next(self):
        self.store.upsert_track('a3', rating=5)
        for _ in range(10):
            self.store.record_play('a2', 200, 200, NOW)
        self.store.record_play('a1', 200, 200, NOW)
        self.store.record_play('b1', 60, 200, NOW)
        self.store.record_play('c1', 20, 200, NOW)
        self.store.record_play('e1', 3, 200, NOW)
        t = taste.Taste(self.store, NOW)
        order = ['a3', 'a2', 'a1', 'b1', 'c1', 'e1']
        by_id = {tr['id']: tr for tr in t.tracks}
        affs = [t.track[i] for i in order]
        self.assertEqual(affs, sorted(affs, reverse=True))
        self.assertGreater(t.score(by_id['a3']), t.score(by_id['a2']))

    def test_three_consecutive_skips_downweight_for_fourteen_days(self):
        for i in range(6):
            self.store.record_play('a1', 200, 200, NOW - (20 - i) * DAY)
        for i in range(3):
            self.store.record_play('a1', 4, 200, NOW - DAY + i)
        for i in range(2):
            self.store.record_play('a2', 200, 200, NOW - 2 * DAY + i)
        self.store.record_play('b1', 4, 200, NOW - 3)
        self.store.record_play('b1', 4, 200, NOW - 2)
        self.store.record_play('b1', 180, 200, NOW - 1)

        t_during = taste.Taste(self.store, NOW + 5 * DAY)
        self.assertTrue(taste.skip_streak_active([p for p in self.store.plays() if p['track_id'] == 'a1'], NOW + 5 * DAY))
        self.assertFalse(taste.skip_streak_active([p for p in self.store.plays() if p['track_id'] == 'b1'], NOW + 5 * DAY))
        self.assertLess(t_during.track['a1'], t_during.track['a2'])

        t_after = taste.Taste(self.store, NOW + (taste.SKIP_STREAK_DAYS + 1) * DAY)
        self.assertFalse(taste.skip_streak_active([p for p in self.store.plays() if p['track_id'] == 'a1'], NOW + (taste.SKIP_STREAK_DAYS + 1) * DAY))
        self.assertGreater(t_after.track['a1'], t_during.track['a1'])

    def test_recency_follows_the_half_life_and_adds_short_term_boost(self):
        self.assertAlmostEqual(taste.recency_weight(taste.HALF_LIFE_DAYS), 0.5)
        self.assertGreater(taste.recency_weight(0.0), 1.0)
        self.assertEqual(taste.recency_weight(0.0), 1.0 + taste.SHORT_TERM_BOOST)
        self.store.record_play('a1', 200, 200, NOW - 3 * DAY)
        self.store.record_play('a2', 200, 200, NOW - 3600)
        t = taste.Taste(self.store, NOW)
        self.assertGreater(t.track['a2'], t.track['a1'])

    def test_hourly_mood_profile_learns_from_plays(self):
        morning = datetime.datetime(2026, 11, 20, 9, 0).timestamp()
        for i in range(5):
            self.store.record_play('e1', 200, 200, morning - i * DAY)
        profile = taste.hourly_mood_profile(self.store.tracks(), self.store.plays(), morning)
        self.assertGreater(profile[9]['energetic'], profile[9]['calm'])
        t = taste.Taste(self.store, morning)
        self.assertEqual(t.moods_for_hour(9)[0], 'energetic')
        self.assertEqual(t.moods_for_hour(23)[0], 'late_night')

    def test_cold_start_blends_toward_genre_and_bpm_priors_instead_of_noise(self):
        self.assertEqual(taste.cold_start_blend(0), 1.0)
        self.assertGreater(taste.cold_start_blend(10), 0.0)
        self.assertEqual(taste.cold_start_blend(taste.COLD_START_PLAYS), 0.0)
        s = Store()
        self.addCleanup(s.close)
        for i in range(10):
            s.upsert_track(f'amb{i}', title=f'Amb {i}', artist=f'A{i}', genre='ambient', bpm=75, duration=200)
        for i in range(2):
            s.upsert_track(f'odd{i}', title=f'Odd {i}', artist=f'O{i}', genre='noise', bpm=185, duration=200)
        s.record_play('amb0', 200, 200, NOW)
        t = taste.Taste(s, NOW)
        by_id = {tr['id']: tr for tr in t.tracks}
        self.assertGreater(t.score(by_id['amb1']), t.score(by_id['odd0']))
        self.assertLess(t.effective_noise(), taste.NOISE)


class RecentListening(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.addCleanup(self.store.close)

    def song(self, track_id, artist):
        self.store.upsert_track(track_id, title=track_id, artist=artist, genre='city pop', bpm=100, duration=200)

    def test_a_song_you_replay_counts_for_more(self):
        self.song('replayed', 'A')
        for i in range(2):   # twice in one evening
            self.store.record_play('replayed', 200, 200, NOW - 2 * DAY + i * 600)
        with_bonus = taste.Taste(self.store, NOW).track['replayed']
        old = taste.REPLAY_BONUS
        taste.REPLAY_BONUS = 0
        self.addCleanup(setattr, taste, 'REPLAY_BONUS', old)
        self.assertGreater(with_bonus, taste.Taste(self.store, NOW).track['replayed'])

    def long_song(self, track_id, artist, seconds):
        self.store.upsert_track(track_id, title=track_id, artist=artist, genre='city pop', bpm=100, duration=seconds)

    def artist_score(self, name, boost=None):
        if boost is not None:
            old = taste.LISTEN_BOOST_WEIGHT
            taste.LISTEN_BOOST_WEIGHT = boost
            self.addCleanup(setattr, taste, 'LISTEN_BOOST_WEIGHT', old)
        return taste.Taste(self.store, NOW).artist[name.lower()]

    def test_an_artist_you_spent_more_minutes_on_this_week_ranks_higher(self):
        for i in range(3):   # same number of finished plays, but ten times the time
            self.long_song('long%d' % i, 'Long Player', 600)
            self.long_song('short%d' % i, 'Short Player', 60)
            self.store.record_play('long%d' % i, 600, 600, NOW - DAY)
            self.store.record_play('short%d' % i, 60, 60, NOW - DAY)
        boost = taste.LISTEN_BOOST_WEIGHT
        self.assertAlmostEqual(self.artist_score('Long Player', 0), self.artist_score('Short Player', 0))
        self.assertGreater(self.artist_score('Long Player', boost), self.artist_score('Short Player'))

    def test_listening_older_than_a_week_gives_no_boost(self):
        self.long_song('old', 'Old Habit', 600)
        for i in range(3):
            self.store.record_play('old', 600, 600, NOW - (taste.LISTEN_DAYS + 3) * DAY + i * 3600)
        self.assertEqual(taste.listening_minutes(self.store.tracks(), self.store.plays(), NOW), {})
        self.assertAlmostEqual(self.artist_score('Old Habit'), self.artist_score('Old Habit', 0))

    def test_skipping_an_artist_never_earns_the_boost(self):
        self.long_song('skipped', 'Skipped', 600)
        for i in range(4):
            self.store.record_play('skipped', 5, 600, NOW - DAY + i * 3600)
        self.assertLessEqual(self.artist_score('Skipped'), 0)
        self.assertAlmostEqual(self.artist_score('Skipped'), self.artist_score('Skipped', 0))

    def test_listened_time_counts_the_song_length_at_most_and_stays_under_the_top(self):
        self.long_song('loop', 'Loop', 100)
        self.store.record_play('loop', 5000, 100, NOW - 3600)   # a bad reading must not count 83 minutes
        self.assertAlmostEqual(taste.listening_minutes(self.store.tracks(), self.store.plays(), NOW)['loop'], 100 / 60)
        for i in range(30):
            self.store.record_play('loop', 100, 100, NOW - i * 3600 - 60)
        self.assertLess(self.artist_score('Loop'), 1.0)

    def test_the_song_that_ended_a_search_beats_one_that_just_came_on(self):
        for tid in ('landed', 'alone', 'x1', 'x2', 'x3'):
            self.song(tid, tid)
        for i, tid in enumerate(('x1', 'x2', 'x3')):   # skipping through songs, then one holds
            self.store.record_play(tid, 4, 200, NOW - 3600 + i * 8)
        self.store.record_play('landed', 200, 200, NOW - 3600 + 30)
        self.store.record_play('alone', 200, 200, NOW - 3600 - 300)
        t = taste.Taste(self.store, NOW)
        self.assertGreater(t.track['landed'], t.track['alone'] + 0.03)

    def test_an_artist_you_play_all_week_beats_one_with_a_single_song_played_five_times(self):
        self.song('thin', 'Thin')
        for i in range(5):
            self.store.record_play('thin', 200, 200, NOW - DAY - i * 600)
        for s in range(10):
            self.song('deep%d' % s, 'Deep')
            for i in range(2):
                self.store.record_play('deep%d' % s, 200, 200, NOW - DAY - i * 3600 - s * 900)
        t = taste.Taste(self.store, NOW)
        self.assertGreater(t.artist['deep'], t.artist['thin'])

    def test_a_favorite_you_stopped_playing_fades_even_with_many_plays(self):
        self.song('old', 'A'), self.song('fresh', 'B')
        for i in range(26):
            self.store.record_play('old', 200, 200, NOW - 60 * DAY - i * 600)
            self.store.record_play('fresh', 200, 200, NOW - DAY - i * 600)
        t = taste.Taste(self.store, NOW)
        self.assertGreater(t.track['fresh'], 0.95)
        self.assertLess(t.track['old'], 0.7)
        self.assertGreater(t.track['old'], 0)

    def test_a_five_star_song_does_not_fade_with_time(self):
        self.song('star', 'A')
        self.store.upsert_track('star', rating=5)
        self.assertGreater(taste.Taste(self.store, NOW).track['star'], 0.95)

    def test_an_artist_written_two_ways_is_one_artist(self):
        self.song('one', 'Kingo Hamada')
        self.store.upsert_track('two', title='two', artist='Kingo Hamada (濱田金吾)', genre='city pop', bpm=100, duration=200)
        self.store.record_play('one', 200, 200, NOW - DAY)
        self.store.record_play('two', 200, 200, NOW - DAY)
        self.assertEqual(list(taste.Taste(self.store, NOW).artist), ['kingo hamada'])

    def test_skips_made_while_browsing_do_not_put_a_loved_song_on_cooldown(self):
        for i in range(12):
            self.store.upsert_track('love', title='Love', artist='A', genre='pop', bpm=100, duration=200)
            self.store.record_play('love', 200, 200, NOW - DAY - i * 3600)
        for n in range(3):
            self.song('x%d' % n, 'B')
        base = NOW - 3000
        for n, tid in enumerate(('x0', 'love', 'x1', 'love', 'x2', 'love')):
            self.store.record_play(tid, 3, 200, base + n * 10)
        t = taste.Taste(self.store, NOW)
        self.assertNotIn('love', t.skip_streaked)
        self.assertGreater(t.track['love'], 0.7)

    def test_two_files_of_one_song_share_their_plays(self):
        for tid in ('copy_a', 'copy_b', 'single'):
            self.store.upsert_track(tid, title='Same Song' if tid != 'single' else 'Other', artist='A', genre='pop', bpm=100, duration=200)
        self.store.record_play('copy_a', 200, 200, NOW - 3 * DAY)
        self.store.record_play('copy_b', 200, 200, NOW - 13 * DAY)
        self.store.record_play('single', 200, 200, NOW - 3 * DAY)
        t = taste.Taste(self.store, NOW)
        self.assertAlmostEqual(t.track['copy_a'], t.track['copy_b'])
        self.assertGreater(t.track['copy_a'], t.track['single'] + 0.1)

    def test_an_artist_you_skip_is_still_disliked(self):
        for s in range(5):
            self.song('bad%d' % s, 'Bad')
            self.store.record_play('bad%d' % s, 3, 200, NOW - DAY - s * 7200)
        self.assertLess(taste.Taste(self.store, NOW).artist['bad'], 0)


class Moods(unittest.TestCase):
    def test_genre_and_bpm_decide_mood(self):
        self.assertTrue(taste.in_mood({'genre': 'Ambient', 'bpm': 70}, 'calm'))
        self.assertTrue(taste.in_mood({'genre': 'Rock', 'bpm': 150}, 'energetic'))
        self.assertFalse(taste.in_mood({'genre': 'Rock', 'bpm': 150}, 'calm'))

    def test_genre_alone_is_enough(self):
        self.assertTrue(taste.in_mood({'genre': 'ambient'}, 'calm'))

    def test_bpm_alone_is_not_enough(self):
        self.assertFalse(taste.in_mood({'bpm': 70}, 'calm'))

    def test_tempo_outside_the_range_rules_a_mood_out(self):
        self.assertFalse(taste.in_mood({'genre': 'ambient', 'bpm': 200}, 'calm'))

    def test_heartbreak_and_love_come_from_the_words_not_the_genre(self):
        sad = '\n'.join(['[00:01.00] I cried when you left me', 'Now I am alone', 'goodbye my friend', 'it hurts',
                         'la la', 'la la', 'oh', 'yeah', 'oh', 'mm'])
        love = '\n'.join(['I love you baby', 'hold me tight', 'forever and ever', 'you and me', 'oh', 'yeah', 'mm',
                          'la', 'la', 'ooh'])
        self.assertEqual(taste.lyric_feeling(sad), 'heartbreak')
        self.assertEqual(taste.lyric_feeling(love), 'love')
        self.assertIsNone(taste.lyric_feeling('\n'.join(['君がいない夜'] * 12)))   # cues are English: cannot tell
        funky_soul = {'genre': 'Soul', 'bpm': 90, 'title': 'Fly Away', 'feeling': 'neutral'}
        self.assertFalse(taste.in_mood(funky_soul, 'heartbreak'))
        self.assertFalse(taste.in_mood({'genre': 'Cutscenes', 'bpm': 70, 'title': 'Lon Lon Ranch'}, 'heartbreak'))
        self.assertTrue(taste.in_mood({'genre': 'R&B', 'bpm': 133, 'feeling': 'heartbreak'}, 'heartbreak'))
        self.assertTrue(taste.in_mood({'genre': 'Pop', 'title': 'Cry Me a River'}, 'heartbreak'))
        self.assertFalse(taste.in_mood({'genre': 'Jazz', 'title': 'Alone'}, 'heartbreak'))   # an instrumental
        self.assertFalse(taste.in_mood({'genre': 'Soul', 'bpm': 80, 'feeling': 'heartbreak'}, 'love_songs'))

    def test_rap_and_songs_whose_lyrics_are_not_about_love_are_not_love_songs(self):
        movie_theme = {'genre': 'Soul/Funk/R&B', 'bpm': 100, 'title': 'Men In Black', 'feeling': 'neutral'}
        self.assertFalse(taste.in_mood(movie_theme, 'love_songs'))
        self.assertFalse(taste.in_mood(movie_theme, 'romance'))
        self.assertFalse(taste.in_mood({'genre': 'Hip Hop;R&B', 'bpm': 90, 'title': 'x'}, 'love_songs'))
        self.assertTrue(taste.in_mood({'genre': 'R&B', 'bpm': 80, 'title': 'x'}, 'love_songs'))        # no lyrics yet

    def test_the_zelda_rip_stays_out_of_made_lists_but_real_soundtracks_stay_in(self):
        rip = {'id': 'C:\\Music\\Ocarina of Time (game rip)\\Areas\\Kokiri Forest.flac', 'genre': 'Areas & Towns'}
        merged = {'id': 'C:\\Music\\Ocarina of Time (merged)\\x.flac', 'genre': 'Other'}
        soundtrack = {'id': 'C:\\Music\\Toby Fox\\DELTARUNE (Original Game Soundtrack)\\x.flac',
                      'genre': 'Video Game music'}
        self.assertTrue(taste.is_game_rip(rip))
        self.assertTrue(taste.is_game_rip(merged))
        self.assertFalse(taste.is_game_rip(soundtrack))
        store = Store()
        self.addCleanup(store.close)
        for t in (rip, soundtrack):
            store.upsert_track(t['id'], title='t', genre=t['genre'], bpm=80, duration=100)
        self.assertEqual([t['id'] for t in taste.Taste(store).tracks], [soundtrack['id']])

    def test_jazz_tagged_city_pop_needs_love_lyrics_to_be_a_love_song(self):
        goblins = {'genre': 'Jazz;City Pop', 'bpm': 90, 'title': 'Seven Goblins'}    # The Rainbow Goblins, narrated
        self.assertFalse(taste.in_mood(goblins, 'love_songs'))
        self.assertFalse(taste.in_mood(goblins, 'romance'))
        self.assertTrue(taste.in_mood(dict(goblins, feeling='love'), 'love_songs'))
        self.assertTrue(taste.in_mood({'genre': 'City Pop', 'bpm': 90, 'title': 'Plastic Love'}, 'love_songs'))

    def test_vocal_remover_stems_stay_out_but_real_instrumental_versions_stay_in(self):
        self.assertTrue(taste.is_stem({'id': 'C:\\m\\1_Luis Miguel - Ahora_model_bs_roformer_ep_317_(Vocals).wav'}))
        self.assertTrue(taste.is_stem({'id': 'C:\\m\\1_04 - Crystal Dolphin (2020 Remastered)_(Instrumental).wav'}))
        self.assertTrue(taste.is_stem({'id': 'C:\\m\\Dungeon Layers (Other).flac'}))
        self.assertFalse(taste.is_stem({'id': 'C:\\m\\02. Bloody Stream (Instrumental).m4a'}))

    def test_a_fast_song_is_energetic_unless_it_is_soft_sad_or_acoustic(self):
        self.assertTrue(taste.in_mood({'genre': 'Pop', 'bpm': 130, 'title': 'Rasputin'}, 'energetic'))
        self.assertFalse(taste.in_mood({'genre': 'Indie Folk', 'bpm': 150, 'title': 'x'}, 'energetic'))
        self.assertFalse(taste.in_mood({'genre': 'Anime', 'bpm': 140, 'title': 'Chase (Acoustic Ver.)'}, 'energetic'))
        self.assertFalse(taste.in_mood({'genre': 'Pop', 'bpm': 140, 'title': 'Chase (Acoustic Ver.)'}, 'energetic'))
        self.assertFalse(taste.in_mood({'genre': 'Pop', 'bpm': 140, 'feeling': 'heartbreak'}, 'energetic'))

    def test_genre_matches_whole_words_only(self):
        self.assertFalse(taste.in_mood({'genre': 'Post-Rock', 'bpm': 130}, 'energetic'))
        self.assertTrue(taste.in_mood({'genre': 'Hard Rock'}, 'energetic'))
        self.assertFalse(taste.in_mood({'genre': 'Therapy'}, 'energetic'))

    def test_stored_mood_is_trimmed_and_case_insensitive_and_blank_falls_back(self):
        self.assertTrue(taste.in_mood({'genre': 'rock', 'mood': ' Calm '}, 'calm'))
        self.assertTrue(taste.in_mood({'genre': 'ambient', 'mood': ''}, 'calm'))

    def test_stored_mood_overrides_heuristics(self):
        self.assertTrue(taste.in_mood({'genre': 'rock', 'bpm': 150, 'mood': 'calm'}, 'calm'))
        self.assertFalse(taste.in_mood({'genre': 'ambient', 'bpm': 70, 'mood': 'energetic'}, 'calm'))

    def test_all_new_moods_score_genre_bpm_range_and_exclusions(self):
        expected = {
            'calm', 'energetic', 'focus', 'late_night',
            'romance', 'love_songs', 'bedroom_pop', 'heartbreak',
            'chill_pop', 'feel_good', 'workout', 'rainy_day', 'road_trip',
        }
        self.assertEqual(set(taste.MOODS), expected)
        cases = [
            ('romance', 'Neo-Soul', 78, 200),
            ('love_songs', 'Ballad', 84, 190),
            ('bedroom_pop', 'Bedroom Pop', 96, 150),
            ('heartbreak', 'Emo', 76, 150),
            ('chill_pop', 'Chill Pop', 98, 160),
            ('feel_good', 'Funk', 116, 180),
            ('workout', 'EDM', 138, 225),
            ('rainy_day', 'Chamber Pop', 72, 160),
            ('road_trip', 'Classic Rock', 118, 180),
        ]
        for mood, genre, good_bpm, bad_bpm in cases:
            self.assertEqual(taste.mood_score({'genre': genre, 'bpm': good_bpm}, mood), 1.0, mood)
            self.assertTrue(taste.in_mood({'genre': genre, 'bpm': good_bpm}, mood), mood)
            self.assertEqual(taste.mood_score({'genre': genre}, mood), 0.6, mood)
            self.assertTrue(taste.in_mood({'genre': genre}, mood), mood)
            self.assertEqual(taste.mood_score({'bpm': good_bpm}, mood), 0.4, mood)
            self.assertFalse(taste.in_mood({'bpm': good_bpm}, mood), mood)
            self.assertEqual(taste.mood_score({'genre': genre, 'bpm': bad_bpm}, mood), 0.0, mood)
            self.assertFalse(taste.in_mood({'genre': genre, 'bpm': bad_bpm}, mood), mood)

        self.assertFalse(taste.in_mood({'genre': 'Dance Pop', 'bpm': 105}, 'chill_pop'))
        self.assertFalse(taste.in_mood({'genre': 'Post-Rock', 'bpm': 135}, 'workout'))
        self.assertFalse(taste.in_mood({'genre': 'Death Metal', 'bpm': 130}, 'road_trip'))
        self.assertFalse(any(taste.in_mood({'genre': 'polka', 'bpm': 110}, m) for m in taste.MOODS))

    def test_moods_for_hour_ranks_fitting_moods_by_time_of_day(self):
        s = Store()
        self.addCleanup(s.close)
        t = taste.Taste(s, NOW)
        afternoon = t.moods_for_hour(14)
        late_night = t.moods_for_hour(23)
        self.assertLess(afternoon.index('feel_good'), afternoon.index('heartbreak'))
        self.assertLess(afternoon.index('workout'), afternoon.index('romance'))
        self.assertLess(late_night.index('romance'), late_night.index('workout'))
        self.assertLess(late_night.index('bedroom_pop'), late_night.index('energetic'))


class Generate(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.addCleanup(self.store.close)
        library(self.store)

    def test_only_tracks_of_the_mood(self):
        ids = taste.Taste(self.store, NOW).generate('calm', 10, random.Random(1))
        self.assertEqual(len(ids), 4)  # two of Mira Vale's three
        self.assertLessEqual(set(ids), {'a1', 'a2', 'a3', 'b1', 'c1'})

    def test_loved_tracks_come_first(self):
        for _ in range(4):
            self.store.record_play('b1', 200, 200, NOW)
        self.store.record_play('a1', 3, 200, NOW)
        ids = taste.Taste(self.store, NOW).generate('calm', 10, random.Random(1))
        self.assertEqual(ids[0], 'b1')
        self.assertNotIn('a1', ids)  # the skipped song is the one left out

    def test_artist_cap_spreads_artists_and_leaves_the_mix_short(self):
        taste_ = taste.Taste(self.store, NOW)
        self.assertEqual(len({i[0] for i in taste_.generate('calm', 3, random.Random(1))}), 3)
        self.assertEqual(len(taste_.generate('calm', 5, random.Random(1))), 4)

    def test_mood_mix_keeps_two_songs_an_artist_even_when_few_artists_fit(self):
        for i in range(12):
            self.store.upsert_track(f'z{i}', title=f'Z {i}', artist='Zed' if i < 6 else 'Yak', genre='ambient', bpm=70)
        t = taste.Taste(self.store, NOW)
        artists = {x['id']: x['artist'] for x in t.tracks}
        picked = [artists[i] for i in t.generate('calm', 40, random.Random(1))]
        self.assertEqual(max(picked.count(a) for a in picked), 2)

    def test_tracks_without_an_artist_are_not_capped_together(self):
        for i in range(10):
            self.store.upsert_track(f'n{i}', genre='ambient', bpm=70, rating=5)
        ids = taste.Taste(self.store, NOW).generate('calm', 10, random.Random(1))
        self.assertEqual(sum(i.startswith('n') for i in ids), 10)

    def test_failed_auto_playlist_write_keeps_the_old_lists(self):
        self.store.replace_auto_playlists('d1', [{'name': 'A', 'kind': 'mood', 'tracks': ['a1']}])
        twice = [{'name': 'D', 'kind': 'mood', 'tracks': []}] * 2
        with self.assertRaises(Exception):
            self.store.replace_auto_playlists('d2', twice)
        self.store.upsert_track('x', title='X')
        self.assertEqual([p['name'] for p in self.store.auto_playlists()], ['A'])

    def test_size_limit(self):
        self.assertEqual(len(taste.Taste(self.store, NOW).generate('calm', 2, random.Random(1))), 2)

    def test_exploration_reserves_twenty_percent_from_high_affinity_never_disliked(self):
        s = Store()
        self.addCleanup(s.close)
        for i in range(20):
            s.upsert_track(f'fav{i}', title=f'Fav {i}', artist=f'FavArt{i}', genre='ambient', bpm=72, duration=200)
            for j in range(3):
                s.record_play(f'fav{i}', 200, 200, NOW - j * 10)
        for i in range(8):
            s.upsert_track(f'exp{i}', title=f'Exp {i}', artist=f'FavArt{i}', genre='ambient', bpm=72, duration=200)
        for i in range(8):
            s.upsert_track(f'bad{i}', title=f'Bad {i}', artist='HatedArt', genre='acoustic', bpm=72, duration=200)
        s.upsert_track('bad_seed', title='Bad Seed', artist='HatedArt', genre='acoustic', bpm=72, duration=200)
        s.record_play('bad_seed', 2, 200, NOW)
        t = taste.Taste(s, NOW)
        ids = t.generate('calm', 20, random.Random(1))
        self.assertEqual(len(ids), 20)
        exp_hits = sum(1 for i in ids if i.startswith('exp'))
        self.assertGreaterEqual(exp_hits, round(20 * taste.EXPLORE_RATIO))
        self.assertFalse(any(i.startswith('bad') for i in ids))

    def test_diversity_artist_spacing_cap_and_smooth_bpm_transitions(self):
        s = Store()
        self.addCleanup(s.close)
        bpms = [68, 70, 74, 78, 82, 86, 90, 94, 128, 132, 136, 140, 144, 148, 152, 156]
        for i, bpm in enumerate(bpms):
            artist = 'HeavyArtist' if i < 8 else f'Other{i % 6}'
            s.upsert_track(f't{i}', title=f'T{i}', artist=artist, genre='electronic', bpm=bpm, duration=200)
            s.record_play(f't{i}', 200, 200, NOW - i)
        for j in range(10):
            s.upsert_track(f'm{j}', title=f'M{j}', artist=f'More{j % 5}', genre='electronic', bpm=72 + j * 8, duration=200)
            s.record_play(f'm{j}', 200, 200, NOW - 20 - j)
        t = taste.Taste(s, NOW)
        ids = t.pick(t.tracks, 20, random.Random(7))
        self.assertEqual(len(ids), 20)
        by_id = {tr['id']: tr for tr in t.tracks}
        artists = [(by_id[i].get('artist') or '').lower() for i in ids]
        for start in range(len(artists)):
            window = [a for a in artists[start:start + taste.ARTIST_WINDOW] if a]
            self.assertEqual(len(window), len(set(window)))
        cap = max(1, int(20 * taste.ARTIST_CAP_RATIO))
        self.assertLessEqual(artists.count('heavyartist'), cap)
        picked_bpms = [by_id[i]['bpm'] for i in ids]
        mean_jump = sum(abs(picked_bpms[k + 1] - picked_bpms[k]) for k in range(len(picked_bpms) - 1)) / (len(picked_bpms) - 1)
        self.assertLess(mean_jump, 25.0)
        self.assertEqual(taste.bpm_transition_penalty(None, 120), 0.0)
        self.assertGreater(taste.bpm_transition_penalty(70, 150), taste.bpm_transition_penalty(70, 80))

    def test_mood_generate_caps_artist_at_two_keeps_favorites_and_smooth_genres(self):
        s = Store()
        self.addCleanup(s.close)
        for i in range(10):
            art = 'StarArtist;Guest' if i == 0 else 'StarArtist'
            s.upsert_track(f'star{i}', title=f'Star {i}', artist=art, genre='ambient', bpm=72, duration=200, rating=5)
            s.record_play(f'star{i}', 200, 200, NOW - i * 10)
        for i in range(18):
            s.upsert_track(f'fav{i}', title=f'Fav {i}', artist=f'FavArt{i % 9}',
                           genre='ambient' if i % 2 == 0 else 'jazz', bpm=70 + (i % 4) * 5, duration=200)
            s.record_play(f'fav{i}', 200, 200, NOW - 20 - i)
            s.record_play(f'fav{i}', 200, 200, NOW - 40 - i)
        for i in range(25):
            s.upsert_track(f'exp{i}', title=f'Exp {i}', artist=f'ExpArt{i % 10}',
                           genre='ambient' if i % 2 == 0 else 'jazz', bpm=72 + (i % 4) * 5, duration=200)
        t = taste.Taste(s, NOW)
        ids = t.generate('calm', 40, random.Random(3))
        self.assertEqual(len(ids), 40)
        by_id = {tr['id']: tr for tr in t.tracks}
        artists = [by_id[i]['artist'].split(';')[0] for i in ids]
        self.assertLessEqual(artists.count('StarArtist'), 2)
        for a in set(artists):
            self.assertLessEqual(artists.count(a), 2)
        favs = sum(1 for i in ids if i.startswith(('star', 'fav')))
        exps = sum(1 for i in ids if i.startswith('exp'))
        self.assertGreaterEqual(favs, round(40 * 0.4))
        self.assertGreaterEqual(exps, round(40 * taste.EXPLORE_RATIO))
        # Adjacent genre switches should be kept low by smooth genre ordering
        switches = sum(1 for k in range(len(ids) - 1) if by_id[ids[k]]['genre'] != by_id[ids[k + 1]]['genre'])
        self.assertLessEqual(switches, 10)
        self.assertEqual(taste.genre_transition_penalty({'genre': 'ambient'}, {'genre': 'ambient'}), 0.0)
        self.assertGreater(taste.genre_transition_penalty({'genre': 'ambient'}, {'genre': 'jazz'}), 0.0)

    def test_song_key_normalizes_title_and_first_artist(self):
        k = taste.song_key
        base = k({'title': 'Die With a Smile', 'artist': 'Lady Gaga & Bruno Mars'})
        self.assertIsNotNone(base)
        self.assertEqual(k({'title': 'Die With A Smile', 'artist': 'Lady Gaga'}), base)
        self.assertEqual(k({'title': 'Die With a Smile (Single Version)', 'artist': 'Lady Gaga; Bruno Mars'}), base)
        self.assertEqual(k({'title': 'Die With a Smile [2024 Remaster]', 'artist': 'Lady Gaga, Bruno Mars'}), base)
        self.assertEqual(k({'title': 'Die With a Smile (feat. Bruno Mars)', 'artist': 'Lady Gaga feat. Bruno Mars'}), base)
        self.assertEqual(
            k({'title': "Don't Stop Me Now (2011 Remaster)", 'artist': 'Queen'}),
            k({'title': 'Dont Stop Me Now', 'artist': 'Queen'}),
        )
        self.assertEqual(
            k({'title': 'Mr. Brightside (Album Version)', 'artist': 'The Killers'}),
            k({'title': 'Mr Brightside', 'artist': 'The Killers'}),
        )
        self.assertNotEqual(
            k({'title': 'Die With a Smile', 'artist': 'Lady Gaga'}),
            k({'title': 'Die With a Smile', 'artist': 'Bruno Mars'}),
        )
        self.assertIsNone(k({'title': '', 'artist': 'Lady Gaga'}))
        self.assertIsNone(k({'artist': 'Lady Gaga'}))

    def test_mood_mix_keeps_one_copy_per_song_preferring_liked_then_plays_then_flac(self):
        s = Store()
        self.addCleanup(s.close)
        # 5 distinct songs so mood mix meets MIN_TRACKS, with duplicates for the first 3
        # Song 1: liked mp3 beats more-played flac
        s.upsert_track('C:\\Music\\s1.mp3', title='Die With a Smile', artist='Lady Gaga', genre='pop', bpm=110, duration=200, rating=5)
        s.upsert_track('C:\\Music\\s1.flac', title='Die With A Smile (Single Version)', artist='Lady Gaga & Bruno Mars', genre='pop', bpm=110, duration=200)
        for i in range(4):
            s.record_play('C:\\Music\\s1.flac', 200, 200, NOW - i * 10)
        # Song 2: more-played mp3 beats unplayed flac
        s.upsert_track('C:\\Music\\s2.mp3', title='Song Two', artist='Artist B', genre='funk', bpm=115, duration=200)
        s.upsert_track('C:\\Music\\s2.flac', title='Song Two (2020 Remaster)', artist='Artist B; Guest', genre='funk', bpm=115, duration=200)
        for i in range(3):
            s.record_play('C:\\Music\\s2.mp3', 200, 200, NOW - i * 10)
        # Song 3: equal plays and unliked -> FLAC beats MP3
        s.upsert_track('C:\\Music\\s3.mp3', title="Don't Stop", artist='Artist C', genre='disco', bpm=120, duration=200)
        s.upsert_track('C:\\Music\\s3.flac', title='Dont Stop (Album Version)', artist='Artist C, Guest', genre='disco', bpm=120, duration=200)
        # Songs 4 & 5: unique fillers
        s.upsert_track('C:\\Music\\s4.flac', title='Four', artist='Artist D', genre='funk', bpm=112, duration=200)
        s.upsert_track('C:\\Music\\s5.flac', title='Five', artist='Artist E', genre='funk', bpm=118, duration=200)

        ids = taste.Taste(s, NOW).generate('feel_good', 40, random.Random(1))
        self.assertEqual(len(ids), 5)
        self.assertIn('C:\\Music\\s1.mp3', ids)
        self.assertNotIn('C:\\Music\\s1.flac', ids)
        self.assertIn('C:\\Music\\s2.mp3', ids)
        self.assertNotIn('C:\\Music\\s2.flac', ids)
        self.assertIn('C:\\Music\\s3.flac', ids)
        self.assertNotIn('C:\\Music\\s3.mp3', ids)


class FakeClient:
    def __init__(self, reply):
        self.reply, self.sent = reply, []

    def complete(self, system, user, max_tokens=400):
        self.sent.append(user)
        return self.reply


class Ai(unittest.TestCase):
    TRACKS = [{'id': 'a1'}, {'id': 'e1'}, {'id': 'b1'}]

    def test_mix_naming_model_code_is_removed(self):
        for symbol in ('name_mixes', 'validate_mix_name', 'pick_fallback_name', 'FALLBACK_NAMES'):
            self.assertFalse(hasattr(ai, symbol), symbol)

    def test_ids_paths_and_private_fields_are_never_sent(self):
        client = FakeClient('{}')
        track = {'id': 'C:/Music/slow.flac', 'title': 'Slow Rain', 'artist': 'Mira Vale', 'genre': 'ambient',
                 'bpm': 70, 'path': 'C:/Music/other.flac', 'rating': 5}
        ai.dj_line(client, track, track, 'calm', 'evening')
        for sent in client.sent:
            self.assertNotIn('C:/Music', sent)
            self.assertNotIn('rating', sent)
            self.assertIn('Mira Vale', sent)

    def test_dj_line_handles_a_missing_song_and_a_failing_model(self):
        self.assertRegex(ai.dj_line(FakeClient('Welcome in.'), None, {'title': 'x'}, 'calm', 'night'),
                         r'^(?:(?:Alright|Man|Yo), )?[Ww]elcome in! (Coming up next|Playing next|Up next|Next up|Next on the radio|On deck), x\.$')

        class Down:
            def complete(self, *args, **kwargs):
                raise ai.AiError('down')

        self.assertEqual(ai.dj_line(Down(), {'title': 'a'}, {'title': 'b'}, 'calm', 'night'), '')

    def test_dj_line_is_trimmed(self):
        line = ai.dj_line(FakeClient('  "Smooth one in the dark."\n'), {'id': 'a'}, {'title': 'Song', 'artist': 'Band'}, 'calm', 'night')
        self.assertRegex(line, r'^(?:(?:Alright|Man|Yo), )?[Ss]mooth one in the dark! (Coming up next|Playing next|Up next|Next up|Next on the radio|On deck), Song, by Band\.$')
        self.assertEqual(ai.dj_line(FakeClient('A line.'), None, {'id': 'b'}, 'calm', 'night'), '')

    def http_error(self, code):
        import urllib.error
        import io
        return urllib.error.HTTPError('http://x', code, 'err', {}, io.BytesIO(b''))

    def ok_response(self):
        import io
        body = json.dumps({'candidates': [{'content': {'parts': [{'text': 'hello'}]}}]}).encode()
        return io.BytesIO(body)

    def test_overloaded_server_is_retried(self):
        from unittest import mock
        client = ai.Client('gemini', 'k')
        with mock.patch('ai.urllib.request.urlopen', side_effect=[self.http_error(503), self.http_error(429), self.ok_response()]) as call, \
                mock.patch('ai.time.sleep'):
            self.assertEqual(client.complete('s', 'u'), 'hello')
        self.assertEqual(call.call_count, 3)

    def test_reply_split_across_parts_is_joined(self):
        import io
        from unittest import mock
        body = json.dumps({'candidates': [{'content': {'parts': [{'text': 'That ambient drift '}, {'text': 'into AC/DC.'}]}}]})
        with mock.patch('ai.urllib.request.urlopen', return_value=io.BytesIO(body.encode())):
            self.assertEqual(ai.Client('gemini', 'k').complete('s', 'u'), 'That ambient drift into AC/DC.')

    def test_other_http_errors_are_not_retried_and_become_ai_errors(self):
        from unittest import mock
        with mock.patch('ai.urllib.request.urlopen', side_effect=[self.http_error(404)]) as call, mock.patch('ai.time.sleep'):
            with self.assertRaises(ai.AiError):
                ai.Client('gemini', 'k').complete('s', 'u')
        self.assertEqual(call.call_count, 1)

    def test_empty_or_blocked_replies_become_ai_errors(self):
        import io
        from unittest import mock
        for body in ({'candidates': []}, {'candidates': [{'finishReason': 'SAFETY'}]}, {}):
            with mock.patch('ai.urllib.request.urlopen', return_value=io.BytesIO(json.dumps(body).encode())):
                with self.assertRaises(ai.AiError):
                    ai.Client('gemini', 'k').complete('s', 'u')

    def test_timeouts_become_ai_errors(self):
        from unittest import mock
        with mock.patch('ai.urllib.request.urlopen', side_effect=TimeoutError('slow')):
            with self.assertRaises(ai.AiError):
                ai.Client('gemini', 'k').complete('s', 'u')

    def with_keys(self, **keys):
        import os
        from unittest import mock
        env = {k: v for k, v in os.environ.items() if k not in ('ANTHROPIC_API_KEY', 'GEMINI_API_KEY', 'MIDNIGHT_AI_MODEL')}
        env['MIDNIGHT_AI_PROVIDER'] = 'cloud'
        return mock.patch.dict(os.environ, {**env, **keys}, clear=True)

    def test_no_keys_means_no_client(self):
        with self.with_keys():
            self.assertIsNone(ai.Client.from_env())

    def test_gemini_is_preferred_when_both_keys_exist(self):
        with self.with_keys(GEMINI_API_KEY='g', ANTHROPIC_API_KEY='a'):
            self.assertEqual(ai.Client.from_env().provider, 'gemini')
        with self.with_keys(ANTHROPIC_API_KEY='a'):
            self.assertEqual(ai.Client.from_env().provider, 'anthropic')


class BadInput(unittest.TestCase):
    def test_a_rejected_write_leaves_no_half_row(self):
        store = Store()
        with self.assertRaises(OverflowError):
            store.upsert_track('x', title='partial', artist=10 ** 400)
        store.set_meta('unrelated', 1)   # any later commit must not save the half row
        self.assertEqual(store.tracks(), [])

    def test_a_play_dated_outside_the_calendar_is_ignored(self):
        store = Store()
        store.upsert_track('C:/a.flac', title='a', genre='rock')
        store.record_play('C:/a.flac', 100, 180, 1e100)
        store.record_play('C:/a.flac', 100, 180, 1_780_000_000)
        self.assertEqual([p['at'] for p in store.plays()], [1_780_000_000])
        taste.Taste(store, now=1_780_000_100)   # must not raise

    def test_replace_auto_playlists_rolls_back_inside_all_or_nothing(self):
        store = Store()
        self.addCleanup(store.close)
        store.replace_auto_playlists('d1', [{'name': 'Keep', 'kind': 'mood', 'tracks': ['a1']}])
        with self.assertRaises(RuntimeError):
            with store.all_or_nothing():
                store.replace_auto_playlists('d2', [{'name': 'New', 'kind': 'mood', 'tracks': ['b1']}])
                raise RuntimeError('abort')
        self.assertEqual([p['name'] for p in store.auto_playlists()], ['Keep'])


class Datafile(unittest.TestCase):
    def test_read_json_kept_handles_missing_damaged_and_locked_files(self):
        import os
        from pathlib import Path
        import tempfile
        from unittest import mock
        import datafile

        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'state.json')
            damaged = path + '.damaged'

            self.assertEqual(datafile.read_json_kept(path), {})
            self.assertFalse(os.path.exists(damaged))

            datafile.write_json(path, {'a': 1})
            self.assertEqual(datafile.read_json_kept(path), {'a': 1})
            self.assertEqual(datafile.read_json_kept(Path(path)), {'a': 1})

            for payload in (b'{broken', b'\xff\xfe', b'[1, 2]'):
                with open(path, 'wb') as f:
                    f.write(payload)
                self.assertEqual(datafile.read_json_kept(path), {})
                self.assertFalse(os.path.exists(path))
            # every damaged copy is kept: the first as .damaged, later ones under numbered names
            with open(damaged, 'rb') as f:
                self.assertEqual(f.read(), b'{broken')
            with open(damaged + '2', 'rb') as f:
                self.assertEqual(f.read(), b'\xff\xfe')
            with open(damaged + '3', 'rb') as f:
                self.assertEqual(f.read(), b'[1, 2]')

            datafile.write_json(path, {'keep': True})
            real_open = open

            def locked_open(target, *args, **kwargs):
                if isinstance(target, (str, os.PathLike)) and os.path.abspath(os.fspath(target)) == os.path.abspath(path):
                    raise PermissionError('locked')
                return real_open(target, *args, **kwargs)

            with mock.patch('builtins.open', side_effect=locked_open):
                with self.assertRaises(PermissionError):
                    datafile.read_json_kept(path)
                self.assertEqual(datafile.read_json(path), {})
            self.assertEqual(datafile.read_json_kept(path), {'keep': True})

    def test_write_text_and_write_json_fsync_before_replace(self):
        import os
        import tempfile
        from unittest import mock
        import datafile

        with tempfile.TemporaryDirectory() as folder:
            for name, write in (
                ('a.txt', lambda p: datafile.write_text(p, 'hello')),
                ('b.json', lambda p: datafile.write_json(p, {'ok': True})),
            ):
                events = []
                real_fsync = os.fsync
                real_replace = os.replace

                def track_fsync(fd):
                    events.append('fsync')
                    return real_fsync(fd)

                def track_replace(src, dst):
                    events.append('replace')
                    return real_replace(src, dst)

                with mock.patch('datafile.os.fsync', side_effect=track_fsync), \
                        mock.patch('datafile.os.replace', side_effect=track_replace):
                    write(os.path.join(folder, name))
                self.assertEqual(events, ['fsync', 'replace'], name)


if __name__ == '__main__':
    unittest.main()


class DjLinePrompt(unittest.TestCase):
    def test_prompt_asks_for_a_true_detail_without_inventing(self):
        seen = {}

        class Fake:
            def complete(self, system, user, max_tokens=0):
                seen['system'] = system
                return '"Here is a song."'
        import ai
        self.assertTrue(ai.dj_line(Fake(), None, {'title': 'T', 'artist': 'A'}, 'calm', 'evening').startswith('Here is a song!'))
        self.assertIn('Do not say any song title', seen['system'])
        self.assertIn('radio host', seen['system'])
        self.assertIn('Never use these words', seen['system'])
        self.assertIn('artist', seen['system'])


class LocalModel(unittest.TestCase):
    def test_local_client_talks_to_ollama_and_returns_the_text(self):
        import ai
        from unittest import mock
        client = ai.Client('local', '', 'dolphin-llama3')
        with mock.patch.object(ai, 'post_json', return_value={'message': {'content': 'hi there'}}) as post:
            self.assertEqual(client.complete('sys', 'user', 50), 'hi there')
        url, _, body = post.call_args[0]
        self.assertTrue(url.endswith('/api/chat'))
        self.assertFalse(body['stream'])
        self.assertEqual(body['messages'][0]['role'], 'system')

    def test_empty_or_malformed_reply_is_an_error(self):
        import ai
        from unittest import mock
        client = ai.Client('local', '', 'dolphin-llama3')
        for data in ({'message': {'content': '  '}}, {}):
            with mock.patch.object(ai, 'post_json', return_value=data):
                with self.assertRaises(ai.AiError):
                    client.complete('s', 'u')

    def test_from_env_defaults_to_local_and_is_none_when_ollama_is_down(self):
        import ai, os
        from unittest import mock
        env = {k: v for k, v in os.environ.items() if k != 'MIDNIGHT_AI_PROVIDER'}
        with mock.patch.dict(os.environ, {**env, 'GEMINI_API_KEY': 'x'}, clear=True), \
                mock.patch('urllib.request.urlopen', side_effect=OSError('down')):
            self.assertIsNone(ai.Client.from_env())

    def test_local_needs_the_model_installed(self):
        import ai, io
        from unittest import mock
        reply = io.BytesIO(json.dumps({'models': [{'name': 'gemma2:9b'}]}).encode())
        with mock.patch('urllib.request.urlopen', return_value=reply):
            self.assertEqual(ai.Client.local().provider, 'local')
        with mock.patch('urllib.request.urlopen', return_value=io.BytesIO(b'{"models": []}')):
            self.assertIsNone(ai.Client.local())

    def test_cloud_only_when_explicitly_chosen(self):
        import ai, os
        from unittest import mock
        with mock.patch.dict(os.environ, {'MIDNIGHT_AI_PROVIDER': 'gemini', 'GEMINI_API_KEY': 'k'}):
            self.assertEqual(ai.Client.from_env().provider, 'gemini')

    def test_a_chosen_provider_never_uses_the_other_providers_key(self):
        import ai, os
        from unittest import mock
        with mock.patch.dict(os.environ, {'MIDNIGHT_AI_PROVIDER': 'anthropic', 'GEMINI_API_KEY': 'g', 'MIDNIGHT_DIR': '.'}, clear=True):
            self.assertIsNone(ai.Client.from_env())
        with mock.patch.dict(os.environ, {'MIDNIGHT_AI_PROVIDER': 'gemini', 'ANTHROPIC_API_KEY': 'a', 'MIDNIGHT_DIR': '.'}, clear=True):
            self.assertIsNone(ai.Client.from_env())
        with mock.patch.dict(os.environ, {'MIDNIGHT_AI_PROVIDER': 'nonsense', 'GEMINI_API_KEY': 'g', 'MIDNIGHT_DIR': '.'}, clear=True):
            self.assertIsNone(ai.Client.from_env())


class DjLineQuality(unittest.TestCase):
    def fake(self, replies):
        calls = iter(replies)

        class Fake:
            provider = 'local'

            def complete(self, system, user, max_tokens=0):
                return next(calls)
        return Fake()

    def test_retries_when_the_line_uses_banned_words_and_keeps_the_cleanest(self):
        client = self.fake(['What a perfect tune with great vibes.', 'That one stung a little.'])
        self.assertRegex(ai.dj_line(client, None, {'title': 'Euratcha', 'artist': 'CSR'}, 'calm', 'night'),
                         r'^(?:(?:Alright|Man|Yo), )?[Tt]hat one stung a little! (Coming up next|Playing next|Up next|Next up|Next on the radio|On deck), Euratcha, by CSR\.$')

    def test_gives_the_least_bad_line_after_three_tries_and_never_raises_on_errors(self):
        client = self.fake(['perfect vibe energy', 'perfect vibe', 'perfect'])
        self.assertTrue(ai.dj_line(client, None, {'title': 'E', 'artist': 'C'}, 'calm', 'night').startswith('perfect!'))

    def test_local_prompt_does_not_ask_for_facts(self):
        seen = []

        class Fake:
            provider = 'local'

            def complete(self, system, user, max_tokens=0):
                seen.append(system)
                return 'ok line'
        ai.dj_line(Fake(), None, {'title': 'E', 'artist': 'C'}, 'calm', 'night')
        self.assertNotIn('true detail', seen[0])


class AssembledLine(unittest.TestCase):
    CUE = r'(Coming up next|Playing next|Up next|Next up|Next on the radio|On deck)'

    def test_the_song_name_comes_from_the_tags_never_from_the_model(self):
        line = ai.assemble_dj_line('A quiet one.', '', {'title': 'Brand New Start', 'artist': 'Alter Bridge'})
        self.assertRegex(line, r'^A quiet one! ' + self.CUE + r', Brand New Start, by Alter Bridge\.$')

    def test_no_artist_means_title_only_and_the_closing_is_kept(self):
        line = ai.assemble_dj_line('A quiet one', 'Stay a while.', {'title': 'Brand New Start'})
        self.assertTrue(line.startswith('A quiet one! '))
        self.assertTrue(line.endswith('Brand New Start. Stay a while.'))
        self.assertNotIn(' by ', line)

    def test_a_tease_that_names_the_song_or_artist_is_retried(self):
        replies = iter(['Alter Bridge always hits at night.', 'The night is getting quieter.'])

        class Fake:
            def complete(self, system, user, max_tokens=0):
                return next(replies)
        line = ai.dj_line(Fake(), None, {'title': 'Brand New Start', 'artist': 'Alter Bridge'}, 'calm', 'night')
        self.assertTrue(line.startswith('The night is getting quieter!'))

    def test_a_tag_question_tease_loses_to_a_statement(self):
        replies = iter(['Begin again, dont you?', 'Some nights ask for a fresh start.'])

        class Fake:
            def complete(self, system, user, max_tokens=0):
                return next(replies)
        line = ai.dj_line(Fake(), None, {'title': 'Song', 'artist': 'Band'}, 'calm', 'night')
        self.assertIn('ome nights ask for a fresh start!', line)
        self.assertNotIn('dont you', line)


class NoClosingLine(unittest.TestCase):
    def test_only_the_opening_is_used_even_if_the_model_adds_more(self):
        class Fake:
            provider = 'local'

            def complete(self, system, user, max_tokens=0):
                return 'That one left the room a little warmer.\nAnd the road keeps calling us home.'
        line = ai.dj_line(Fake(), None, {'title': 'Euratcha', 'artist': 'CSR'}, 'calm', 'night')
        self.assertRegex(line, r'^(?:(?:Alright|Man|Yo), )?[Tt]hat one left the room a little warmer! (Coming up next|Playing next|Up next|Next up|Next on the radio|On deck), Euratcha, by CSR\.$')
        self.assertNotIn('road', line)


class RadioWording(unittest.TestCase):
    def test_spoken_forms(self):
        self.assertEqual(ai.radio_speak("We're going to slow down, kind of like rain. Going to be good for you all."),
                         "We're gonna slow down, kinda like rain. Gonna be good for y'all.")
        self.assertEqual(ai.radio_speak('A kindof word stays.'), 'A kindof word stays.')

    def test_easing_word_on_about_a_third_of_lines_and_never_twice(self):
        seeds = ['song %d' % i for i in range(300)]
        eased = [s for s in seeds if ai.ease_in('That one was warm.', s) != 'That one was warm.']
        self.assertTrue(80 <= len(eased) <= 120, len(eased))
        for s in eased:
            out = ai.ease_in('That one was warm.', s)
            self.assertRegex(out, r'^(Alright|Man|Yo), that one was warm\.$')
        self.assertEqual(ai.ease_in('', 'x'), '')

    def test_easing_word_keeps_i_and_names_capitalised(self):
        seed = next(s for s in ('a%d' % i for i in range(50)) if ai.ease_in('x y', s) != 'x y')
        self.assertTrue(ai.ease_in("I'm still humming that one.", seed).endswith("I'm still humming that one."))
        self.assertTrue(ai.ease_in('CSR always surprises me.', seed).endswith('CSR always surprises me.'))

    def test_prompt_asks_for_a_mid_thought_pause(self):
        seen = {}

        class Fake:
            def complete(self, system, user, max_tokens=0):
                seen['system'] = system
                return 'A quiet one... for the road.'
        ai.dj_line(Fake(), None, {'title': 'T', 'artist': 'A'}, 'calm', 'night')
        self.assertIn('mid-thought pause', seen['system'])
