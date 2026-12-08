import datetime
import unittest

import djfacts
import djlines
import personal

NOW = datetime.datetime(2026, 11, 22, 20, 0).timestamp()
DAY = 86400
SONG = {'id': 'C:\\Music\\africa.flac', 'title': 'Africa', 'artist': 'Toto', 'album': 'Toto IV', 'bpm': 92.6,
        'duration': 295}


def history(plays):
    return personal.History([{'track_id': t, 'at': at, 'listened': 200, 'duration': 200} for t, at in plays], NOW)


def library(extra_toto=0):
    tracks = [SONG] + [{'id': f'C:\\Music\\toto{i}.flac', 'artist': 'Toto'} for i in range(extra_toto)]
    return tracks + [{'id': 'C:\\Music\\other.flac', 'artist': 'Someone Else'}]


class Facts(unittest.TestCase):
    def test_only_true_facts_are_collected(self):
        h = history([(SONG['id'], NOW - 3600)] * 2 + [(SONG['id'], NOW - 40 * DAY)])
        f = djfacts.facts(SONG, h, library(extra_toto=11))
        self.assertEqual((f['plays'], f['today'], f['artist_songs'], f['bpm'], f['album']), (3, 2, 12, 93, 'Toto IV'))
        self.assertNotIn('top_artist', f)                                   # needs at least 5 plays of the artist
        h = history([(SONG['id'], NOW - 40 * DAY)] * 5)
        self.assertTrue(djfacts.facts(SONG, h, library(extra_toto=11))['top_artist'])
        empty = djfacts.facts({'id': 'x', 'title': 'X'}, history([]), [])
        self.assertEqual(empty, {})

    def test_box_sets_and_compilations_are_not_named_as_the_album(self):
        for album in ('The Classic Albums Box', 'Greatest Hits', 'Deluxe Edition', 'Africa'):
            self.assertNotIn('album', djfacts.facts(dict(SONG, album=album), history([]), [SONG]), album)

    def test_every_tease_is_a_usable_line_and_mentions_its_fact(self):
        h = history([(SONG['id'], NOW - 3600)] + [(SONG['id'], NOW - 200 * DAY)] * 9)
        song = dict(SONG, bpm=160, duration=600)
        options = djfacts.teases(djfacts.facts(song, h, library(extra_toto=11)), song, NOW)
        self.assertGreater(len(options), 8)
        for text, names_artist in options:
            self.assertTrue(djlines.usable(text), text)
            if names_artist:
                self.assertIn('Toto', text)
        said = ' '.join(t for t, _ in options)
        for fact in ('Second time today', '10 times', '160 beats', '10 minutes', '12 Toto songs', 'Toto IV'):
            self.assertIn(fact, said)

    def test_last_played_says_the_month_or_over_a_year(self):
        months = djfacts.teases({'plays': 3, 'away': 90 * DAY}, SONG, NOW)
        self.assertTrue(any('back in August' in t for t, _ in months), months)
        year = djfacts.teases({'plays': 3, 'away': 400 * DAY}, SONG, NOW)
        self.assertTrue(any('over a year ago' in t for t, _ in year))
        self.assertFalse(any('since over' in t for t, _ in year))


class InLines(unittest.TestCase):
    PREV = {'id': 'p', 'title': 'Other', 'artist': 'Band'}

    def test_a_tease_replaces_the_opener_and_the_artist_is_not_said_twice(self):
        text = djlines.line(self.PREV, SONG, 'evening', seed='s', tease=("You've got 12 Toto songs in here.", True))
        self.assertTrue(text.startswith("You've got 12 Toto songs in here."), text)
        self.assertTrue(text.endswith(', Africa.'), text)
        self.assertEqual(text.count('Toto'), 1)
        text = djlines.line(self.PREV, SONG, 'evening', seed='s', tease=('Pulling this one off Toto IV.', False))
        self.assertTrue(text.endswith('Africa by Toto.'), text)

    def test_the_opening_skips_and_same_artist_keep_their_own_lines(self):
        tease = ('Pulling this one off Toto IV.', False)
        self.assertNotIn('Toto IV', djlines.line(None, SONG, 'evening', seed='s', tease=tease))
        self.assertNotIn('Toto IV', djlines.line(self.PREV, SONG, 'evening', 'after_skip', seed='s', tease=tease))
        same = dict(self.PREV, artist='Toto')
        self.assertNotIn('Toto IV', djlines.line(same, SONG, 'evening', seed='s', tease=tease))

    def test_about_one_link_in_three_gets_a_tease(self):
        share = sum(djfacts.chance(str(i)) for i in range(3000)) / 3000
        self.assertAlmostEqual(share, 1 / djfacts.SHARE, delta=0.03)


if __name__ == '__main__':
    unittest.main()
