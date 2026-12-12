import os
import tempfile
import unittest

import names


def song(artist, album, n=0):
    return {'id': f'{artist}{album}{n}', 'artist': artist, 'album': album}


class Albums(unittest.TestCase):
    def test_a_remaster_note_does_not_make_another_album(self):
        same = ["Midnight Cruisin'", "midnight cruisin' (2020 Remastered)", "MIDNIGHT CRUISIN' [Deluxe Edition]"]
        self.assertEqual(len({names.album_key(a) for a in same}), 1)
        self.assertEqual(names.album_key('First Light (+1) [2018 Remaster] (+1; 2018 Remaster)'),
                         names.album_key('First Light (+1)'))

    def test_other_brackets_and_plain_years_stay(self):
        self.assertNotEqual(names.album_key('Mugshot (Live)'), names.album_key('Mugshot'))
        self.assertEqual(names.album_key('1999'), '1999')
        self.assertEqual(names.album_key(None), '')


class Artists(unittest.TestCase):
    def library(self, native_tracks=2, latin_tracks=3):
        return ([song('山下達郎', 'For You (2022 Remaster)', i) for i in range(native_tracks)]
                + [song('Tatsuro Yamashita', 'FOR YOU', i) for i in range(latin_tracks)])

    def test_one_album_in_two_scripts_is_one_artist(self):
        found = names.artist_aliases(self.library())
        self.assertEqual(found, {'山下達郎': 'tatsuro yamashita'})

    def test_a_small_shared_album_is_not_trusted(self):
        self.assertEqual(names.artist_aliases(self.library(1, 2)), {})

    def test_a_split_album_of_two_latin_names_is_left_alone(self):
        tracks = [song('Band A', 'Split', i) for i in range(3)] + [song('Band B', 'Split', i) for i in range(3)]
        self.assertEqual(names.artist_aliases(tracks), {})

    def test_the_owner_merge_file_works_and_chains_end_at_the_first_name(self):
        with tempfile.TemporaryDirectory() as folder:
            with open(os.path.join(folder, names.ALIASES), 'w', encoding='utf-8') as f:
                f.write('Casiopea\tCASIOPEA 3rd\nCASIOPEA 3rd\tCasiopea Band\n\nlonely line\n')
            found = names.artist_aliases([], folder)
        self.assertEqual(found['casiopea 3rd'], 'casiopea')   # the first name on a line is the one that stays
        self.assertEqual(found['casiopea band'], 'casiopea')
        self.assertNotIn('lonely line', found)

    def test_a_missing_file_or_a_merge_loop_does_not_break_it(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(names.artist_aliases([], folder), {})
            with open(os.path.join(folder, names.ALIASES), 'w', encoding='utf-8') as f:
                f.write('a\tb\nb\ta\n')
            self.assertIn(names.artist_aliases([], folder)['a'], ('a', 'b'))


if __name__ == '__main__':
    unittest.main()
