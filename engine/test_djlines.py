import json
import os
import tempfile
import unittest
from unittest import mock

import dj
import djlines
from store import Store

ROCK = {'id': 'C:\\Music\\a.flac', 'title': 'Blackbird', 'artist': 'Alter Bridge', 'genre': 'Rock'}
FUNK = {'id': 'C:\\Music\\b.flac', 'title': 'Redbone', 'artist': 'Childish Gambino', 'genre': 'Funk/Soul'}
ROCK2 = {'id': 'C:\\Music\\c.flac', 'title': 'Brand New Start', 'artist': 'Alter Bridge', 'genre': 'Rock'}


class Bank(unittest.TestCase):
    def test_every_line_ends_with_the_song_announced_with_a_cue(self):
        for seed in map(str, range(60)):
            text = djlines.line(ROCK, FUNK, 'evening', seed=seed)
            self.assertTrue(text.endswith('Redbone by Childish Gambino.'), text)
            self.assertTrue(any(cue + ', Redbone' in text for cue in djlines.CUES), text)

    def test_the_start_of_a_set_introduces_the_dj_then_announces_the_first_song(self):
        openings = set()
        for seed in map(str, range(40)):
            text = djlines.line(None, FUNK, 'evening', seed=seed)
            self.assertTrue(any(text.startswith(g + ' ' + djlines.AI_LINE + ' ') for g in djlines.GREETINGS), text)
            self.assertTrue(any(m in text for m in djlines.OPENING_MIDDLES), text)
            self.assertTrue(any(text.endswith(lead.format(name='Redbone by Childish Gambino') + '.')
                                for lead in djlines.OPENING_LEADS), text)
            openings.add(text)
        self.assertGreater(len(openings), 20)          # different each time
        later = djlines.line(ROCK, FUNK, 'evening', seed='x')
        self.assertNotIn('personal DJ', later)

    def test_history_comes_first(self):
        for kind in ('repeat', 'forgotten', 'top', 'new'):
            text = djlines.line(ROCK, FUNK, 'evening', kind, seed='s')
            self.assertTrue(any(text.startswith(o) for o in djlines.LINES[kind]), (kind, text))

    def test_same_artist_is_named_once(self):
        text = djlines.line(ROCK, ROCK2, 'evening', seed='s')
        self.assertIn('Alter Bridge', text)
        self.assertEqual(text.count('Alter Bridge'), 1, text)
        self.assertTrue(text.endswith('Brand New Start.'), text)

    def test_genre_changes_are_named_plainly(self):
        seen = {djlines.situation(ROCK, FUNK, None, 'evening', str(s)) for s in range(80)}
        self.assertIn('switch_genre', seen)
        texts = [djlines.line(ROCK, FUNK, 'evening', seed=str(s)) for s in range(80)]
        self.assertTrue(any(' funk' in t for t in texts))
        self.assertFalse(any('Funk/Soul' in t or '{' in t for t in texts))

    def test_genre_name(self):
        self.assertEqual(djlines.genre_name({'genre': 'Hip-Hop/Rap'}), 'hip-hop')
        self.assertEqual(djlines.genre_name({'genre': 'R&B'}), 'R and B')
        self.assertEqual(djlines.genre_name({'genre': 'jpop'}), 'J-pop')
        self.assertEqual(djlines.genre_name({'genre': 'Électronique'}), 'electronic')
        self.assertEqual(djlines.genre_name({'genre': '(17)'}), '')
        self.assertEqual(djlines.genre_name({}), '')

    def test_tags_that_are_not_music_styles_are_never_said(self):
        for tag in ('Dungeons', 'Bosses', 'Areas & Towns', 'Cutscenes', 'Other', 'Jingles & Fanfares'):
            self.assertEqual(djlines.genre_name({'genre': tag}), '')
            self.assertEqual(djlines.situation(ROCK, {'genre': tag, 'artist': 'Koji Kondo'}, None, 'evening', '1') in
                             ('switch_genre', 'same_genre'), False)

    def test_short_genres_end_a_sentence_in_full(self):
        self.assertEqual(djlines.genre_music({'genre': 'Pop'}), 'pop music')
        self.assertEqual(djlines.genre_music({'genre': 'Video Game Music'}), 'video game music')
        self.assertEqual(djlines.genre_music({'genre': 'Film Soundtracks'}), 'movie soundtrack')
        pop = {'title': 'APT.', 'artist': 'ROSÉ;Bruno Mars', 'genre': 'Pop'}
        for s in range(60):
            text = djlines.line(ROCK, pop, 'evening', seed=str(s))
            self.assertNotRegex(text, r'\bpop\.')

    def test_varies_and_is_stable_for_the_same_seed(self):
        texts = {djlines.line(ROCK, FUNK, 'late night', seed=str(s)) for s in range(40)}
        self.assertGreater(len(texts), 6)
        self.assertEqual(djlines.line(ROCK, FUNK, 'late night', seed='7'), djlines.line(ROCK, FUNK, 'late night', seed='7'))

    def test_a_name_ending_in_a_period_gets_no_second_one(self):
        her = {'title': 'Best Part', 'artist': 'Daniel Caesar;H.E.R.', 'genre': 'R&B'}
        text = djlines.line(ROCK, her, 'evening', seed='1')
        self.assertTrue(text.endswith('H.E.R.') and not text.endswith('..'), text)

    def test_no_title_no_line(self):
        self.assertEqual(djlines.line(ROCK, {'artist': 'X'}, 'evening'), '')

    def test_none_of_the_old_cheesy_words(self):
        everything = ' '.join(o for options in djlines.LINES.values() for o in options).lower()
        for word in ('banger', 'buckle up', 'vibe', 'groove', 'tune'):
            self.assertNotIn(word, everything)


class RadioHostBank(unittest.TestCase):
    def test_the_bank_adds_many_more_lines_and_every_one_is_usable(self):
        self.assertGreater(sum(len(v) for v in djlines.LINES.values()), 180)
        for kind, options in djlines.LINES.items():
            self.assertGreaterEqual(len(options), 5, kind)
            for text in options:
                self.assertTrue(djlines.usable(text), text)

    def test_punctuated_lines_replace_originals_only_when_the_words_are_identical(self):
        saved = {k: tuple(v) for k, v in djlines.LINES.items()}
        original = 'Nothing clever to say about this one. Just let it play.'
        files = {'djlines_bank.json': {'any': [original, 'Plain line stays here.', 'Another quiet line today.']},
                 'djlines_punct.json': {'any': ['Nothing clever to say about this one — just let it play.',
                                                'Plain line stays here, honestly.',      # an added word: rejected
                                                'Another quiet line, today.']}}        # punctuation only: accepted
        try:
            djlines.LINES.clear()
            with mock.patch.object(djlines, '_read_lines', side_effect=lambda name: files[name]):
                djlines._load_bank()
            lines = djlines.LINES['any']
            self.assertIn('Nothing clever to say about this one — just let it play.', lines)
            self.assertNotIn(original, lines)
            self.assertIn('Plain line stays here.', lines)
            self.assertNotIn('Plain line stays here, honestly.', lines)
            self.assertIn('Another quiet line, today.', lines)
        finally:
            djlines.LINES.clear()
            djlines.LINES.update(saved)

    def test_the_shipped_lines_use_em_dashes_commas_and_end_in_a_period(self):
        every = [t for options in djlines.LINES.values() for t in options]
        self.assertGreater(sum('—' in t for t in every), 40)
        for text in every:
            self.assertTrue(text.endswith('.'), text)
            self.assertLessEqual(text.count('—'), 1, text)
            self.assertFalse(text.startswith('—') or text.endswith('—.'), text)
            self.assertFalse(any(ch in text for ch in '!?;:()"'), text)

    def test_the_filter_drops_long_questions_and_cheesy_words(self):
        self.assertFalse(djlines.usable('Still up at this hour, or just getting your second wind?'))
        self.assertFalse(djlines.usable('This one is a total banger, buckle up everyone, we are going to have a great time now'))
        self.assertFalse(djlines.usable('Here is the perfect song.'))
        self.assertFalse(djlines.usable('Let us build a playlist.'))
        self.assertTrue(djlines.usable('Quiet one here, with plenty of air in the room.'))
        self.assertTrue(djlines.usable('Just a little more.'))  # "little" is not "lit"

    def test_templates_that_end_on_the_genre_use_the_full_phrase(self):
        pop = {'title': 'APT.', 'artist': 'Rose', 'genre': 'Pop'}
        for s in range(150):
            text = djlines.line(FUNK, pop, 'evening', seed=str(s))
            self.assertNotRegex(text, r'\bpop[.!]')

    def test_long_short_and_slow_songs_get_their_own_lines(self):
        long_song = dict(FUNK, id='l', title='Epic', duration=600)
        short_song = dict(ROCK, id='s', title='Tiny', artist='Other', duration=100)
        slow_song = dict(FUNK, id='w', title='Slowly', artist='Third', bpm=60, genre='Rock')
        seen = {}
        for name, song in (('long', long_song), ('short', short_song), ('slow', slow_song)):
            seen[name] = {djlines.situation(ROCK, dict(song, artist=song['artist'] + str(s)), None, 'evening', str(s)) for s in range(80)}
        self.assertIn('long_song', seen['long'])
        self.assertIn('short_song', seen['short'])
        self.assertIn('rainy_or_slow', seen['slow'])

    def test_weekend_lines_only_on_weekends_and_friday_evening(self):
        song = dict(FUNK, genre='Rock', artist='Elsewhere')
        def kinds(weekday, hour_word):
            return {djlines.situation(ROCK, dict(song, artist='X%d' % s), None, hour_word, str(s), weekday) for s in range(200)}
        self.assertIn('weekend', kinds(5, 'afternoon'))
        self.assertIn('weekend', kinds(4, 'evening'))
        self.assertNotIn('weekend', kinds(2, 'evening'))
        self.assertNotIn('weekend', kinds(4, 'morning'))

    def test_history_says_after_a_couple_of_quick_skips(self):
        import personal
        now = 1_800_000_000
        skipped = [{'track_id': 'a', 'at': now - 120, 'listened': 8, 'duration': 200},
                   {'track_id': 'b', 'at': now - 300, 'listened': 12, 'duration': 240}]
        history = personal.History(skipped, now)
        self.assertEqual(history.recent_skips, 2)
        self.assertEqual(history.kind('c'), 'after_skip')
        self.assertIn('skipped', history.note('c'))
        one = personal.History(skipped[:1], now)
        self.assertNotEqual(one.kind('c'), 'after_skip')
        old = personal.History([dict(p, at=p['at'] - 7200) for p in skipped], now)
        self.assertEqual(old.recent_skips, 0)
        finished = personal.History([dict(skipped[0], listened=190)] + skipped[1:], now)
        self.assertEqual(finished.recent_skips, 0)


class InTheDj(unittest.TestCase):
    def test_the_dj_uses_the_bank_without_any_model(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DJ_WRITER': ''}):
            store = Store()
            self.addCleanup(store.close)
            store.upsert_track(FUNK['id'], title='Redbone', artist='Childish Gambino', genre='Funk')
            open(os.path.join(folder, dj.SET_FILE), 'w').close()
            text = dj.run(store, folder, FUNK['id'], None, now=1000, hour=21)
            self.assertTrue(text.endswith('Redbone by Childish Gambino.'), text)
            with open(os.path.join(folder, dj.LINE_FILE), encoding='utf-8') as f:
                self.assertEqual(json.load(f)['text'], text)


if __name__ == '__main__':
    unittest.main()
