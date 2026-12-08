import io
import json
import os
import tempfile
import unittest
import urllib.error
from unittest import mock

import dj
import djfacts
import musicfacts
import personal
from store import Store

ARTIST = {'artists': [{'id': 'mb-1', 'score': 100}]}
DETAIL = {'type': 'Group', 'area': {'name': 'United States'}, 'begin-area': {'name': 'Van Nuys'},
          'life-span': {'begin': '1977'}, 'relations': [
              {'type': 'official homepage', 'url': {'resource': 'https://band.example/'}},
              {'type': 'wikidata', 'url': {'resource': 'https://www.wikidata.org/wiki/Q1'}}]}
RECORDINGS = {'recordings': [{'title': 'Africa', 'first-release-date': '1982-04-08'},
                             {'title': 'Africa (Live)', 'first-release-date': '1990'},
                             {'title': 'Africa', 'first-release-date': '2004-01-01'},
                             {'title': 'Rosanna', 'first-release-date': '1970'}]}
WIKI = ('Toto is an American rock band formed in 1977 in Los Angeles. The band members were session musicians who '
        'played on Thriller by Michael Jackson. The band won six Grammy Awards in 1983. They will tour Portugal in 2027.')


def fake_mb(path, **query):
    if path == 'artist':
        return ARTIST
    if path.startswith('artist/'):
        return DETAIL
    return RECORDINGS


def fake_web(url):
    assert url.startswith('https://en.wikipedia.org/'), url
    if 'list=search' in url:
        return {'query': {'search': [{'title': 'Toto IV'}, {'title': 'Toto (band)'}]}}
    return {'query': {'pages': {'1': {'extract': WIKI}}}}


def fake_model(prompt):
    return json.dumps({'facts': [
        {'quote': 'The band members were session musicians who played on Thriller by Michael Jackson.',
         'line': 'Fun fact — these guys played on Thriller before they were Toto.'},
        {'quote': 'The band won six Grammy Awards in 1983.', 'line': 'Six Grammys in 1983. Not a bad year.'},
        {'quote': 'The band won six Grammy Awards in 1983.', 'line': 'Seven Grammys in 1984, give or take.'},
        {'quote': 'Toto sold a billion records on Mars.', 'line': 'They sold a billion records on Mars.'},
        {'quote': 'They will tour Portugal in 2027.', 'line': 'Catch them in Portugal in 2027.'},
        {'quote': 'Toto is an American rock band formed in 1977 in Los Angeles.', 'line': 'A great band, honestly.'},
    ]})


class Learn(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.song = {'id': 'C:\\Music\\africa.flac', 'title': 'Africa', 'artist': 'Toto'}

    def learn(self, **kw):
        return musicfacts.learn(self.dir.name, [self.song], now=1_000_000, mb=fake_mb, web=fake_web, ask=fake_model, **kw)

    def test_facts_are_learned_once_and_only_checked_fun_facts_are_kept(self):
        self.assertEqual(self.learn(), 2)
        known = musicfacts.known(self.dir.name, self.song)
        self.assertEqual((known['year'], known['type'], known['begin_area'], known['begin']), ('1982', 'Group', 'Van Nuys', '1977'))
        self.assertEqual(known['fun'], ['Fun fact — these guys played on Thriller before they were Toto.',
                                        'Six Grammys in 1983. Not a bad year.'])   # invented, wrong, news and vague ones dropped
        self.assertEqual(self.learn(), 0)                                           # already known: nothing is looked up again

    def test_a_curly_apostrophe_still_matches_the_original_release(self):
        song = {'title': "Beggin'", 'artist': 'The Four Seasons'}
        recordings = {'recordings': [{'title': 'Beggin’', 'first-release-date': '1967'},
                                     {'title': "Beggin'", 'first-release-date': '2014'}]}
        self.assertEqual(musicfacts.lookup_year('x', song['title'], lambda p, **q: recordings), '1967')

    def test_grounding_rules(self):
        quote = 'The band won six Grammy Awards in 1983.'
        self.assertTrue(musicfacts.grounded('Six Grammys back in 1983.', quote, 'Intro. ' + quote, ['Toto']))
        self.assertFalse(musicfacts.grounded('Six Grammys back in 1983.', quote, 'Some other text.', ['Toto']))
        self.assertFalse(musicfacts.grounded('Six Grammys back in 1985.', quote, quote, ['Toto']))
        self.assertFalse(musicfacts.grounded('Toto is just great.', quote, quote, ['Toto']))       # says nothing specific

    def test_nothing_found_is_remembered_and_retried_later(self):
        empty = lambda path, **q: {'artists': []}  # noqa: E731
        musicfacts.learn(self.dir.name, [self.song], now=1_000_000, mb=empty, web=fake_web, ask=fake_model)
        self.assertEqual(musicfacts.known(self.dir.name, self.song), {})
        self.assertEqual(musicfacts.learn(self.dir.name, [self.song], now=1_000_100, mb=empty, web=fake_web, ask=fake_model), 0)
        later = 1_000_000 + musicfacts.RETRY_DAYS * 86400 + 1
        self.assertEqual(musicfacts.learn(self.dir.name, [self.song], now=later, mb=fake_mb, web=fake_web, ask=fake_model), 2)

    def test_failed_lookup_saves_nothing_and_preserves_existing_entries(self):
        err = urllib.error.HTTPError('https://musicbrainz.org/ws/2/artist', 503, 'Busy', {}, io.BytesIO())
        with mock.patch('urllib.request.urlopen', side_effect=err), mock.patch('time.sleep'):
            self.assertEqual(musicfacts.learn(self.dir.name, [self.song], now=1_000_000, ask=fake_model), 0)
        self.assertEqual(musicfacts.load(self.dir.name), {'artists': {}, 'songs': {}})

        # Wikipedia being down keeps what MusicBrainz said, and asks Wikipedia again next time
        def down(*args):
            raise musicfacts.FetchError('HTTP 503')

        self.assertEqual(musicfacts.learn(self.dir.name, [self.song], now=1_000_000, mb=fake_mb, web=down, ask=fake_model), 2)
        artist = musicfacts.load(self.dir.name)['artists']['toto']
        self.assertEqual((artist['fun'], musicfacts._fresh(artist, 1_000_000)), ([], False))
        musicfacts.learn(self.dir.name, [self.song], now=1_000_001, mb=fake_mb, web=fake_web, ask=fake_model)
        self.assertEqual(musicfacts.load(self.dir.name)['artists']['toto']['checked'], 1_000_001)

        # when an existing entry is due for retry, a failing lookup leaves it intact
        old = {'artists': {'toto': {'mbid': 'mb-1', 'type': 'Group', 'checked': 100}},
               'songs': {'toto|africa': {'year': '1982', 'checked': 100}}}
        musicfacts.write_json(os.path.join(self.dir.name, musicfacts.FILE), old)
        later = 100 + musicfacts.RETRY_DAYS * 86400 + 1
        with mock.patch('urllib.request.urlopen', side_effect=urllib.error.URLError('offline')), mock.patch('time.sleep'):
            self.assertEqual(musicfacts.learn(self.dir.name, [self.song], now=later, ask=fake_model), 0)
        self.assertEqual(musicfacts.load(self.dir.name), old)


class Teases(unittest.TestCase):
    SONG = {'id': 'C:\\Music\\africa.flac', 'title': 'Africa', 'artist': 'Toto'}

    def test_world_facts_become_teases(self):
        known = {'year': '1982', 'type': 'Group', 'begin_area': 'Van Nuys', 'begin': '1977',
                 'fun': ['Six Grammys in 1983. Not a bad year.']}
        said = [t for t, _ in djfacts.world_teases(known, self.SONG, 1_795_000_000)]
        for expected in ('This one first came out in 1982.', 'Straight out of the eighties.',
                         'Toto got their start in Van Nuys, back in 1977.', 'Six Grammys in 1983. Not a bad year.'):
            self.assertIn(expected, said)
        person = djfacts.world_teases({'type': 'Person', 'begin_area': 'Shinjuku', 'begin': '1953'},
                                      dict(self.SONG, artist='Kingo Hamada'), 1_795_000_000)
        self.assertEqual(person, [('Kingo Hamada was born in Shinjuku, back in 1953.', True)])
        self.assertEqual(djfacts.world_teases({'area': 'United States'}, self.SONG, 0),
                         [('Toto, all the way from the United States.', True)])

    def test_learning_runs_after_the_intros_with_its_own_lock(self):
        with tempfile.TemporaryDirectory() as folder:
            store = Store()
            self.addCleanup(store.close)
            store.upsert_track(self.SONG['id'], title='Africa', artist='Toto')
            with open(os.path.join(folder, 'home.tsv'), 'w', encoding='utf-8') as f:
                f.write('P\tDJ\tdj\nT\tC:\\Music\\a.flac\tA\tB\t\t0\t0\t\nT\t%s\tAfrica\tToto\t\t0\t0\t\n' % self.SONG['id'])
            seen = []
            self.assertEqual(dj.learn_ahead(store, folder, 'C:\\Music\\a.flac',
                                            learn=lambda d, songs, **k: seen.extend(songs) or len(songs)), 1)
            self.assertEqual([s['title'] for s in seen], ['Africa'])
            self.assertFalse(os.path.exists(os.path.join(folder, musicfacts.LOCK)))
            dj.write_json(os.path.join(folder, musicfacts.LOCK), {'at': dj.time.time()})
            self.assertEqual(dj.learn_ahead(store, folder, 'C:\\Music\\a.flac', learn=lambda *a, **k: 99), 0)

    def test_a_learned_fact_reaches_the_dj_line(self):
        history = personal.History([], 1_795_000_000)
        world = {'artists': {'toto': {'fun': ['Six Grammys in 1983. Not a bad year.'], 'checked': 1}}, 'songs': {}}
        with mock.patch.object(dj.djfacts, 'chance', return_value=True):
            lines = {dj.make_line(None, history, {'id': 'p', 'title': 'P', 'artist': 'Q'}, self.SONG, 21,
                                  1_795_000_000 + d * 86400, [self.SONG], world) for d in range(12)}
        self.assertTrue(any(line.startswith('Six Grammys in 1983.') for line in lines), lines)


if __name__ == '__main__':
    unittest.main()
