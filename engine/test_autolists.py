import datetime
import json
import os
import tempfile
import unittest

import ai
import autolists
import taste
from store import Store

NOW = 1_000_000_000
DAY = 86400
TODAY = datetime.date(2026, 11, 20)


def seed(store):
    for i in range(12):
        store.upsert_track(f'calm{i}', title=f'Calm {i}', artist=f'Artist {i % 4}', genre='ambient', bpm=70, duration=200)
    for i in range(8):
        store.upsert_track(f'rock{i}', title=f'Rock {i}', artist=f'Band {i % 4}', genre='rock', bpm=150, duration=200)
    for i in range(3):
        store.upsert_track(f'jazz{i}', title=f'Jazz {i}', artist='Trio', genre='jazz', bpm=80, duration=200)
    for i in range(6):
        for _ in range(3):
            store.record_play(f'calm{i}', 195, 200, NOW - DAY)


class AutoLists(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.addCleanup(self.store.close)
        seed(self.store)

    def names(self, lists):
        return [p['name'] for p in lists]

    def test_mood_mixes_use_plain_spotify_names_and_need_enough_tracks(self):
        lists = autolists.build(self.store, TODAY, NOW)
        mood_lists = [p for p in lists if p['kind'] == 'mood']
        names = {p['name'] for p in mood_lists}
        self.assertIn('Calm Mix', names)
        self.assertIn('Energetic Mix', names)
        self.assertNotIn('Late Night Mix', names)
        self.assertNotIn('Romance Mix', names)
        for p in mood_lists:
            self.assertTrue(p['name'].endswith(' Mix'))
            self.assertEqual(p.get('subtitle', ''), '')
        self.assertEqual(len({p['name'].lower() for p in mood_lists}), len(mood_lists))

        for i in range(4):
            self.store.upsert_track(f'rom{i}', title=f'Rom {i}', artist=f'R{i}', genre='bossa nova', bpm=80, duration=200)
        names_4 = {p['name'] for p in autolists.build(self.store, TODAY, NOW) if p['kind'] == 'mood'}
        self.assertNotIn('Romance Mix', names_4)
        self.store.upsert_track('rom4', title='Rom 4', artist='R4', genre='bossa nova', bpm=80, duration=200)
        names_5 = {p['name'] for p in autolists.build(self.store, TODAY, NOW) if p['kind'] == 'mood'}
        self.assertIn('Romance Mix', names_5)

    def test_same_day_gives_same_lists(self):
        self.assertEqual(autolists.build(self.store, TODAY, NOW), autolists.build(self.store, TODAY, NOW))

    def test_different_day_reshuffles(self):
        later = autolists.build(self.store, TODAY + datetime.timedelta(days=1), NOW)
        self.assertNotEqual(autolists.build(self.store, TODAY, NOW), later)

    def test_on_repeat_ranks_recent_finished_plays_only(self):
        self.store.record_play('rock0', 3, 200, NOW)
        self.store.record_play('rock1', 200, 200, NOW - 90 * DAY)
        for _ in range(5):
            self.store.record_play('calm5', 200, 200, NOW)
        repeat = autolists.on_repeat(self.store.plays(), NOW, 30)
        self.assertEqual(repeat[:4], ['calm5', 'calm0', 'calm1', 'calm2'])
        self.assertNotIn('rock0', repeat)
        self.assertNotIn('rock1', repeat)

    def test_discover_only_has_unplayed_tracks_from_liked_taste(self):
        discover = {p['name']: p for p in autolists.build(self.store, TODAY, NOW)}['Discover']['tracks']
        self.assertTrue(discover)
        self.assertFalse({'calm0', 'calm1', 'calm2'} & set(discover))
        self.assertTrue(all(t.startswith('calm') for t in discover))

    def test_daily_mix_only_for_liked_genres(self):
        lists = {p['name']: p for p in autolists.build(self.store, TODAY, NOW)}
        self.assertIn('Daily Mix 1', lists)
        self.assertNotIn('Daily Mix 2', lists)

    def test_refresh_rebuilds_only_when_the_day_changes(self):
        first = autolists.refresh(self.store, TODAY, NOW)
        self.store.record_play('calm9', 200, 200, NOW)
        self.assertEqual(autolists.refresh(self.store, TODAY, NOW), first)
        tomorrow = autolists.refresh(self.store, TODAY + datetime.timedelta(days=1), NOW)
        self.assertEqual({p['day'] for p in tomorrow}, {'2026-11-21'})
        self.assertIn('calm9', {p['name']: p for p in tomorrow}['On Repeat']['tracks'])
        self.assertNotIn('calm9', {p['name']: p for p in tomorrow}['Discover']['tracks'])

    def test_daily_mixes_are_numbered_without_gaps_and_skip_small_genres(self):
        for i in range(3):
            self.store.record_play(f'jazz{i}', 200, 200, NOW)
            self.store.record_play(f'jazz{i}', 200, 200, NOW)
        for i in range(8):
            self.store.record_play(f'rock{i}', 200, 200, NOW)
        names = [p['name'] for p in autolists.build(self.store, TODAY, NOW) if p['kind'] == 'daily']
        self.assertEqual(names, ['Daily Mix 1', 'Daily Mix 2'])

    def test_a_song_is_in_one_daily_mix_only_even_across_genres_and_copies(self):
        s = Store()
        self.addCleanup(s.close)
        for genre in ('alpha', 'beta'):
            for i in range(45):
                s.upsert_track(f'{genre}{i}', title=f'{genre} {i}', artist=f'{genre} artist {i % 9}', genre=genre, bpm=100, duration=200)
        for i in range(40):   # in both genres, and each also exists as a second copy under another id
            for copy in ('a', 'b'):
                s.upsert_track(f'both{i}{copy}', title=f'Both {i}', artist=f'both artist {i % 9}', genre='alpha; beta', bpm=100, duration=200)
        for track in s.tracks():
            s.record_play(track['id'], 195, 200, NOW - DAY)
        daily = [p for p in autolists.build(s, TODAY, NOW) if p['kind'] == 'daily']
        self.assertGreaterEqual(len(daily), 2)
        by_id = {t['id']: t for t in s.tracks()}
        seen_ids, seen_songs = set(), set()
        for p in daily:
            for tid in p['tracks']:
                self.assertNotIn(tid, seen_ids)
                key = taste.song_key(by_id[tid])
                self.assertNotIn(key, seen_songs)
                seen_ids.add(tid)
                seen_songs.add(key)

    def test_no_song_is_in_two_mixes_of_any_kind(self):
        s = Store()
        self.addCleanup(s.close)
        for genre, bpm in (('ambient', 70), ('pop', 110), ('rock', 150)):
            for i in range(200):
                for copy in ('a', 'b'):
                    s.upsert_track(f'{genre}{i}{copy}', title=f'{genre} {i}', artist=f'{genre} artist {i % 16}', genre=genre, bpm=bpm, duration=200)
        for i in range(0, 60, 3):
            for genre in ('ambient', 'pop', 'rock'):
                for j in range(3):
                    s.record_play(f'{genre}{i}a', 195, 200, NOW - DAY - j * 500)
                    s.record_play(f'{genre}{i + 1}a', 195, 200, NOW - 60 * DAY - j * 500)
        lists = autolists.build(s, TODAY, NOW)
        self.assertEqual({p['kind'] for p in lists}, {'mood', 'daily', 'repeat', 'discover'})
        by_id = {t['id']: t for t in s.tracks()}
        seen = {}
        for p in lists:
            for tid in p['tracks']:
                key = taste.song_key(by_id[tid])
                self.assertNotIn(key, seen, f"{p['name']} and {seen.get(key)}")
                seen[key] = p['name']

    def test_refresh_never_touches_tracks_or_plays(self):
        before = (self.store.tracks(), self.store.plays())
        autolists.refresh(self.store, TODAY, NOW)
        self.assertEqual((self.store.tracks(), self.store.plays()), before)

    def test_every_list_is_marked_with_a_known_kind(self):
        kinds = {p['kind'] for p in autolists.refresh(self.store, TODAY, NOW)}
        self.assertEqual(kinds, {'mood', 'daily', 'repeat', 'discover'})

    def test_daily_mixes_use_learned_hourly_mood_profile(self):
        s = Store()
        self.addCleanup(s.close)
        morning = datetime.datetime(2026, 11, 20, 9, 0).timestamp()
        evening = datetime.datetime(2026, 11, 20, 21, 0).timestamp()
        for i in range(6):
            s.upsert_track(f'en{i}', title=f'En {i}', artist=f'A{i}', genre='rock', bpm=150, duration=200)
            s.upsert_track(f'cm{i}', title=f'Cm {i}', artist=f'B{i}', genre='ambient', bpm=70, duration=200)
            s.record_play(f'en{i}', 200, 200, morning - i * 10)
            s.record_play(f'cm{i}', 200, 200, evening - i * 10)
        for g in ('indie', 'synth'):
            for i in range(6):
                s.upsert_track(f'{g}{i}', title=f'{g} {i}', artist=f'{g}A{i}', genre=g, bpm=110, duration=200)
                s.record_play(f'{g}{i}', 200, 200, NOW - 10 * DAY)
        morning_daily = [p for p in autolists.build(s, TODAY, morning, hour=9) if p['kind'] == 'daily']
        evening_daily = [p for p in autolists.build(s, TODAY, evening, hour=21) if p['kind'] == 'daily']
        self.assertTrue(any(tid.startswith('en') for tid in morning_daily[0]['tracks']))
        self.assertTrue(any(tid.startswith('cm') for tid in evening_daily[0]['tracks']))

    def test_daily_mix_reserves_exploration_and_enforces_diversity(self):
        s = Store()
        self.addCleanup(s.close)
        for i in range(40):
            artist = 'BigArtist' if i < 14 else f'Art{i % 14}'
            s.upsert_track(f'p{i}', title=f'P {i}', artist=artist, genre='ambient', bpm=70 + (i % 6) * 5, duration=200)
            for j in range(3):
                s.record_play(f'p{i}', 200, 200, NOW - j * 10)
        for i in range(32):
            s.upsert_track(f'u{i}', title=f'U {i}', artist=f'Art{i % 14}', genre='ambient', bpm=72 + (i % 5) * 4, duration=200)
        daily = [p for p in autolists.build(s, TODAY, NOW) if p['kind'] == 'daily'][0]['tracks']
        self.assertGreaterEqual(len(daily), 30)
        self.assertLessEqual(len(daily), 50)
        self.assertGreaterEqual(sum(1 for i in daily if i.startswith('u')), round(len(daily) * taste.DAILY_EXPLORE_RATIO) - 1)
        by_id = {t['id']: t for t in s.tracks()}
        artists = [(by_id[i].get('artist') or '').lower() for i in daily]
        self.assertLessEqual(artists.count('bigartist'), int(len(daily) * taste.ARTIST_CAP_RATIO))
        for start in range(len(artists)):
            window = [a for a in artists[start:start + taste.ARTIST_WINDOW] if a]
            self.assertEqual(len(window), len(set(window)))

    def test_mood_mixes_are_ordered_by_current_hour_fit(self):
        s = Store()
        self.addCleanup(s.close)
        for i in range(6):
            s.upsert_track(f'ln{i}', title=f'Night {i}', artist=f'N{i}', genre='synthwave', bpm=85, duration=200)
            s.upsert_track(f'wk{i}', title=f'Work {i}', artist=f'W{i}', genre='edm', bpm=140, duration=200)
            s.upsert_track(f'fg{i}', title=f'Good {i}', artist=f'G{i}', genre='funk', bpm=118, duration=200)

        night_order = [p['name'] for p in autolists.refresh(s, TODAY, NOW, hour=23) if p['kind'] == 'mood']
        afternoon_order = [p['name'] for p in autolists.refresh(s, TODAY, NOW, hour=14) if p['kind'] == 'mood']
        self.assertLess(night_order.index('Late Night Mix'), night_order.index('Workout Mix'))
        self.assertLess(afternoon_order.index('Workout Mix'), afternoon_order.index('Late Night Mix'))
        self.assertLess(afternoon_order.index('Feel Good Mix'), afternoon_order.index('Late Night Mix'))

        morning = datetime.datetime(2026, 11, 20, 9, 0).timestamp()
        s2 = Store()
        self.addCleanup(s2.close)
        for i in range(6):
            s2.upsert_track(f'ln{i}', title=f'Night {i}', artist=f'N{i}', genre='synthwave', bpm=85, duration=200)
            s2.upsert_track(f'wk{i}', title=f'Work {i}', artist=f'W{i}', genre='edm', bpm=140, duration=200)
            s2.record_play(f'wk{i}', 200, 200, morning - i * 10)
        learned_morning = [p['name'] for p in autolists.refresh(s2, TODAY, morning, hour=9) if p['kind'] == 'mood']
        self.assertLess(learned_morning.index('Workout Mix'), learned_morning.index('Late Night Mix'))

    def test_no_model_naming_or_mix_names_file_written_and_stale_cache_replaced(self):
        self.assertFalse(hasattr(ai, 'name_mixes'))
        self.assertFalse(hasattr(ai, 'FALLBACK_NAMES'))
        with tempfile.TemporaryDirectory() as folder:
            with open(os.path.join(folder, 'mix_names.json'), 'w', encoding='utf-8') as f:
                json.dump({'day': TODAY.isoformat(), 'names': {'calm': 'Quiet Porch Coffee'}}, f)
            self.store.replace_auto_playlists(TODAY.isoformat(), [
                {'name': 'Quiet Porch Coffee', 'kind': 'mood', 'tracks': ['calm0'], 'subtitle': 'Calm'},
            ])
            lists = autolists.refresh(self.store, TODAY, NOW, data_dir=folder)
            mood_names = {p['name'] for p in lists if p['kind'] == 'mood'}
            self.assertIn('Calm Mix', mood_names)
            self.assertNotIn('Quiet Porch Coffee', mood_names)
            self.assertEqual(autolists.build(self.store, TODAY, NOW), autolists.build(self.store, TODAY, NOW))

    def test_mood_mix_size_artist_cap_favorites_and_cohesion(self):
        s = Store()
        self.addCleanup(s.close)
        # 75 Late Night tracks across 20 artists: 28 liked/often-played, 25 unplayed discoveries, plus one artist with 10 tracks
        for i in range(10):
            s.upsert_track(f'heavy{i}', title=f'Heavy {i}', artist='CityStar', genre='city pop', bpm=92 + (i % 5) * 3,
                           duration=200, rating=5)
            s.record_play(f'heavy{i}', 200, 200, NOW - DAY)
        for i in range(20):
            s.upsert_track(f'fav{i}', title=f'Fav {i}', artist=f'FavArt{i % 8}', genre='city pop' if i % 2 == 0 else 'r&b',
                           bpm=78 + (i % 6) * 4, duration=200)
            s.record_play(f'fav{i}', 200, 200, NOW - DAY - i * 60)
            s.record_play(f'fav{i}', 200, 200, NOW - 2 * DAY - i * 60)
        for i in range(30):
            s.upsert_track(f'disc{i}', title=f'Disc {i}', artist=f'DiscArt{i % 10}', genre='city pop' if i < 20 else 'jazz',
                           bpm=80 + (i % 6) * 4, duration=200)
        # Fast out-of-range track tagged city pop must stay out of Late Night Mix (60..110 BPM)
        s.upsert_track('toofast', title='Too Fast', artist='Speedy', genre='city pop', bpm=145, duration=200, rating=5)

        lists = {p['name']: p for p in autolists.build(s, TODAY, NOW, hour=22)}
        mix = lists['Late Night Mix']['tracks']
        self.assertGreaterEqual(len(mix), 30)
        self.assertLessEqual(len(mix), 50)
        self.assertNotIn('toofast', mix)

        by_id = {t['id']: t for t in s.tracks()}
        artists = [by_id[tid]['artist'] for tid in mix]
        for art in set(artists):
            self.assertLessEqual(artists.count(art), 3, f'{art} exceeded 3-song mood cap')
        fav_count = sum(1 for tid in mix if tid.startswith(('heavy', 'fav')))
        disc_count = sum(1 for tid in mix if tid.startswith('disc'))
        self.assertGreaterEqual(fav_count, round(len(mix) * 0.4))
        self.assertGreaterEqual(disc_count, 5)
        bpms = [by_id[tid]['bpm'] for tid in mix]
        self.assertTrue(all(60 <= b <= 110 for b in bpms))
        mean_jump = sum(abs(bpms[k + 1] - bpms[k]) for k in range(len(bpms) - 1)) / (len(bpms) - 1)
        self.assertLess(mean_jump, 15.0)

    def test_six_daily_mixes_co_listening_clusters_subtitles_and_smooth_order(self):
        s = Store()
        self.addCleanup(s.close)
        genres = ('city pop', 'indie rock', 'jazz', 'synthwave', 'folk', 'funk')
        base_bpms = (98, 128, 82, 108, 88, 116)
        for c, (genre, base_bpm) in enumerate(zip(genres, base_bpms)):
            # 4 related artists per cluster, 11 tracks each = 44 tracks per cluster
            session_ts = NOW - (c + 1) * 4 * DAY
            for a in range(4):
                artist = f'Cluster{c}Art{a}'
                for k in range(11):
                    tid = f'c{c}_a{a}_k{k}'
                    s.upsert_track(tid, title=f'T {c} {a} {k}', artist=artist, genre=genre,
                                   bpm=base_bpm + (k % 5) * 3, duration=200)
                # Co-listen the 4 artists in the same session, descending weight across clusters
                for r in range(7 - c):
                    s.record_play(f'c{c}_a{a}_k{r % 5}', 195, 200, session_ts + a * 210 + r * 1000)

        lists = autolists.build(s, TODAY, NOW, hour=18)
        daily = [p for p in lists if p['kind'] == 'daily']
        self.assertEqual([p['name'] for p in daily], [f'Daily Mix {i}' for i in range(1, 7)])
        by_id = {t['id']: t for t in s.tracks()}
        for idx, p in enumerate(daily):
            tracks = p['tracks']
            self.assertGreaterEqual(len(tracks), 30)
            self.assertLessEqual(len(tracks), 50)
            self.assertRegex(p['subtitle'], r'^[^,]+, [^,]+, [^,]+ and more$')
            shown_artists = [part.strip() for part in p['subtitle'][:-9].split(',')]
            mix_artists = {by_id[tid]['artist'] for tid in tracks}
            self.assertEqual(len(shown_artists), 3)
            self.assertTrue(all(a in mix_artists for a in shown_artists))
            # Cluster purity: artists in a Daily Mix belong to one co-listened cluster
            clusters = {by_id[tid]['artist'].split('Art')[0] for tid in tracks}
            self.assertEqual(len(clusters), 1)
            bpms = [by_id[tid]['bpm'] for tid in tracks]
            mean_jump = sum(abs(bpms[k + 1] - bpms[k]) for k in range(len(bpms) - 1)) / (len(bpms) - 1)
            self.assertLess(mean_jump, 10.0)

    def test_repeat_rewind_and_exclusions_across_repeat_lists(self):
        # Without >30d plays, Repeat Rewind is omitted
        names_before = {p['name'] for p in autolists.build(self.store, TODAY, NOW)}
        self.assertIn('On Repeat', names_before)
        self.assertNotIn('Repeat Rewind', names_before)

        # Add older favorites (>30 days ago) across multiple artists, plus a game rip and vocal stem
        for i in range(8):
            tid = f'old{i}'
            self.store.upsert_track(tid, title=f'Old {i}', artist=f'OldArt{i % 4}', genre='rock', bpm=130, duration=200)
            for j in range(3):
                self.store.record_play(tid, 195, 200, NOW - (60 + j) * DAY)
        rip_id = 'C:\\Music\\Ocarina of Time (game rip)\\Boss.flac'
        stem_id = 'C:\\Music\\Song_model_bs_roformer_(Vocals).wav'
        self.store.upsert_track(rip_id, title='Boss', artist='Koji', genre='Bosses', bpm=140, duration=200)
        self.store.upsert_track(stem_id, title='Song (Vocals)', artist='Artist 0', genre='ambient', bpm=70, duration=200)
        for j in range(6):
            self.store.record_play(rip_id, 195, 200, NOW - DAY)
            self.store.record_play(rip_id, 195, 200, NOW - 60 * DAY)
            self.store.record_play(stem_id, 195, 200, NOW - DAY)
            self.store.record_play(stem_id, 195, 200, NOW - 60 * DAY)

        lists = {p['name']: p for p in autolists.build(self.store, TODAY, NOW)}
        self.assertIn('Repeat Rewind', lists)
        self.assertEqual(lists['Repeat Rewind']['kind'], 'repeat')
        rewind = lists['Repeat Rewind']['tracks']
        repeat = lists['On Repeat']['tracks']
        self.assertEqual(set(rewind), {f'old{i}' for i in range(8)})
        self.assertFalse(set(rewind) & set(repeat))
        self.assertNotIn(rip_id, repeat)
        self.assertNotIn(stem_id, repeat)
        self.assertNotIn(rip_id, rewind)
        self.assertNotIn(stem_id, rewind)

    def test_discover_favours_never_and_rarely_played_top_genre_tracks(self):
        s = Store()
        self.addCleanup(s.close)
        # Top genre: 'city pop' played heavily; minor genre: 'polka' played once
        for i in range(6):
            s.upsert_track(f'cp_fav{i}', title=f'CP Fav {i}', artist=f'CPArt{i}', genre='city pop', bpm=105, duration=200)
            for j in range(4):
                s.record_play(f'cp_fav{i}', 200, 200, NOW - DAY - j * 60)
        # 18 unplayed city pop tracks + 20 rarely-played (>30d, 1 play) city pop tracks + 10 unplayed polka tracks
        for i in range(18):
            s.upsert_track(f'cp_new{i}', title=f'CP New {i}', artist=f'NewArt{i % 9}', genre='city pop', bpm=105, duration=200)
        for i in range(20):
            s.upsert_track(f'cp_rare{i}', title=f'CP Rare {i}', artist=f'RareArt{i % 10}', genre='city pop', bpm=105, duration=200)
            s.record_play(f'cp_rare{i}', 200, 200, NOW - 45 * DAY)
        for i in range(10):
            s.upsert_track(f'polka{i}', title=f'Polka {i}', artist=f'PolkaArt{i}', genre='polka', bpm=120, duration=200)

        lists = {p['name']: p for p in autolists.build(s, TODAY, NOW)}
        discover = lists['Discover']['tracks']
        self.assertGreaterEqual(len(discover), 30)
        self.assertLessEqual(len(discover), 50)
        self.assertFalse(any(tid.startswith('cp_fav') for tid in discover))
        self.assertFalse(any(tid.startswith('polka') for tid in discover))
        self.assertTrue(all(tid.startswith(('cp_new', 'cp_rare')) for tid in discover))
        # All 18 never-played tracks should appear before dipping into rarely-played ones
        self.assertEqual(sum(1 for tid in discover if tid.startswith('cp_new')), 18)

    def test_every_autolist_keeps_only_one_copy_per_song(self):
        s = Store()
        self.addCleanup(s.close)
        # 5 co-listened city pop artists, each with songs and duplicates across formats/versions
        for a in range(5):
            artist = f'Art{a}'
            for k in range(5):
                tid_mp3 = f'C:\\Music\\a{a}_k{k}.mp3'
                tid_flac = f'C:\\Music\\a{a}_k{k}_remaster.flac'
                s.upsert_track(tid_mp3, title=f'Song {a} {k}', artist=artist, genre='city pop', bpm=105, duration=200)
                s.upsert_track(tid_flac, title=f'Song {a} {k} (Remaster)', artist=f'{artist} feat. Guest', genre='city pop', bpm=105, duration=200)
                if k == 0:
                    # Liked mp3 should beat unliked flac even if flac has more plays
                    s.upsert_track(tid_mp3, rating=5)
                    for j in range(3):
                        s.record_play(tid_flac, 200, 200, NOW - DAY - j * 30)
                elif k == 1:
                    # More-played mp3 should beat less-played flac in On Repeat
                    for j in range(4):
                        s.record_play(tid_mp3, 200, 200, NOW - DAY - j * 30)
                    s.record_play(tid_flac, 200, 200, NOW - DAY)
                elif k == 2:
                    # Older-only plays (>30d) for Repeat Rewind: more-played mp3 beats less-played flac
                    for j in range(4):
                        s.record_play(tid_mp3, 200, 200, NOW - (50 + j) * DAY)
                    for j in range(2):
                        s.record_play(tid_flac, 200, 200, NOW - (55 + j) * DAY)
                # k == 3, 4 remain unplayed for Discover (FLAC should beat MP3)
            # Co-listen artists in one session (using k == 0 liked mp3)
            s.record_play(f'C:\\Music\\a{a}_k0.mp3', 200, 200, NOW - 2 * DAY + a * 220)

        lists = autolists.build(s, TODAY, NOW, hour=22)
        by_id = {t['id']: t for t in s.tracks()}
        by_name = {p['name']: p for p in lists}
        for kind in ('mood', 'daily', 'repeat', 'discover'):
            self.assertTrue(any(p['kind'] == kind for p in lists), kind)
        self.assertIn('Repeat Rewind', by_name)
        for p in lists:
            keys = [taste.song_key(by_id[tid]) for tid in p['tracks']]
            self.assertEqual(len(keys), len(set(keys)), f"Duplicate song in {p['name']}: {p['tracks']}")

        discover = by_name['Discover']['tracks']
        self.assertIn('C:\\Music\\a0_k3_remaster.flac', discover)
        self.assertNotIn('C:\\Music\\a0_k3.mp3', discover)

        on_repeat = by_name['On Repeat']['tracks']
        self.assertIn('C:\\Music\\a0_k0.mp3', on_repeat)
        self.assertNotIn('C:\\Music\\a0_k0_remaster.flac', on_repeat)
        self.assertIn('C:\\Music\\a0_k1.mp3', on_repeat)
        self.assertNotIn('C:\\Music\\a0_k1_remaster.flac', on_repeat)

        rewind = by_name['Repeat Rewind']['tracks']
        self.assertIn('C:\\Music\\a0_k2.mp3', rewind)
        self.assertNotIn('C:\\Music\\a0_k2_remaster.flac', rewind)

    def test_disliked_artist_removes_bracketed_name_variant_from_daily_mix(self):
        s = Store()
        self.addCleanup(s.close)
        liked = ('Anri', 'Tatsuro Yamashita', 'Mariya Takeuchi', 'Toshiki Kadomatsu')
        for idx, artist in enumerate(liked):
            for k in range(4):
                tid = f'ok_{idx}_{k}'
                s.upsert_track(tid, title=f'Ok {idx} {k}', artist=artist, genre='city pop', bpm=100, duration=200)
            s.record_play(f'ok_{idx}_0', 195, 200, NOW - DAY + idx * 210)
            s.record_play(f'ok_{idx}_1', 195, 200, NOW - DAY + idx * 210 + 100)
        for k in range(3):
            tid = f'bad_plain_{k}'
            s.upsert_track(tid, title=f'Bad Plain {k}', artist='Kingo Hamada', genre='city pop', bpm=100, duration=200)
            s.record_play(tid, 3, 200, NOW - 2 * DAY - k * 7200)
        for k in range(4):
            tid = f'bad_note_{k}'
            s.upsert_track(tid, title=f'Bad Note {k}', artist='Kingo Hamada (濱田金吾)', genre='city pop', bpm=100, duration=200)

        daily = [p for p in autolists.build(s, TODAY, NOW, hour=22) if p['kind'] == 'daily']
        self.assertTrue(daily)
        picked = {tid for p in daily for tid in p['tracks']}
        self.assertFalse(any(tid.startswith('bad_note_') for tid in picked))
        self.assertFalse(any(tid.startswith('bad_plain_') for tid in picked))


if __name__ == '__main__':
    unittest.main()
