import os
import tempfile
import time
import unittest

import artistinfo


def mb(path, **query):
    if path == 'artist':
        return {'artists': [{'id': 'x', 'score': 100}]}
    return {'type': 'Group', 'area': {'name': 'France'}, 'begin-area': {'name': 'Paris'}, 'life-span': {'begin': '1993-01'}}


def web(url):
    if 'list=search' in url:
        return {'query': {'search': [{'title': 'Daft Punk'}]}}
    return {'query': {'pages': {'1': {'title': 'Daft Punk', 'extract': 'Daft Punk were a French electronic duo. ' * 30}}}}


class ArtistInfo(unittest.TestCase):
    def test_fill_writes_the_facts_and_intro_for_each_tag(self):
        with tempfile.TemporaryDirectory() as folder:
            tracks = [{'artist': 'Daft Punk'}, {'artist': 'Daft Punk;Pharrell'}, {'artist': ''}]
            self.assertEqual(artistinfo.fill(folder, tracks, mb=mb, web=web, site=self.fail), 1)
            with open(os.path.join(folder, 'artists.tsv'), encoding='utf-8') as f:
                rows = [line.rstrip('\n').split('\t') for line in f]
            self.assertEqual([r[0] for r in rows], ['Daft Punk', 'Daft Punk;Pharrell'])
            self.assertEqual(rows[0][1], 'Group • Paris, France • Formed 1993')
            self.assertTrue(rows[0][2].endswith('duo.'))
            self.assertEqual(rows[0][3], 'Wikipedia')
            self.assertLessEqual(len(rows[0][2]), artistinfo.BIO_CHARS)
            self.assertEqual(artistinfo.fill(folder, tracks, mb=mb, web=web, site=self.fail), 0)  # not asked twice

    def test_nothing_is_asked_with_online_lookups_off(self):
        with tempfile.TemporaryDirectory() as folder:
            open(os.path.join(folder, 'no_online'), 'w').close()
            self.assertEqual(artistinfo.fill(folder, [{'artist': 'Daft Punk'}], mb=self.fail, web=self.fail), 0)

    def test_website_then_discogs_when_wikipedia_has_nothing(self):
        info = {'homepage': 'https://example.com', 'discogs': 'https://www.discogs.com/artist/42-X'}
        def get(url):
            return {'profile': 'Band with [a=Ann] and [b]friends[/b][a9].'} if 'discogs' in url else {}
        self.assertEqual(artistinfo.about(info, 'X', get, lambda url: 'Our own words.'), ('Our own words.', "the artist's website"))
        self.assertEqual(artistinfo.about(info, 'X', get, lambda url: ''), ('Band with Ann and friends.', 'Discogs'))

    def test_wikidata_link_finds_the_article_whatever_the_name(self):
        def get(url):
            if 'wikidata' in url:
                return {'entities': {'Q7': {'sitelinks': {'enwiki': {'title': 'Tatsuro Yamashita'}}}}}
            return {'query': {'pages': {'1': {'extract': 'A Japanese singer.'}}}}
        info = {'wikidata': 'https://www.wikidata.org/wiki/Q7'}
        self.assertEqual(artistinfo.about(info, 'other', get), ('A Japanese singer.', 'Wikipedia'))

    def test_a_link_into_this_pc_or_the_home_network_is_never_opened(self):
        for url in ('http://127.0.0.1/', 'http://192.168.1.1/x', 'http://localhost:11434', 'file:///c:/x', 'http://[::1]/', ''):
            self.assertFalse(artistinfo.public(url), url)

    def test_description_comes_from_the_page_meta(self):
        page = '<meta name="description" content="short"><meta property="og:description" content="%s">' % ('x' * 70)
        self.assertEqual(artistinfo.description(page), 'x' * 70)
        self.assertEqual(artistinfo.description('<p>no meta</p>'), '')

    def test_of_two_artists_with_one_name_the_one_with_the_song_is_taken(self):
        def get(path, **query):
            if path == 'artist':
                return {'artists': [{'id': 'engineer', 'name': 'Prep', 'score': 100}, {'id': 'band', 'name': 'PREP', 'score': 83}]}
            if path == 'recording':
                hit = 'arid:band' in query['query']
                return {'recordings': [{'title': 'Getaway', 'first-release-date': '2018'}] if hit else []}
            return {'type': 'Group'}
        self.assertEqual(artistinfo.musicfacts.lookup_artist('Prep', get, ['Getaway'])['mbid'], 'band')
        self.assertEqual(artistinfo.musicfacts.lookup_artist('Prep', get, ['Unknown song']), {})
        self.assertEqual(artistinfo.facts_line({'type': 'Person'}), '')

    def test_the_artist_played_last_is_looked_up_first_and_a_passing_error_does_not_stop_the_run(self):
        asked = []
        def flaky(path, **query):
            if path == 'artist':
                asked.append(query['query'].split('"')[1])
                if len(asked) % 2:
                    raise artistinfo.musicfacts.FetchError('HTTP 503')
                return {'artists': []}
            return {}
        with tempfile.TemporaryDirectory() as folder:
            tracks = [{'id': str(i), 'artist': 'A%d' % i} for i in range(14)]
            saved = artistinfo.fill(folder, tracks, mb=flaky, web=lambda url: {}, site=lambda url: '', recent={'13': 5})
            self.assertEqual(asked[0], 'A13')
            self.assertEqual((len(asked), saved), (14, 7))

    def test_the_intro_is_shown_before_musicbrainz_answers(self):
        with tempfile.TemporaryDirectory() as folder:
            def slow(path, **query):
                raise artistinfo.musicfacts.FetchError('HTTP 503')
            artistinfo.fill(folder, [{'id': '1', 'artist': 'Daft Punk'}], mb=slow, web=web, site=self.fail)
            with open(os.path.join(folder, 'artists.tsv'), encoding='utf-8') as f:
                self.assertIn('French electronic duo', f.read())
            # and the facts still come on a later run
            self.assertEqual(artistinfo.fill(folder, [{'id': '1', 'artist': 'Daft Punk'}], mb=mb, web=web, site=self.fail), 1)

    def test_many_intros_come_from_one_request_and_only_musicians(self):
        asked = []
        def get(url):
            asked.append(url)
            return {'query': {'redirects': [{'from': 'Korn', 'to': 'Korn (band)'}], 'pages': {
                '1': {'title': 'Korn (band)', 'extract': 'Korn is an American band.'},
                '2': {'title': 'Cults', 'extract': 'Cults are social groups with unusual beliefs.'},
                '3': {'title': 'Toto', 'extract': 'Toto may refer to: a band.'}}}}
        self.assertEqual(artistinfo.intros(['Korn', 'Cults', 'Toto', 'Nobody'], get), {'Korn': 'Korn is an American band.'})
        self.assertEqual(len(asked), 1)

    def test_a_site_that_drips_bytes_is_given_up_on(self):
        class Drip:
            def read1(self, n):
                time.sleep(0.02)
                return b'x'
        start = time.time()
        self.assertEqual(len(artistinfo.read_page(Drip(), seconds=0.2)) < 50, True)
        self.assertLess(time.time() - start, 2)

    def test_a_good_quick_intro_is_not_wiped_by_an_empty_full_lookup(self):
        def get(url):
            if 'prop=extracts' in url and 'exlimit' in url:
                return {'query': {'pages': {'1': {'title': 'Daft Punk', 'extract': 'Daft Punk were a French electronic duo.'}}}}
            return {}
        with tempfile.TemporaryDirectory() as folder:
            artistinfo.fill(folder, [{'id': '1', 'artist': 'Daft Punk'}], mb=lambda path, **q: {}, web=get, site=lambda u: '')
            with open(os.path.join(folder, 'artists.tsv'), encoding='utf-8') as f:
                self.assertIn('French electronic duo', f.read())

    def test_websites_are_only_read_over_https(self):
        self.assertEqual(artistinfo.secure('http://example.com/a'), 'https://example.com/a')
        self.assertFalse(artistinfo.public('http://93.184.216.34/'))
        self.assertTrue(artistinfo.public('https://93.184.216.34/'))


if __name__ == '__main__':
    unittest.main()
