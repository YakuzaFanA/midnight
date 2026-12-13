import os
import tempfile
import unittest
import urllib.error
from unittest import mock

import ai
import feelings


class FakeClient:
    def __init__(self, reply):
        self.reply, self.asked = reply, []

    def complete(self, system, user, max_tokens=400, effort=None):
        self.asked.append((user, effort))
        return self.reply


class Lookup(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        gap = mock.patch.object(feelings, 'WIKI_GAP', 0)
        gap.start()
        self.addCleanup(gap.stop)

    def test_songs_the_lyrics_cannot_tell_are_looked_up_once_and_instrumentals_never(self):
        tracks = [{'id': 'C:\\m\\a.flac', 'title': 'Plastic Love', 'artist': 'Mariya Takeuchi', 'genre': 'City Pop'},
                  {'id': 'C:\\m\\b.flac', 'title': 'Alone', 'artist': 'Masayoshi Takanaka', 'genre': 'Jazz'}]
        client = FakeClient('Heartbreak.')
        wiki = lambda title, artist: 'A song about a woman who cannot forget a lost love.'
        self.assertEqual(feelings.fill(self.dir.name, tracks, client, wiki=wiki), 1)
        self.assertEqual(feelings.read(self.dir.name), {os.path.normcase('C:\\m\\a.flac'): 'heartbreak'})
        self.assertIn('Wikipedia: A song about', client.asked[0][0])
        self.assertEqual(client.asked[0][1], 'medium')                                  # Haiku at medium effort
        self.assertEqual(feelings.fill(self.dir.name, tracks, client, wiki=wiki), 0)   # already looked up

    def test_an_answer_that_is_not_one_of_the_words_is_unknown_and_a_failure_stops_the_run(self):
        self.assertEqual(feelings.ask(FakeClient('maybe about summer'), {'title': 'x', 'artist': 'y'}, ''), 'unknown')
        broken = FakeClient('')
        broken.complete = mock.Mock(side_effect=ai.AiError('offline'))
        tracks = [{'id': 'C:\\m\\a.flac', 'title': 'Song', 'artist': 'A', 'genre': 'Pop'}]
        self.assertEqual(feelings.fill(self.dir.name, tracks, broken, wiki=lambda t, a: ''), 0)
        self.assertEqual(feelings.read(self.dir.name), {})                              # tried again next time

    def test_lyrics_are_never_sent(self):
        words = os.path.join(self.dir.name, 'a.lrc')
        with open(words, 'w', encoding='utf-8') as f:
            f.write('[00:01.00]secret words of the song')
        track = {'id': 'C:\\m\\a.flac', 'title': 'A', 'artist': 'One', 'genre': 'Pop'}
        client = FakeClient('love')
        index = {os.path.normcase(track['id']): ('synced', words)}
        with mock.patch('lyrics.read_index', return_value=index), \
                mock.patch.object(feelings.taste, 'attach_feelings'):
            self.assertEqual(feelings.fill(self.dir.name, [track], client, wiki=lambda t, a: ''), 1)
        self.assertNotIn('secret words', client.asked[0][0])

    def test_only_an_article_named_after_the_song_is_used(self):
        pages = {'search': {'query': {'search': [{'title': 'Mariya Takeuchi'}, {'title': 'Plastic Love (song)'}]}},
                 'extract': {'query': {'pages': {'1': {'extract': 'Plastic Love is a song about heartbreak.'}}}}}
        get = lambda url: pages['search'] if 'list=search' in url else pages['extract']
        self.assertEqual(feelings.wiki_article('Plastic Love (2019 Remaster)', 'Mariya Takeuchi', get=get),
                         'Plastic Love is a song about heartbreak.')
        other = lambda url: {'query': {'search': [{'title': 'Mariya Takeuchi'}]}}
        self.assertEqual(feelings.wiki_article('Plastic Love', 'Mariya Takeuchi', get=other), '')
        with mock.patch('urllib.request.urlopen', side_effect=urllib.error.URLError('offline')), \
                self.assertRaises(feelings.musicfacts.FetchError):
            feelings.wiki_article('Plastic Love', 'Mariya Takeuchi')

    def test_a_song_whose_article_could_not_be_read_is_asked_about_next_time(self):
        tracks = [{'id': f'C:\\m\\{n}.flac', 'title': n, 'artist': 'One', 'genre': 'Pop'} for n in 'abcdefgh']
        asked = []

        def down(title, artist):
            asked.append(title)
            raise feelings.musicfacts.FetchError('HTTP 503')

        self.assertEqual(feelings.fill(self.dir.name, tracks, FakeClient('unknown'), wiki=down), 0)
        self.assertEqual((feelings.read(self.dir.name), asked), ({}, list('abcde')))

    def test_turning_online_off_stops_feelings_fill(self):
        tracks = [{'id': 'C:\\m\\a.flac', 'title': 'A', 'artist': 'One', 'genre': 'Pop'},
                  {'id': 'C:\\m\\b.flac', 'title': 'B', 'artist': 'Two', 'genre': 'Pop'}]
        client = FakeClient('love')

        def wiki(title, artist):
            open(os.path.join(self.dir.name, 'no_online'), 'w').close()
            return ''

        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir.name}):
            done = feelings.fill(self.dir.name, tracks, client, wiki=wiki)
        self.assertEqual(done, 1)
        self.assertEqual(len(client.asked), 1)
        self.assertEqual(feelings.read(self.dir.name), {os.path.normcase('C:\\m\\a.flac'): 'love'})

    def test_the_reply_is_read_after_haikus_thinking_block(self):
        client = ai.Client('anthropic', 'k', 'claude-haiku-5-5')
        reply = {'stop_reason': 'end_turn', 'content': [{'type': 'thinking', 'thinking': ''},
                                                        {'type': 'text', 'text': 'love'}]}
        with mock.patch.object(ai, 'post_json', return_value=reply) as post:
            self.assertEqual(client.complete('s', 'u', max_tokens=1024, effort='medium'), 'love')
        self.assertEqual(post.call_args[0][2]['output_config'], {'effort': 'medium'})
        with mock.patch.object(ai, 'post_json', return_value={'stop_reason': 'refusal', 'content': []}):
            with self.assertRaises(ai.AiError):
                client.complete('s', 'u')

    def test_fill_keeps_locked_feelings_file_and_moves_damaged_one(self):
        path = os.path.join(self.dir.name, feelings.FILE)
        saved = {os.path.normcase('C:\\m\\kept.flac'): 'love'}
        feelings.write_json(path, saved)
        track = {'id': 'C:\\m\\new.flac', 'title': 'Song', 'artist': 'A', 'genre': 'Pop'}
        real_open = open

        def locked_open(target, *args, **kwargs):
            if isinstance(target, (str, os.PathLike)) and os.path.abspath(os.fspath(target)) == os.path.abspath(path):
                raise PermissionError('locked')
            return real_open(target, *args, **kwargs)

        with mock.patch('builtins.open', side_effect=locked_open):
            self.assertEqual(feelings.read(self.dir.name), {})
            with self.assertRaises(PermissionError):
                feelings.fill(self.dir.name, [track], FakeClient('love'), wiki=lambda t, a: '')
        self.assertEqual(feelings.read(self.dir.name), saved)

        with open(path, 'w', encoding='utf-8') as f:
            f.write('{broken')
        self.assertEqual(feelings.fill(self.dir.name, [track], FakeClient('love'), wiki=lambda t, a: ''), 1)
        with open(path + '.damaged', encoding='utf-8') as f:
            self.assertEqual(f.read(), '{broken')


class AskingAnthropic(unittest.TestCase):
    def run_main(self, **env):
        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder, **env}, clear=False), \
                mock.patch.object(ai, 'Client') as client, mock.patch.object(feelings, 'fill', return_value=0):
            if 'MIDNIGHT_AI_PROVIDER' not in env:
                os.environ.pop('MIDNIGHT_AI_PROVIDER', None)
            feelings.main(['--library'])
        return client.called

    def test_a_key_on_the_pc_alone_sends_nothing(self):
        self.assertFalse(self.run_main(ANTHROPIC_API_KEY='k'))

    def test_the_key_is_used_once_the_person_chooses_anthropic(self):
        self.assertTrue(self.run_main(ANTHROPIC_API_KEY='k', MIDNIGHT_AI_PROVIDER='anthropic'))


if __name__ == '__main__':
    unittest.main()
