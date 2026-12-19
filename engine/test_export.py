import datetime
import json
import os
import tempfile
import time
import unittest
from unittest import mock

import ai
import export
import ingest
import library
import taste
from store import Store

ROWS = [
    ('C:\\Music\\a.flac', 'Slow\tRain', 'Mira Vale', 'ambient', 70, 200, 190),
    ('C:\\Music\\b.flac', 'Soft Light', 'Mira Vale', 'ambient', 72, 200, 195),
    ('C:\\Music\\c.flac', 'Still Water', 'Kestrel', 'ambient', 65, 200, 200),
    ('C:\\Music\\d.flac', 'Open Roads', 'Kestrel', 'acoustic', 90, 200, 180),
    ('C:\\Music\\e.flac', 'Calm Five', 'Trio', 'jazz', 80, 200, 190),
]

def setUpModule():
    # Never reach the real line-writing model from tests: it would load several GB onto the graphics card
    import ai
    from unittest import mock
    patcher = mock.patch.object(ai.Client, 'local', classmethod(lambda cls: None))
    patcher.start()
    unittest.addModuleCleanup(patcher.stop)


def scan_and_export(folder):
    """What sync.py does: new plays go into the database, then home.tsv is written."""
    store = Store(os.path.join(folder, 'taste.db'))
    ingest.ingest(store, os.path.join(folder, 'plays.jsonl'))
    store.close()
    export.export_all(folder)


class Export(unittest.TestCase):
    def setUp(self):
        on_disk = mock.patch.object(taste, 'on_disk', return_value=True)
        on_disk.start()
        self.addCleanup(on_disk.stop)
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        # Plays at a fixed hour: the hour a song was played teaches its moods for that hour of the day
        played = int(datetime.datetime.combine(datetime.date.today() - datetime.timedelta(days=1), datetime.time(9)).timestamp())
        with open(os.path.join(self.dir.name, 'plays.jsonl'), 'w', encoding='utf-8') as f:
            for n, (path, title, artist, genre, bpm, duration, listened) in enumerate(ROWS):
                f.write(json.dumps({'at': played + n, 'path': path, 'title': title, 'artist': artist, 'album': '',
                                    'genre': genre, 'bpm': bpm, 'duration': duration, 'listened': listened}) + '\n')

    def parse(self):
        with open(os.path.join(self.dir.name, 'home.tsv'), encoding='utf-8') as f:
            text = f.read()
        lists = []
        for line in text.splitlines():
            fields = line.split('\t')
            if fields[0] == 'P':
                lists.append({'name': fields[1], 'kind': fields[2], 'subtitle': fields[3] if len(fields) > 3 else '', 'tracks': []})
            else:
                lists[-1]['tracks'].append(fields[1:])
        return lists

    def test_writes_every_kind_of_list_in_order(self):
        scan_and_export(self.dir.name)
        lists = self.parse()
        kinds = [p['kind'] for p in lists]
        self.assertEqual(kinds[:3], ['dj', 'frequent', 'mood'])
        self.assertEqual(lists[0]['name'], 'DJ')
        self.assertEqual(len(lists[0]['tracks']), len(ROWS))
        self.assertEqual(lists[1]['name'], 'Played lately')
        self.assertIn('repeat', kinds)
        self.assertIn('recent', kinds)
        self.assertEqual(len(taste.MOODS), 13)
        self.assertEqual(kinds[-len(taste.MOODS):], ['browse'] * len(taste.MOODS))
        self.assertLess(kinds.index('recent'), kinds.index('browse'))
        mood_lists = [p for p in lists if p['kind'] == 'mood']
        self.assertTrue(mood_lists)
        expected_mood_names = {m.replace('_', ' ').title() + ' Mix' for m in taste.MOODS}
        for p in mood_lists:
            self.assertIn(p['name'], expected_mood_names)
            self.assertEqual(p['subtitle'], '')
        library = [p for p in lists if p['kind'] == 'library'][0]
        self.assertEqual(library['name'], 'Your songs')
        self.assertEqual(len(library['tracks']), len(ROWS))

    def test_export_hour_ordering_and_stable_names(self):
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        self.addCleanup(store.close)
        for i in range(6):
            store.upsert_track(f'C:\\Music\\ln_{i}.flac', title=f'Night {i}', artist=f'NA{i}', genre='synthwave', bpm=85, duration=200)
            store.upsert_track(f'C:\\Music\\wk_{i}.flac', title=f'Work {i}', artist=f'WA{i}', genre='edm', bpm=140, duration=200)
        today = datetime.date(2026, 11, 20)
        plays = os.path.join(self.dir.name, 'plays.jsonl')
        out = os.path.join(self.dir.name, 'home.tsv')
        export.write_home(store, plays, out, today=today, hour=14)
        first_names = [p['name'] for p in self.parse() if p['kind'] == 'mood']
        self.assertLess(first_names.index('Workout Mix'), first_names.index('Late Night Mix'))

        export.write_home(store, plays, out, today=today, hour=23)
        night_names = [p['name'] for p in self.parse() if p['kind'] == 'mood']
        self.assertLess(night_names.index('Late Night Mix'), night_names.index('Workout Mix'))
        self.assertEqual(set(night_names), set(first_names))

    def test_your_songs_shows_one_copy_of_a_double(self):
        with tempfile.TemporaryDirectory() as folder:
            store = Store()
            self.addCleanup(store.close)
            names = {'a.mp3': ('Chase', 'Batta', 145), 'b.flac': ('CHASE', 'batta;Other', 146),
                     'inst.flac': ('Chase (Instrumental)', 'Batta', 145), 'long.flac': ('Chase', 'Batta', 203),
                     'x.flac': ('Chase', '', 145), 'liked.mp3': ('Futures', 'Prep', 223), 'other.flac': ('Futures', 'Prep', 223)}
            for name, (title, artist, duration) in names.items():
                path = os.path.join(folder, name)
                open(path, 'w').close()
                store.upsert_track(path, title=title, artist=artist, duration=duration)
            with open(os.path.join(folder, 'likes.txt'), 'w', encoding='utf-8') as f:
                print(os.path.join(folder, 'liked.mp3'), file=f)
            lists = export.home_lists(store, os.path.join(folder, 'plays.jsonl'))
            shown = [p for p in lists if p['kind'] == 'library'][0]['tracks']
            self.assertEqual(sorted(os.path.basename(t['id']) for t in shown),
                             ['b.flac', 'inst.flac', 'liked.mp3', 'long.flac', 'x.flac'])

    def test_dj_list_respects_roots_and_is_omitted_when_empty(self):
        with tempfile.TemporaryDirectory() as empty_dir:
            s = Store(os.path.join(empty_dir, 'taste.db'))
            s.close()
            scan_and_export(empty_dir)
            with open(os.path.join(empty_dir, 'home.tsv'), encoding='utf-8') as f:
                text = f.read()
            self.assertNotIn('\tdj\n', text)

        music = os.path.join(self.dir.name, 'only_mine')
        os.makedirs(music)
        inside, outside = os.path.join(music, 'in.flac'), os.path.join(self.dir.name, 'elsewhere', 'out.flac')
        with open(os.path.join(self.dir.name, library.ROOTS_FILE), 'w', encoding='utf-8') as f:
            f.write(music + '\n')
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        store.upsert_track(inside, title='Inside')
        store.upsert_track(outside, title='Outside')
        store.close()
        scan_and_export(self.dir.name)
        dj_list = [p for p in self.parse() if p['kind'] == 'dj'][0]
        self.assertEqual([t[1] for t in dj_list['tracks']], ['Inside'])

        with open(os.path.join(self.dir.name, library.ROOTS_FILE), 'w', encoding='utf-8') as f:
            f.write('# every folder removed')
        scan_and_export(self.dir.name)   # the set kept from before goes too
        self.assertNotIn('dj', [p['kind'] for p in self.parse()])

    def test_a_sync_keeps_the_dj_set_the_opening_was_recorded_for(self):
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        for i in range(12):
            store.upsert_track(f'C:\\Music\\s{i}.flac', title=f'Song {i}', artist=f'A{i}', genre='pop', bpm=100, duration=200)
        store.close()
        scan_and_export(self.dir.name)
        first = export.current_dj_set(os.path.join(self.dir.name, 'home.tsv'))
        self.assertTrue(first)
        chosen = list(reversed(first))                       # as if the DJ had picked its next set
        home = os.path.join(self.dir.name, 'home.tsv')
        with open(home, encoding='utf-8') as f:
            text = f.read()
        for old, new in zip(first, chosen):
            text = text.replace(f'T\t{old}\t', f'T\tTMP{new}\t', 1)
        with open(home, 'w', encoding='utf-8') as f:
            f.write(text.replace('T\tTMP', 'T\t'))
        scan_and_export(self.dir.name)                     # Midnight starts and the engine syncs
        self.assertEqual(export.current_dj_set(home), chosen)

    def test_your_songs_only_holds_songs_inside_the_music_folders(self):
        music = os.path.join(self.dir.name, 'muisc')
        os.makedirs(music)
        inside, outside = os.path.join(music, 'in.flac'), os.path.join(self.dir.name, 'muisc2', 'out.flac')
        with open(os.path.join(self.dir.name, library.ROOTS_FILE), 'w', encoding='utf-8') as f:
            f.write(music + '\n')
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        store.upsert_track(inside, title='Inside')
        store.upsert_track(outside, title='Outside')
        store.close()
        scan_and_export(self.dir.name)
        mine = [p for p in self.parse() if p['kind'] == 'library'][0]
        self.assertEqual([t[1] for t in mine['tracks']], ['Inside'])

    def test_deleted_songs_leave_your_songs(self):
        with mock.patch.object(taste, 'on_disk', side_effect=lambda path: 'gone' not in path):
            self.assertTrue(export.on_disk('song.flac'))
            self.assertFalse(export.on_disk('gone.flac'))

    def test_songs_that_were_never_played_are_in_your_songs(self):
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        store.upsert_track('C:\\Music\\unplayed.flac', title='Never Played', artist='Zed')
        store.close()
        scan_and_export(self.dir.name)
        library = [p for p in self.parse() if p['kind'] == 'library'][0]
        self.assertIn('Never Played', [t[1] for t in library['tracks']])

    def test_track_lines_have_eight_fields_and_clean_text(self):
        scan_and_export(self.dir.name)
        recent = [p for p in self.parse() if p['kind'] == 'recent'][0]
        self.assertTrue(all(len(t) == 8 for t in recent['tracks']))
        titles = [t[1] for t in recent['tracks']]
        self.assertIn('Slow Rain', titles)
        self.assertEqual(recent['tracks'][0][0], 'C:\\Music\\e.flac')

    def test_track_lines_include_album_at_column_eight(self):
        rows = list(export.lines([{
            'name': 'Recent',
            'kind': 'recent',
            'tracks': [{'id': 'C:\\Music\\a.flac', 'title': 'Song', 'artist': 'Artist', 'album': 'My\tAlbum',
                        'genre': 'jazz', 'bpm': 90, 'duration': 210, 'art': 'cover.jpg'}],
        }]))
        fields = rows[1].split('\t')
        self.assertEqual(len(fields), 9)
        self.assertEqual(fields[8], 'My Album')

    def test_write_home_keeps_dj_set_written_while_building_lists(self):
        import dj
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        self.addCleanup(store.close)
        for i in range(12):
            store.upsert_track(f'C:\\Music\\s{i}.flac', title=f'Song {i}', artist=f'A{i}', genre='pop', bpm=100, duration=200)
        plays = os.path.join(self.dir.name, 'plays.jsonl')
        home_path = os.path.join(self.dir.name, 'home.tsv')
        export.write_home(store, plays, home_path, today=datetime.date(2026, 11, 20), hour=14)
        first = export.current_dj_set(home_path)
        self.assertTrue(first)

        newer = []
        orig_home = export.home

        def race_home(*args, **kwargs):
            if not newer:
                newer.extend(dj.fresh_set(store, self.dir.name, now=1_000_000_000, hour=21))
            return orig_home(*args, **kwargs)

        with mock.patch.object(export, 'home', side_effect=race_home):
            export.write_home(store, plays, home_path, today=datetime.date(2026, 11, 20), hour=14)
        self.assertTrue(newer)
        self.assertNotEqual(newer, first)
        self.assertEqual(export.current_dj_set(home_path), newer)

    def test_write_home_uses_unique_temp_file_and_lf_endings(self):
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        self.addCleanup(store.close)
        store.upsert_track('C:\\Music\\a.flac', title='Slow Rain', artist='Mira Vale', genre='ambient', bpm=70, duration=200)
        plays = os.path.join(self.dir.name, 'plays.jsonl')
        home_path = os.path.join(self.dir.name, 'home.tsv')
        with open(home_path + '.tmp', 'w', encoding='utf-8') as held:
            held.write('other run')
            export.write_home(store, plays, home_path, today=datetime.date(2026, 11, 20), hour=14)
        with open(home_path, 'rb') as f:
            raw = f.read()
        self.assertIn(b'C:\\Music\\a.flac', raw)
        self.assertNotIn(b'\r\n', raw)

    def test_no_half_written_file_is_left_behind(self):
        scan_and_export(self.dir.name)
        self.assertEqual(sorted(os.listdir(self.dir.name)), ['artist_merge.tsv', 'home.tsv', 'plays.jsonl', 'taste.db'])

    def test_export_writes_and_clears_artist_merges(self):
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        self.addCleanup(store.close)
        for i, artist in enumerate(('Mira Vale', 'Mira Vale (\u30df\u30e9)', '\u30df\u30e9', 'Other Band',
                                    'Kestrel', 'Kestrel', '\u30b1\u30b9\u30c8\u30ec\u30eb', '\u30b1\u30b9\u30c8\u30ec\u30eb')):
            store.upsert_track(f'C:\\Music\\merge{i}.flac', title=f'Song {i}', artist=artist,
                               album='One Album' if i >= 4 else '', duration=200)
        aliases = os.path.join(self.dir.name, 'artist_aliases.tsv')
        merges = os.path.join(self.dir.name, 'artist_merge.tsv')
        with open(aliases, 'w', encoding='utf-8') as f:
            f.write('Mira Vale\t\u30df\u30e9\tUnlisted Name\n')
        plays = os.path.join(self.dir.name, 'plays.jsonl')
        home_path = os.path.join(self.dir.name, 'home.tsv')
        export.write_home(store, plays, home_path, roots=['C:\\Music'])
        with open(merges, 'rb') as f:
            self.assertEqual(f.read(), '\u30b1\u30b9\u30c8\u30ec\u30eb\tkestrel\n\u30df\u30e9\tmira vale\n'.encode('utf-8'))

        with open(aliases, 'w', encoding='utf-8'):
            pass
        for i in range(4, 8):
            store.upsert_track(f'C:\\Music\\merge{i}.flac', album='')
        export.write_home(store, plays, home_path, roots=['C:\\Music'])
        with open(merges, 'rb') as f:
            self.assertEqual(f.read(), b'')

    def test_unicode_titles_survive(self):
        with open(os.path.join(self.dir.name, 'plays.jsonl'), 'a', encoding='utf-8') as f:
            f.write(json.dumps({'at': 2_000_000_000, 'path': 'C:\\Music\\jp.flac', 'title': '菊池ひみこ', 'artist': '東北新幹線',
                                'genre': '', 'bpm': 0, 'duration': 100, 'listened': 90}, ensure_ascii=False).replace('2000000000', str(int(time.time()))) + '\n')
        scan_and_export(self.dir.name)
        recent = [p for p in self.parse() if p['kind'] == 'recent'][0]
        self.assertEqual(recent['tracks'][0][1:3], ['菊池ひみこ', '東北新幹線'])

    def test_exported_lists_keep_one_copy_per_song_except_your_songs(self):
        store = Store(os.path.join(self.dir.name, 'taste.db'))
        store.upsert_track('C:\\Music\\dw_a.mp3', title='Die With a Smile', artist='Lady Gaga & Bruno Mars', genre='pop', bpm=105, duration=200)
        store.upsert_track('C:\\Music\\dw_b.flac', title='Die With A Smile (Single Version)', artist='Lady Gaga', genre='pop', bpm=105, duration=200)
        store.close()
        with open(os.path.join(self.dir.name, 'plays.jsonl'), 'w', encoding='utf-8') as f:
            now = int(time.time())
            f.write(json.dumps({'at': now - 10, 'path': 'C:\\Music\\dw_a.mp3', 'title': 'Die With a Smile',
                                'artist': 'Lady Gaga & Bruno Mars', 'album': '', 'genre': 'pop', 'bpm': 105, 'duration': 200, 'listened': 190}) + '\n')
            f.write(json.dumps({'at': now - 5, 'path': 'C:\\Music\\dw_b.flac', 'title': 'Die With A Smile (Single Version)',
                                'artist': 'Lady Gaga', 'album': '', 'genre': 'pop', 'bpm': 105, 'duration': 200, 'listened': 190}) + '\n')
        scan_and_export(self.dir.name)
        lists = self.parse()
        by_kind = {p['kind']: p for p in lists}
        self.assertEqual(len(by_kind['library']['tracks']), 2)
        self.assertEqual(len(by_kind['recent']['tracks']), 1)
        self.assertEqual(len(by_kind['dj']['tracks']), 1)
        self.assertEqual(len(by_kind['frequent']['tracks']), 1)

    def test_played_lately_ranks_by_seven_day_plays_breaks_ties_dedupes_and_filters(self):
        music = os.path.join(self.dir.name, 'music')
        other = os.path.join(self.dir.name, 'other')
        os.makedirs(music)
        os.makedirs(other)
        store = Store(os.path.join(self.dir.name, 'freq.db'))
        self.addCleanup(store.close)
        now = int(time.time())
        day = 86400

        def add(path, title, artist, plays=()):
            store.upsert_track(path, title=title, artist=artist, genre='pop', bpm=110, duration=200)
            for at, listened in plays:
                store.record_play(path, listened, 200, at=at)

        p = lambda name: os.path.join(music, name)
        # 5 plays in last 7 days
        add(p('top.flac'), 'Top Song', 'A1', [(now - 3600 * (i + 1), 190) for i in range(5)])
        # Tie at 3 plays: newer_tie played more recently than older_tie
        add(p('older_tie.flac'), 'Older Tie', 'A2', [(now - 5 * day, 190), (now - 4 * day, 190), (now - 3 * day, 190)])
        add(p('newer_tie.flac'), 'Newer Tie', 'A3', [(now - 6 * day, 190), (now - 5 * day, 190), (now - 60, 190)])
        # Duplicate copies (same song_key): 2 plays on mp3 + 2 plays on flac = 4 plays total, one entry kept
        add(p('dup_a.mp3'), 'Same Song', 'Duo & Guest', [(now - 2 * day, 190), (now - 2 * day + 300, 190)])
        add(p('dup_b.flac'), 'Same Song (Single Version)', 'Duo', [(now - day, 190), (now - day + 300, 190)])
        # Six songs with 1 play each so total eligible > 8 (capped at 8)
        for i in range(6):
            add(p(f'one_{i}.flac'), f'Single {i}', f'S{i}', [(now - (6 - i) * day + 100, 190)])
        # Exclusions: old plays (> 7d), skips only (< 30s), unplayed, outside music folder, deleted from disk
        add(p('old.flac'), 'Old Favorite', 'B1', [(now - 8 * day, 190)] * 10)
        add(p('skipped.flac'), 'Skipped', 'B2', [(now - 100, 5)] * 10)
        add(p('unplayed.flac'), 'Unplayed', 'B3', [])
        add(os.path.join(other, 'outside.flac'), 'Outside', 'B4', [(now - 100, 190)] * 10)
        add(p('gone.flac'), 'Deleted', 'B5', [(now - 100, 190)] * 10)

        plays_path = os.path.join(self.dir.name, 'plays.jsonl')
        with mock.patch.object(taste, 'on_disk', side_effect=lambda path: 'gone.flac' not in path):
            lists = export.home_lists(store, plays_path, roots=[music])

        kinds = [item['kind'] for item in lists]
        self.assertIn('frequent', kinds)
        freq_idx = kinds.index('frequent')
        self.assertEqual(freq_idx, kinds.index('dj') + 1)
        auto_indices = [i for i, k in enumerate(kinds) if k in ('mood', 'daily', 'repeat', 'discover')]
        if auto_indices:
            self.assertLess(freq_idx, min(auto_indices))

        freq = lists[freq_idx]
        self.assertEqual(freq['name'], 'Played lately')
        titles = [t['title'] for t in freq['tracks']]
        self.assertEqual(len(titles), 8)
        self.assertEqual(titles[0], 'Top Song')
        self.assertIn(titles[1], ('Same Song', 'Same Song (Single Version)'))
        self.assertEqual(titles[2], 'Newer Tie')
        self.assertEqual(titles[3], 'Older Tie')
        # Remaining 4 slots are the 4 most recently played 1-play songs (Single 5, 4, 3, 2)
        self.assertEqual(titles[4:], ['Single 5', 'Single 4', 'Single 3', 'Single 2'])
        for excluded in ('Old Favorite', 'Skipped', 'Unplayed', 'Outside', 'Deleted'):
            self.assertNotIn(excluded, titles)

    def test_played_lately_omitted_without_recent_plays(self):
        store = Store()
        self.addCleanup(store.close)
        now = int(time.time())
        store.upsert_track('C:\\Music\\old.flac', title='Old', artist='A', genre='ambient', bpm=70, duration=200)
        store.upsert_track('C:\\Music\\skip.flac', title='Skip', artist='B', genre='ambient', bpm=70, duration=200)
        plays_path = os.path.join(self.dir.name, 'plays.jsonl')

        lists_empty = export.home_lists(store, plays_path)
        self.assertNotIn('frequent', [p['kind'] for p in lists_empty])

        store.record_play('C:\\Music\\old.flac', 190, 200, at=now - 9 * 86400)
        store.record_play('C:\\Music\\skip.flac', 8, 200, at=now - 60)
        lists_old_or_skip = export.home_lists(store, plays_path)
        self.assertNotIn('frequent', [p['kind'] for p in lists_old_or_skip])


PLAYS = [
    ('C:\\Music\\slow.flac', 'Slow Rain', 'Mira Vale', 'ambient', 70, 200, 190),
    ('C:\\Music\\soft.flac', 'Soft Light', 'Mira Vale', 'ambient', 72, 200, 195),
    ('C:\\Music\\still.flac', 'Still Water', 'Kestrel', 'ambient', 65, 200, 200),
    ('C:\\Music\\open.flac', 'Open Roads', 'Kestrel', 'acoustic', 90, 200, 180),
    ('C:\\Music\\calm5.flac', 'Calm Five', 'Trio', 'jazz', 80, 200, 190),
    ('C:\\Music\\rock.flac', 'Overdrive', 'Nova Lines', 'rock', 150, 200, 5),
]


class Home(unittest.TestCase):
    def test_home_lists_playlists_recent_songs_and_moods(self):
        with tempfile.TemporaryDirectory() as folder:
            plays = os.path.join(folder, 'plays.jsonl')
            with open(plays, 'w', encoding='utf-8') as f:
                for n, (path, title, artist, genre, bpm, duration, listened) in enumerate(PLAYS):
                    f.write(json.dumps({'at': 1_000_000_000 + n, 'path': path, 'title': title, 'artist': artist,
                                        'genre': genre, 'bpm': bpm, 'duration': duration, 'listened': listened}) + chr(10))
            store = Store()
            self.addCleanup(store.close)
            ingest.ingest(store, plays)
            data = export.home(store, plays)
            self.assertIn('Calm Mix', [p['name'] for p in data['playlists'] if p['kind'] == 'mood'])
            self.assertEqual(data['recent'][0]['title'], 'Overdrive')
            self.assertEqual(data['moods'], list(taste.MOODS))
            self.assertEqual(set(data['recent'][0]), set(export.TRACK_FIELDS))
            calm = export.mood(store, 'calm')
            self.assertEqual(calm['name'], 'Calm Mix')
            self.assertNotIn('Overdrive', [t['title'] for t in calm['tracks']])
            self.assertIsNone(export.mood(store, 'sad'))

    def test_home_lists_shares_one_taste_model_across_mood_mixes_with_identical_output(self):
        import random
        with tempfile.TemporaryDirectory() as folder:
            store = Store()
            self.addCleanup(store.close)
            samples = [
                ('ambient', 70), ('rock', 150), ('classical', 85), ('synthwave', 85),
                ('bossa nova', 80), ('ballad', 84), ('bedroom pop', 96), ('emo', 76),
                ('chill pop', 98), ('funk', 116), ('edm', 138), ('chamber pop', 72), ('classic rock', 118),
            ]
            now = 1_780_000_000
            for idx, (genre, bpm) in enumerate(samples):
                for k in range(3):
                    tid = f'C:\\Music\\m_{idx}_{k}.flac'
                    store.upsert_track(tid, title=f'Song {idx} {k}', artist=f'Art {idx}_{k}',
                                       genre=genre, bpm=bpm, duration=200)
                    store.record_play(tid, 190, 200, at=now - (idx * 3 + k) * 60)
            plays = os.path.join(folder, 'plays.jsonl')
            today = datetime.date(2026, 11, 20)
            real_random = random.Random

            with mock.patch.object(taste, 'on_disk', return_value=True), \
                    mock.patch.object(taste.time, 'time', return_value=now), \
                    mock.patch.object(taste.random, 'Random', side_effect=lambda *a: real_random(123)):
                expected = [
                    {'name': picked['name'], 'kind': export.KINDS_FOR_BROWSE, 'tracks': picked['tracks']}
                    for name in taste.MOODS
                    for picked in (export.mood(store, name),)
                ]

            with mock.patch.object(taste, 'on_disk', return_value=True), \
                    mock.patch.object(taste.time, 'time', return_value=now), \
                    mock.patch.object(taste.random, 'Random', side_effect=lambda *a: real_random(123)), \
                    mock.patch.object(taste, 'Taste', wraps=taste.Taste) as taste_cls:
                lists = export.home_lists(store, plays, today=today, hour=14, dj_set=['C:\\Music\\m_0_0.flac'])

            self.assertEqual(taste_cls.call_count, 1)
            browse = [p for p in lists if p['kind'] == export.KINDS_FOR_BROWSE]
            self.assertEqual(browse, expected)


class RemovedFolder(unittest.TestCase):
    def test_removed_music_folder_leaves_every_mix(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        tmp = folder.name
        music = os.path.join(tmp, 'music')
        os.makedirs(music)
        store = Store(os.path.join(tmp, 'taste.db'))
        self.addCleanup(store.close)
        now = time.time()
        for i in range(18):
            path = os.path.join(music, f'song{i}.mp3')
            open(path, 'wb').close()
            store.upsert_track(path, title=f'T{i}', artist=f'Artist{i % 6}', genre='rock', duration=200, bpm=100 + i)
            for k in range(6):
                store.record_play(path, 200, 200, now - 3600 * (k * 5 + i))
        plays = os.path.join(tmp, 'plays.jsonl')
        with open(os.path.join(tmp, 'music_dirs.txt'), 'w', encoding='utf-8') as f:
            f.write(music + '\n')
        before = export.home_lists(store, plays, library.read_roots(tmp))
        self.assertTrue(any(l['kind'] in ('daily', 'repeat') and l['tracks'] for l in before))
        with open(os.path.join(tmp, 'music_dirs.txt'), 'w', encoding='utf-8') as f:
            f.write('')   # the only folder removed, on the same day as the saved mixes
        after = export.home_lists(store, plays, library.read_roots(tmp))
        self.assertEqual({l['kind']: l['tracks'] for l in after if l['kind'] == 'library'}, {'library': []})
        made = [l['name'] for l in after if l['kind'] not in ('library', 'recent') and l['tracks']]
        self.assertEqual(made, [])
        store.replace_auto_playlists('2000-01-01', [])   # and a fresh build next day has none either
        after = export.home_lists(store, plays, library.read_roots(tmp))
        self.assertEqual([l['name'] for l in after if l['kind'] not in ('library', 'recent') and l['tracks']], [])


if __name__ == '__main__':
    unittest.main()
