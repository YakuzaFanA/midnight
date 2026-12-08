import json
import unittest

import ai
import personal

DAY = personal.DAY
NOW = 1_800_000_000


def play(track, days_ago, listened=200, duration=200):
    return {'track_id': track, 'at': NOW - days_ago * DAY, 'listened': listened, 'duration': duration}


class Notes(unittest.TestCase):
    def history(self, plays):
        return personal.History(plays, NOW)

    def test_on_repeat_this_week(self):
        h = self.history([play('C:\\a.flac', d) for d in (0.5, 1, 2, 3)])
        self.assertIn('4 times this week', h.note('c:\\A.flac', always=True))

    def test_skips_do_not_count_as_plays(self):
        h = self.history([play('a', d, listened=10) for d in (0.5, 1, 2, 3)] + [play('b', 1)])
        self.assertNotIn('this week', h.note('a', always=True) or '')

    def test_short_songs_count_after_half(self):
        self.assertTrue(personal.real_play({'listened': 20, 'duration': 30}))
        self.assertFalse(personal.real_play({'listened': 10, 'duration': 30}))

    def test_an_old_favorite_not_heard_in_months(self):
        h = self.history([play('a', d) for d in (100, 110, 120, 130, 140)])
        self.assertIn('about 3 months', h.note('a', always=True))

    def test_one_of_the_most_played(self):
        h = self.history([play('a', d) for d in (10, 12, 14, 16)] + [play('b', 9)])
        self.assertIn('most played', h.note('a', always=True))

    def test_new_to_the_listener_only_when_there_is_history(self):
        self.assertIn('never played', self.history([play('b', 1)]).note('a', always=True))
        self.assertIsNone(self.history([]).note('a', always=True))

    def test_nothing_special_gives_no_note(self):
        h = self.history([play('a', 20), play('b', 1)])
        self.assertIsNone(h.note('a', always=True))

    def test_only_some_lines_get_a_note_and_it_changes_by_day(self):
        tracks = ['song%d' % i for i in range(200)]
        h = self.history([play('other', 1)])
        share = sum(1 for t in tracks if h.note(t)) / len(tracks)
        self.assertTrue(0.3 < share < 0.7, share)
        other_day = personal.History([play('other', 1)], NOW + DAY)
        self.assertNotEqual([bool(h.note(t)) for t in tracks], [bool(other_day.note(t)) for t in tracks])


class Client:
    def __init__(self, provider):
        self.provider = provider
        self.seen = []

    def complete(self, system, user, max_tokens=0):
        self.seen.append((system, user))
        return 'You have kept this one close all week.'


class Privacy(unittest.TestCase):
    song = {'title': 'Blackbird', 'artist': 'Alter Bridge', 'genre': 'rock', 'bpm': 80}

    def test_the_local_model_gets_the_note(self):
        client = Client('local')
        ai.dj_line(client, None, self.song, 'calm', 'night', 'The listener has played this song 4 times this week.')
        system, user = client.seen[0]
        self.assertIn('personal_note', system)
        self.assertEqual(json.loads(user)['personal_note'], 'The listener has played this song 4 times this week.')

    def test_a_cloud_model_never_gets_the_note(self):
        for provider in ('gemini', 'anthropic'):
            client = Client(provider)
            ai.dj_line(client, None, self.song, 'calm', 'night', 'The listener has played this song 4 times this week.')
            system, user = client.seen[0]
            self.assertNotIn('personal_note', user)
            self.assertNotIn('this week', user)
            self.assertNotIn('personal_note', system)


if __name__ == '__main__':
    unittest.main()
