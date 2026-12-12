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
        self.assertEqual(kinds[:2], ['dj', 'mood'])
        self.assertEqual(lists[0]['name'], 'DJ')
        self.assertEqual(len(lists[0]['tracks']), len(ROWS))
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
        self.assertEqual(sorted(os.listdir(self.dir.name)), ['home.tsv', 'plays.jsonl', 'taste.db'])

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


if __name__ == '__main__':
    unittest.main()
