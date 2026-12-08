import unittest

import djlines
import spoken


class Titles(unittest.TestCase):
    def test_japanese_becomes_romaji(self):
        self.assertEqual(spoken.title('たそがれ'), 'Tasogare')
        self.assertEqual(spoken.title('ラ・ム・ネ'), 'Ra Mu Ne')
        self.assertFalse(spoken.JAPANESE.search(spoken.title('恋するスペースガール')))

    def test_other_scripts_and_accents_become_plain_letters(self):
        self.assertEqual(spoken.title('Komm, süsser Tod'), 'Komm, susser Tod')
        self.assertEqual(spoken.title('Gangnam Style (강남스타일)'), 'Gangnam Style')
        self.assertTrue(spoken.title('강남스타일').isascii())

    def test_tags_and_versions_are_dropped(self):
        self.assertEqual(spoken.title('Hey Jude - Remastered 2015'), 'Hey Jude')
        self.assertEqual(spoken.title('Song (feat. Drake)'), 'Song')
        self.assertEqual(spoken.title('How It’s Done (from the Netflix film KPop Demon Hunters)'), "How It's Done")
        self.assertEqual(spoken.title('Blue (Da Ba Dee)'), 'Blue (Da Ba Dee)')

    def test_capitals_are_read_as_words_but_acronyms_stay(self):
        self.assertEqual(spoken.title('MISTY MAUVE'), 'Misty Mauve')
        self.assertEqual(spoken.title('CAT’S EYE (NEW TAKE)'), "Cat's Eye")
        self.assertEqual(spoken.title('APT.'), 'APT.')
        self.assertEqual(spoken.title('DJ Got Us Fallin In Love'), 'DJ Got Us Fallin In Love')


class Artists(unittest.TestCase):
    def test_several_artists_are_said_naturally(self):
        self.assertEqual(spoken.artist('Daniel Caesar;H.E.R.'), 'Daniel Caesar and H.E.R.')
        self.assertEqual(spoken.artist('ROSÉ;Bruno Mars'), 'Rose and Bruno Mars')
        self.assertEqual(spoken.artist('Drake feat. Future'), 'Drake and Future')
        self.assertEqual(spoken.artist('Koji Kondo, Toru Minegishi'), 'Koji Kondo and Toru Minegishi')
        self.assertEqual(spoken.artist('A;B;C'), 'A, B, and C')
        self.assertEqual(spoken.artist('A;B;C;D'), 'A, B, and more')

    def test_names_with_commas_stay_whole(self):
        self.assertEqual(spoken.artist('Tyler, The Creator'), 'Tyler, The Creator')
        self.assertEqual(spoken.artist('Earth, Wind & Fire'), 'Earth, Wind and Fire')
        self.assertEqual(spoken.artists('Tyler, The Creator, Kali Uchis'), ['Tyler, The Creator', 'Kali Uchis'])

    def test_credits_in_brackets_are_dropped_and_slashes_with_spaces_split(self):
        self.assertEqual(spoken.artist('Goro Majima(Hidenari Ugaki)'), 'Goro Majima')
        self.assertEqual(spoken.artist('Inage Kensuke / Arai Yoshihiro'), 'Inage Kensuke and Arai Yoshihiro')
        self.assertEqual(spoken.artist('Huntr/X'), 'Huntr/X')

    def test_ampersand_is_said_and(self):
        self.assertEqual(spoken.artist('Brooks & Dunn'), 'Brooks and Dunn')

    def test_japanese_names_read_the_way_english_listings_write_them(self):
        self.assertEqual(spoken.artist('山下達郎'), 'Tatsuro Yamashita')
        self.assertEqual(spoken.artist('菊池ひみこ'), 'Kikuchi Himiko')
        self.assertEqual(spoken.artist('高中正義'), 'Masayoshi Takanaka')
        self.assertEqual(spoken.artist('東北新幹線'), 'Tohoku Shinkansen')
        self.assertEqual(spoken.title('東北新幹線'), 'Tohoku Shinkansen')

    def test_same_artist_ignores_guests(self):
        self.assertEqual(spoken.first_artist('Bruno Mars;Anderson .Paak'), spoken.first_artist('Bruno Mars'))


class InLines(unittest.TestCase):
    def test_a_japanese_song_is_announced_in_romaji(self):
        text = djlines.line(None, {'title': 'たそがれ', 'artist': '山下達郎'}, 'evening', seed='1')
        self.assertTrue(text.endswith('Tasogare by Tatsuro Yamashita.'), text)
        self.assertTrue(text.replace('—', '-').isascii(), text)  # plain letters (the opening may have em dashes)
        self.assertFalse(spoken.JAPANESE.search(text), text)

    def test_a_japanese_subtitle_after_a_readable_title_is_not_said(self):
        self.assertEqual(spoken.title('FIRST LUCK -初めての幸運-'), 'First Luck')
        self.assertEqual(spoken.title('SPARKLE (スパークル)'), 'Sparkle')
        self.assertEqual(spoken.title('RIDE ON TIME - ライド・オン・タイム'), 'Ride On Time')
        self.assertEqual(spoken.title('Fly-By-Night'), 'Fly-By-Night')
        self.assertEqual(spoken.title('BTS IN LA'), 'BTS In LA')

    def test_version_tags_in_brackets_are_not_said(self):
        for raw in ('Chase (Acoustic Ver.)', 'Chase (TV Size)', 'Chase (Instrumental)', 'Chase (Inst.)', 'Chase (Demo)'):
            self.assertEqual(spoken.title(raw), 'Chase')
        self.assertEqual(spoken.title('Feeling (Very Good)'), 'Feeling (Very Good)')
        self.assertEqual(spoken.title('(Only) About Love (Demo)'), '(Only) About Love')

    def test_unreadable_title_falls_back_to_the_artist(self):
        original = spoken._KAKASI
        spoken._KAKASI = None
        try:
            text = djlines.line(None, {'title': 'たそがれ', 'artist': 'Mai Yamane'}, 'evening', seed='1')
        finally:
            spoken._KAKASI = original
        self.assertTrue(text.endswith('something from Mai Yamane.'), text)


class Pronunciations(unittest.TestCase):
    def test_the_shipped_list_reads_and_fixes_hard_names_as_whole_words(self):
        import voice_base as s
        words = s.pronunciations()
        self.assertEqual(words['Toto'], 'Toe-toe')
        self.assertNotIn('_about', words)
        self.assertEqual(s.pronounce('by bbno$ and Or3o.'), 'by baby no money and Oreo.')
        self.assertEqual(s.pronounce('Starlight, by 3OH!3.'), 'Starlight, by Three Oh Three.')
        self.assertEqual(s.pronounce('by Anika Noni Rose.'), 'by Anika Noni Rose.')


if __name__ == '__main__':
    unittest.main()
