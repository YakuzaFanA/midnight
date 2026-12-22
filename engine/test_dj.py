import io
import json
import os
os.environ['MIDNIGHT_TTS_PROVIDER'] = 'gemini'
os.environ['MIDNIGHT_DJ_NO_PREFETCH'] = '1'
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from unittest import mock

import ai
import dj
import djcache
import export
import taste
from store import Store


class FakeClient:
    def __init__(self, reply='Smooth transition up next.'):
        self.reply = reply
        self.calls = []

    def complete(self, system, user, max_tokens=400):
        self.calls.append((system, user, max_tokens))
        if isinstance(self.reply, Exception):
            raise self.reply
        return self.reply


class Dj(unittest.TestCase):
    def assertLeads(self, actual, reply):
        for filler in ('Alright, ', 'Man, ', 'Yo, '):
            if actual.startswith(filler):
                actual = actual[len(filler):]
        self.assertTrue(actual.lower().startswith(reply.rstrip('.').lower()), (actual, reply))
        self.assertRegex(actual, r'(Coming up next|Playing next|Up next|Next up|Next on the radio|On deck), ')

    def setUp(self):
        # These tests cover the model-written lines; the line bank has its own tests in test_djlines.py
        writer = mock.patch.dict(os.environ, {'MIDNIGHT_DJ_WRITER': 'model'})
        writer.start()
        self.addCleanup(writer.stop)
        on_disk = mock.patch.object(taste, 'on_disk', return_value=True)
        on_disk.start()
        self.addCleanup(on_disk.stop)
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.store = Store()
        self.addCleanup(self.store.close)
        self.song_a = 'C:\\Music\\SecretFolder\\slow.flac'
        self.song_b = 'C:\\Music\\SecretFolder\\drive.flac'
        self.song_c = 'C:\\Music\\SecretFolder\\other.flac'
        self.store.upsert_track(self.song_a, title='Slow Rain', artist='Mira Vale', album='Private Album',
                                genre='ambient', bpm=70, rating=5)
        self.store.upsert_track(self.song_b, title='Overdrive', artist='Nova Lines', genre='rock', bpm=150, rating=4)
        self.store.upsert_track(self.song_c, title='Plain Song', artist='Kestrel', genre='polka', bpm=110)

    def write_file(self, name, content):
        with open(os.path.join(self.dir.name, name), 'w', encoding='utf-8') as f:
            f.write(content if isinstance(content, str) else json.dumps(content))

    def read_file(self, name):
        path = os.path.join(self.dir.name, name)
        if not os.path.exists(path):
            return None
        with open(path, encoding='utf-8') as f:
            return json.load(f)

    def write_home(self, first=None):
        rows = ['P\tMixes\tmood', 'T\tC:\\Music\\x.flac\tX\tY\t\t0\t0\t']
        if first:
            rows += ['P\tDJ\tdj', 'T\t%s\tSlow Rain\tMira Vale\tambient\t70\t200\t' % first,
                     'T\t%s\tOverdrive\tNova Lines\trock\t150\t200\t' % self.song_b]
        with open(os.path.join(self.dir.name, 'home.tsv'), 'w', encoding='utf-8', newline='') as f:
            f.write('\n'.join(rows) + '\n')

    def test_first_dj_track_reads_the_dj_list_only(self):
        self.assertIsNone(dj.first_dj_track(self.dir.name))
        self.write_home()
        self.assertIsNone(dj.first_dj_track(self.dir.name))
        self.write_home(self.song_a)
        self.assertEqual(dj.first_dj_track(self.dir.name), self.song_a)

    def test_prewarm_prepares_the_first_dj_song_with_audio_and_leaves_the_counter_alone(self):
        self.write_home(self.song_a)
        seen = []

        def speak(text, out, voice):
            seen.append((text, voice))
            return out
        entry = dj.prewarm(self.store, self.dir.name, FakeClient('A quiet start.'), tts=speak, now=500, hour=21)
        self.assertEqual(entry['path'], self.song_a)
        self.assertTrue(entry['text'].startswith('A quiet start'))
        self.assertEqual(entry['audio'], os.path.join(self.dir.name, 'dj_voice.wav'))
        self.assertEqual(self.read_file('dj_line.json'), entry)
        self.assertEqual(len(seen), 1)
        self.assertIsNone(self.read_file('dj_state.json'))

    def test_prewarm_keeps_a_ready_line_and_skips_without_a_dj_list_or_client(self):
        self.write_home(self.song_a)
        wav = os.path.join(self.dir.name, 'dj_voice.wav')
        with open(wav, 'wb') as f:
            f.write(b'RIFF')
        self.write_file('dj_line.json', {'id': 4, 'text': 'Ready.', 'path': self.song_a.lower(), 'audio': wav, 'at': 1})
        client = FakeClient('Should not be asked.')
        self.assertEqual(dj.prewarm(self.store, self.dir.name, client)['id'], 4)
        self.assertEqual(client.calls, [])
        self.write_home()
        self.assertIsNone(dj.prewarm(self.store, self.dir.name, client))
        self.write_home(self.song_a)
        self.assertIsNone(dj.prewarm(self.store, self.dir.name, None))

    def test_prewarm_command_always_leaves_the_ready_marker_so_the_dj_unlocks(self):
        self.write_home(self.song_a)
        env = {k: v for k, v in os.environ.items() if k not in ('GEMINI_API_KEY', 'ANTHROPIC_API_KEY')}
        env['MIDNIGHT_DIR'] = self.dir.name
        env['MIDNIGHT_AI_PROVIDER'] = 'cloud'
        self.assertFalse(os.path.exists(os.path.join(self.dir.name, 'dj_ready')))
        with mock.patch.dict(os.environ, env, clear=True), mock.patch.object(sys, 'argv', ['dj.py', '--prewarm']):
            dj.main()
        self.assertTrue(os.path.exists(os.path.join(self.dir.name, 'dj_ready')))
        self.assertIsNone(self.read_file('dj_line.json'))

    def test_release_command_frees_the_models_and_records_the_next_opening(self):
        for made, stops in ((None, 1), ({'path': 'x'}, 0)):
            with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir.name}), \
                    mock.patch.object(sys, 'argv', ['dj.py', '--release']), \
                    mock.patch('ai.unload_local_model', return_value=True) as unload, \
                    mock.patch('tts.stop_local_server', return_value=True) as stop, \
                    mock.patch.object(dj, 'prepare_opening', return_value=made) as prepare:
                self.assertIsNone(dj.main())
            unload.assert_called_once_with()
            prepare.assert_called_once()
            self.assertEqual(prepare.call_args[0][1], self.dir.name)
            # Nothing recorded: the voice is freed at once; an opening recorded: the voice frees itself when idle
            self.assertEqual(stop.call_count, stops)

    def test_pressing_dj_uses_the_recorded_opening_without_picking_a_new_set(self):
        self.write_home(self.song_a)
        entry = {'id': 3, 'text': 'Ready opening.', 'path': self.song_a}
        with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.dir.name}), \
                mock.patch.object(sys, 'argv', ['dj.py', '--prewarm']), \
                mock.patch.object(dj, 'take_opening', return_value=entry), \
                mock.patch.object(dj, 'fresh_set') as fresh, mock.patch.object(dj, 'prewarm') as prewarm, \
                mock.patch.object(dj, 'prefetch', return_value=0):
            dj.main()
        fresh.assert_not_called()
        prewarm.assert_not_called()
        self.assertTrue(os.path.exists(os.path.join(self.dir.name, dj.READY_FILE)))

    def test_prewarm_still_writes_the_line_when_the_voice_fails(self):
        self.write_home(self.song_a)

        def broken(text, out, voice):
            raise dj.ai.AiError('down')
        entry = dj.prewarm(self.store, self.dir.name, FakeClient('A quiet start.'), tts=broken)
        self.assertNotIn('audio', entry)
        self.assertEqual(self.read_file('dj_line.json')['path'], self.song_a)

    def test_speaks_on_first_start_then_only_on_every_nth(self):
        client = FakeClient('Into the next one.')
        results = [dj.run(self.store, self.dir.name, self.song_a, client, now=1000 + i * 200, hour=10) for i in range(7)]
        self.assertEqual([r is not None for r in results], [True, False, False, True, False, False, True])
        self.assertEqual(len(client.calls), 3)

        with tempfile.TemporaryDirectory() as folder:
            with open(os.path.join(folder, 'dj.json'), 'w', encoding='utf-8') as f:
                json.dump({'every': 2, 'min_gap_seconds': 0}, f)
            c2 = FakeClient('Every two.')
            r2 = [dj.run(self.store, folder, self.song_a, c2, now=i, hour=10) for i in range(5)]
            self.assertEqual([r is not None for r in r2], [True, False, True, False, True])

    def test_respects_min_gap_seconds(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 90})
        client = FakeClient('Night spin.')
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, client, now=0, hour=20), 'Night spin.')
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_b, client, now=89, hour=20))
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_b, client, now=90, hour=20), 'Night spin.')
        self.assertEqual(len(client.calls), 2)

    def test_disabled_by_dj_json_and_by_dj_off(self):
        client = FakeClient('Should not speak.')
        self.write_file('dj.json', {'enabled': False})
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_a, client, now=100, hour=10))
        self.assertEqual(client.calls, [])
        self.assertIsNone(self.read_file('dj_line.json'))
        self.assertIsNone(self.read_file('dj_state.json'))

        self.write_file('dj.json', {'enabled': True})
        self.write_file('dj_off', '')
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_a, client, now=200, hour=10))
        self.assertEqual(client.calls, [])
        self.assertIsNone(self.read_file('dj_state.json'))

        os.remove(os.path.join(self.dir.name, 'dj_off'))
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, client, now=300, hour=10), 'Should not speak.')

    def test_no_client_writes_nothing_and_still_counts(self):
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_a, None, now=100, hour=10))
        self.assertIsNone(self.read_file('dj_line.json'))
        self.assertEqual(self.read_file('dj_state.json'), {'count': 1, 'last_spoken': None})

        client = FakeClient('Fourth song.')
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_b, client, now=110, hour=10))
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_a, client, now=120, hour=10))
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_b, client, now=130, hour=10), 'Fourth song.')
        self.assertEqual(self.read_file('dj_state.json'), {'count': 4, 'last_spoken': 130})

    def test_empty_model_reply_and_ai_error_do_not_write_or_advance_spoken_time(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 90})
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, FakeClient('First.'), now=100, hour=10), 'First.')
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_b, FakeClient('   '), now=200, hour=10))
        self.assertLeads(self.read_file('dj_line.json')['text'], 'First.')
        self.assertEqual(self.read_file('dj_state.json'), {'count': 2, 'last_spoken': 100})

        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_a, FakeClient(ai.AiError('down')), now=210, hour=10))
        self.assertEqual(self.read_file('dj_state.json'), {'count': 3, 'last_spoken': 100})

        self.assertLeads(dj.run(self.store, self.dir.name, self.song_b, FakeClient('Recovered.'), now=220, hour=10), 'Recovered.')
        self.assertEqual(self.read_file('dj_state.json'), {'count': 4, 'last_spoken': 220})

    def test_line_file_has_increasing_ids_across_calls(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0})
        for n in range(1, 4):
            line = dj.run(self.store, self.dir.name, self.song_a, FakeClient(f'Line {n}'), now=100 + n, hour=14)
            self.assertLeads(line, f'Line {n}')
            saved = self.read_file('dj_line.json')
            self.assertLeads(saved.pop('text'), f'Line {n}')
            self.assertEqual(saved, {'id': n, 'path': self.song_a, 'at': 100 + n})

    def test_invalid_or_missing_settings_and_state_fall_back_to_defaults(self):
        for broken in ('{broken', '[]', json.dumps({'enabled': 'no', 'every': 0, 'min_gap_seconds': -5}),
                       json.dumps({'every': True, 'min_gap_seconds': 'bad'})):
            with tempfile.TemporaryDirectory() as folder:
                with open(os.path.join(folder, 'dj.json'), 'w', encoding='utf-8') as f:
                    f.write(broken)
                with open(os.path.join(folder, 'dj_state.json'), 'w', encoding='utf-8') as f:
                    f.write('{corrupt')
                with open(os.path.join(folder, 'dj_line.json'), 'w', encoding='utf-8') as f:
                    f.write('[]')
                client = FakeClient('Defaulted.')
                self.assertLeads(dj.run(self.store, folder, self.song_a, client, now=100, hour=9), 'Defaulted.')
                self.assertIsNone(dj.run(self.store, folder, self.song_b, client, now=200, hour=9))
                self.assertIsNone(dj.run(self.store, folder, self.song_a, client, now=300, hour=9))
                self.assertLeads(dj.run(self.store, folder, self.song_b, client, now=400, hour=9), 'Defaulted.')
                with open(os.path.join(folder, 'dj_line.json'), encoding='utf-8') as f:
                    self.assertEqual(json.load(f)['id'], 2)

    def test_unknown_path_skipped(self):
        client = FakeClient('Hi')
        self.assertIsNone(dj.run(self.store, self.dir.name, 'C:\\Music\\unknown.flac', client, now=100, hour=10))
        self.assertEqual(client.calls, [])
        self.assertIsNone(self.read_file('dj_state.json'))
        self.assertIsNone(self.read_file('dj_line.json'))
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, client, now=101, hour=10), 'Hi')

    def test_previous_song_is_latest_different_play_or_none(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0})
        client = FakeClient('Hi')
        dj.run(self.store, self.dir.name, self.song_a, client, now=10, hour=10)
        self.assertEqual(json.loads(client.calls[-1][1])['just_played'], {})

        self.store.record_play(self.song_a, 180, 200, at=10)
        dj.run(self.store, self.dir.name, self.song_a, client, now=20, hour=10)
        self.assertEqual(json.loads(client.calls[-1][1])['just_played'], {})

        self.store.record_play(self.song_b, 180, 200, at=20)
        self.store.record_play(self.song_c, 180, 200, at=20)
        self.store.record_play(self.song_a, 180, 200, at=30)
        dj.run(self.store, self.dir.name, self.song_a, client, now=40, hour=10)
        self.assertEqual(json.loads(client.calls[-1][1])['just_played']['title'], 'Plain Song')

    def test_paths_and_ratings_never_reach_client(self):
        self.store.record_play(self.song_b, 200, 200, at=50)
        client = FakeClient('Clean line.')
        dj.run(self.store, self.dir.name, self.song_a, client, now=100, hour=10)
        system, user, _ = client.calls[0]
        combined = system + '\n' + user
        for forbidden in ('SecretFolder', 'slow.flac', 'drive.flac', 'rating', 'Private Album', 'C:\\Music'):
            self.assertNotIn(forbidden, combined)
        payload = json.loads(user)
        self.assertEqual(payload['just_played'], {'title': 'Overdrive', 'artist': 'Nova Lines', 'genre': 'rock', 'bpm': 150})
        self.assertEqual(payload['up_next'], {'title': 'Slow Rain', 'artist': 'Mira Vale', 'genre': 'ambient', 'bpm': 70})

    def test_mood_and_time_of_day(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0})
        self.store.upsert_track('stored', title='Tagged', genre='rock', bpm=150, mood='focus')
        client = FakeClient('Ok')
        dj.run(self.store, self.dir.name, self.song_a, client, now=1, hour=8)
        dj.run(self.store, self.dir.name, self.song_b, client, now=2, hour=14)
        dj.run(self.store, self.dir.name, self.song_c, client, now=3, hour=20)
        dj.run(self.store, self.dir.name, 'stored', client, now=4, hour=2)
        sent = [json.loads(user) for _, user, _ in client.calls]
        self.assertEqual([(p['mood'], p['time_of_day']) for p in sent], [
            ('calm', 'morning'),
            ('energetic', 'afternoon'),
            ('neutral', 'evening'),
            ('focus', 'late night'),
        ])
        self.assertEqual([dj.time_of_day(h) for h in (0, 4, 5, 11, 12, 17, 18, 21, 22, 23)], [
            'late night', 'late night', 'morning', 'morning', 'afternoon',
            'afternoon', 'evening', 'evening', 'late night', 'late night',
        ])
        with tempfile.TemporaryDirectory() as folder:
            self.assertLeads(dj.run(self.store, folder, self.song_a, FakeClient('Default clock')), 'Default clock')
            with open(os.path.join(folder, 'dj_line.json'), encoding='utf-8') as f:
                self.assertIsInstance(json.load(f)['at'], float)

    def test_atomic_write_leaves_no_temp_file_and_keeps_old_on_failure(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0})
        dj.run(self.store, self.dir.name, self.song_a, FakeClient('Original'), now=10, hour=10)
        self.assertEqual(sorted(os.listdir(self.dir.name)), ['dj.json', 'dj_line.json', 'dj_state.json'])

        with mock.patch('dj.os.replace', side_effect=OSError('disk full')):
            with self.assertRaises(OSError):
                dj.run(self.store, self.dir.name, self.song_b, FakeClient('Broken'), now=20, hour=10)
        self.assertLeads(self.read_file('dj_line.json')['text'], 'Original')
        self.assertEqual(sorted(os.listdir(self.dir.name)), ['dj.json', 'dj_line.json', 'dj_state.json'])

    def test_main_exits_zero_without_key_and_never_prints_key(self):
        db_store = Store(os.path.join(self.dir.name, 'taste.db'))
        db_store.upsert_track(self.song_a, title='Slow Rain', artist='Mira Vale', genre='ambient', bpm=70)
        db_store.close()

        env = {k: v for k, v in os.environ.items() if k not in ('GEMINI_API_KEY', 'ANTHROPIC_API_KEY', 'MIDNIGHT_AI_MODEL')}
        env['MIDNIGHT_DIR'] = self.dir.name
        env['MIDNIGHT_AI_PROVIDER'] = 'cloud'

        with mock.patch.dict(os.environ, env, clear=True), mock.patch.object(sys, 'argv', ['dj.py']):
            dj.main()

        with mock.patch.dict(os.environ, env, clear=True), mock.patch.object(sys, 'argv', ['dj.py', self.song_a]):
            dj.main()
        self.assertEqual(self.read_file('dj_state.json')['count'], 1)
        self.assertIsNone(self.read_file('dj_line.json'))

        done = subprocess.run([sys.executable, os.path.join(os.path.dirname(__file__), 'dj.py'), self.song_a],
                              env=env, capture_output=True, text=True)
        self.assertEqual(done.returncode, 0)
        self.assertEqual((done.stdout, done.stderr), ('', ''))
        self.assertEqual(self.read_file('dj_state.json')['count'], 2)

        secret = 'SUPER_SECRET_KEY_12345'
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.dict(os.environ, {**env, 'GEMINI_API_KEY': secret}, clear=True), \
                mock.patch.object(sys, 'argv', ['dj.py', self.song_a]), \
                mock.patch('ai.Client.complete', side_effect=ai.AiError(secret)), \
                redirect_stdout(out), redirect_stderr(err):
            dj.main()
        self.assertNotIn(secret, out.getvalue() + err.getvalue())

    def test_tts_adds_audio_field_only_on_success_and_passes_voice(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0})
        seen = []

        def ok_tts(text, out_path, voice):
            seen.append((text, out_path, voice))
            with open(out_path, 'wb') as f:
                f.write(b'RIFF')
            return out_path

        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, FakeClient('Hello.'),
                                now=10, hour=10, tts=ok_tts), 'Hello.')
        expected_wav = os.path.join(self.dir.name, 'dj_voice.wav')
        self.assertEqual([(s[0].startswith('Hello'), s[1], s[2]) for s in seen], [(True, expected_wav, 'Kore')])
        self.assertEqual(self.read_file('dj_line.json')['audio'], expected_wav)

        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0, 'voice': 'Puck'})
        dj.run(self.store, self.dir.name, self.song_b, FakeClient('Next up.'), now=20, hour=10, tts=ok_tts)
        self.assertEqual(seen[-1][2], 'Puck')

        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0, 'voice': ''})
        dj.run(self.store, self.dir.name, self.song_b, FakeClient('Fallback voice.'), now=25, hour=10, tts=ok_tts)
        self.assertEqual(seen[-1][2], 'Kore')

        def none_tts(text, out_path, voice):
            return None

        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, FakeClient('No key.'),
                                now=30, hour=10, tts=none_tts), 'No key.')
        self.assertNotIn('audio', self.read_file('dj_line.json'))
        self.assertLeads(self.read_file('dj_line.json')['text'], 'No key.')

        def failing_tts(text, out_path, voice):
            raise ai.AiError('tts down')

        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, FakeClient('SAPI fallback.'),
                                now=40, hour=10, tts=failing_tts), 'SAPI fallback.')
        self.assertNotIn('audio', self.read_file('dj_line.json'))
        self.assertEqual(self.read_file('dj_state.json'), {'count': 5, 'last_spoken': 40})

    def test_prev_argument_and_cli_passing(self):
        self.write_file('dj.json', {'every': 1, 'min_gap_seconds': 0})
        client = FakeClient('From slow to drive.')
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_b, client, now=10, hour=20, prev=self.song_a),
                         'From slow to drive.')
        user = client.calls[-1][1]
        for forbidden in ('SecretFolder', 'slow.flac', 'Private Album', 'rating'):
            self.assertNotIn(forbidden, user)
        payload = json.loads(user)
        self.assertEqual(payload['just_played'],
                         {'title': 'Slow Rain', 'artist': 'Mira Vale', 'genre': 'ambient', 'bpm': 70})
        self.assertEqual(payload['up_next']['title'], 'Overdrive')

        # prev equal to upcoming path yields empty just_played
        self.store.record_play(self.song_c, 180, 200, at=5)
        dj.run(self.store, self.dir.name, self.song_b, client, now=20, hour=20, prev=self.song_b)
        self.assertEqual(json.loads(client.calls[-1][1])['just_played'], {})

        # CLI --prev handling and tts hookup
        db_store = Store(os.path.join(self.dir.name, 'taste.db'))
        db_store.upsert_track(self.song_a, title='Slow Rain', artist='Mira Vale', genre='ambient', bpm=70)
        db_store.upsert_track(self.song_b, title='Overdrive', artist='Nova Lines', genre='rock', bpm=150)
        db_store.close()
        env = {k: v for k, v in os.environ.items() if k not in ('ANTHROPIC_API_KEY', 'MIDNIGHT_AI_MODEL')}
        env['MIDNIGHT_DIR'] = self.dir.name
        env['MIDNIGHT_AI_PROVIDER'] = 'cloud'
        env['MIDNIGHT_DJ_WRITER'] = 'model'
        env['GEMINI_API_KEY'] = 'k'
        fake_wav = os.path.join(self.dir.name, 'dj_voice.wav')
        with mock.patch.dict(os.environ, env, clear=True), \
                mock.patch.object(sys, 'argv', ['dj.py', self.song_b, '--prev', self.song_a]), \
                mock.patch('ai.Client.complete', return_value='CLI intro.') as complete_mock, \
                mock.patch('tts.synthesize', return_value=fake_wav) as tts_mock:
            dj.main()
        self.assertEqual(json.loads(complete_mock.call_args[0][1])['just_played']['title'], 'Slow Rain')
        self.assertRegex(tts_mock.call_args[0][0], r'^(?:(?:Alright|Man|Yo), )?CLI intro')
        self.assertEqual(tts_mock.call_args[0][1:], (fake_wav, 'Kore'))
        tts_mock.assert_called_once()
        self.assertEqual(self.read_file('dj_line.json')['audio'], fake_wav)

    def test_set_mode_speaks_before_every_song(self):
        self.write_file('dj.json', {'every': 3, 'min_gap_seconds': 300})
        self.write_file('dj_set', '')
        client = FakeClient('Set intro.')
        results = [dj.run(self.store, self.dir.name, path, client, now=100 + i, hour=19)
                   for i, path in enumerate((self.song_a, self.song_b, self.song_c))]
        self.assertEqual([r is not None for r in results], [True, True, True])
        self.assertEqual(self.read_file('dj_state.json'), {'count': 3, 'last_spoken': 102})

        # dj_off still overrides set mode
        self.write_file('dj_off', '')
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_b, client, now=104, hour=19))
        os.remove(os.path.join(self.dir.name, 'dj_off'))

        # Clearing dj_set restores min_gap_seconds (even when count=4 is due for every=3) and every
        os.remove(os.path.join(self.dir.name, 'dj_set'))
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_b, client, now=110, hour=19))
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_c, client, now=500, hour=19))
        self.assertIsNone(dj.run(self.store, self.dir.name, self.song_a, client, now=550, hour=19))
        self.assertLeads(dj.run(self.store, self.dir.name, self.song_a, client, now=600, hour=19), 'Set intro.')

    def test_skipping_ahead_before_the_intro_is_ready_waits_for_the_voice_instead_of_staying_silent(self):
        self.write_file('dj.json', {'every': 3, 'min_gap_seconds': 300})
        self.write_file('dj_set', '')
        wav = os.path.join(self.dir.name, 'ready.wav')
        open(wav, 'wb').close()
        self.assertTrue(djcache.acquire_lock(self.dir.name))        # the prefetcher is busy making the intros

        def voice_finishes(_seconds):
            djcache.put(self.dir.name, self.song_b, 'Ready intro.', wav)
        with mock.patch.object(djcache.time, 'sleep', side_effect=voice_finishes):
            line = dj.run(self.store, self.dir.name, self.song_b, FakeClient('Fresh words.'), now=100, hour=19,
                          tts=lambda text, out, voice: None)    # the live voice is busy too
        self.assertEqual(line, 'Ready intro.')
        self.assertEqual(self.read_file('dj_line.json')['audio'], wav)

    def test_midnight_talks_every_second_or_third_song_of_a_set(self):
        order = [f'C:\\Music\\{i}.flac' for i in range(13)]
        self.assertEqual([i for i, p in enumerate(order) if dj.talks_on(order, p)], [0, 2, 5, 7, 10, 12])
        self.assertTrue(dj.talks_on(order, 'C:\\Music\\elsewhere.flac'))  # not in the planned set: as before
        self.assertEqual(dj.song_before(order, order[5]), order[4])
        self.assertIsNone(dj.song_before(order, order[0]))

    def test_a_quiet_song_of_the_set_still_readies_the_next_intro(self):
        self.write_file('dj_set', '')
        with mock.patch.object(dj, 'talks_on', return_value=False), \
                mock.patch.object(dj, 'write_next') as write_next:
            self.assertIsNone(dj.run(self.store, self.dir.name, self.song_b, FakeClient('x'), now=100, hour=19))
        write_next.assert_called_once_with(self.dir.name, self.song_b)

    def _seed_library(self, store, count=45, now=1_000_000_000):
        day = 86400
        per = count // 3
        for i in range(per):
            tid = f'C:\\Music\\fav_{i}.flac'
            store.upsert_track(tid, title=f'Fav {i}', artist=f'FavArtist{i % 8}', genre='folk', bpm=85, duration=200)
            for _ in range(3):
                store.record_play(tid, 195, 200, now - day)
        for i in range(per):
            tid = f'C:\\Music\\en_{i}.flac'
            store.upsert_track(tid, title=f'Energy {i}', artist=f'MoodArtist{i % 8}', genre='electronic', bpm=132, duration=200)
            store.record_play(tid, 120, 200, now - 20 * day)
        for i in range(count - 2 * per):
            tid = f'C:\\Music\\disc_{i}.flac'
            store.upsert_track(tid, title=f'Disc {i}', artist=f'DiscArtist{i % 8}', genre='folk', bpm=85, duration=200)

    def _speak_to_file(self, said):
        bank = mock.patch.dict(os.environ, {'MIDNIGHT_DJ_WRITER': ''})   # the opening comes from the line bank
        bank.start()
        self.addCleanup(bank.stop)

        def speak(text, out):
            said.append(text)
            with open(out, 'wb') as f:
                f.write(b'RIFF-opening')
            return out
        return speak

    def test_the_next_opening_is_recorded_ahead_and_starts_the_dj_at_once(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=45)
        said = []
        made = dj.prepare_opening(s, self.dir.name, None, now=1_000_000_000, speak=self._speak_to_file(said), hour=21)
        self.assertIsNotNone(made)
        first = dj.first_dj_track(self.dir.name)
        self.assertEqual(made['path'], first)                           # the new set's first song
        self.assertIn('Midnight', said[0])                              # a session opening
        self.assertFalse(os.path.exists(os.path.join(self.dir.name, dj.PREPARE_LOCK)))
        # Turning the DJ off again keeps the ready opening instead of using the graphics card again
        again = dj.prepare_opening(s, self.dir.name, None, now=1_000_000_100, speak=self._speak_to_file(said), hour=21)
        self.assertEqual((again['text'], len(said)), (made['text'], 1))
        # Pressing DJ: the opening becomes the line at once, with its own copy of the audio, and is used up
        self.write_file(dj.LINE_FILE, json.dumps({'id': 6}))
        line = dj.take_opening(self.dir.name, now=1_000_000_200)
        self.assertEqual((line['id'], line['text'], line['path']), (7, made['text'], first))
        with open(line['audio'], 'rb') as f:
            self.assertEqual(f.read(), b'RIFF-opening')
        self.assertEqual(self.read_file(dj.LINE_FILE)['id'], 7)
        self.assertIsNone(dj.take_opening(self.dir.name, now=1_000_000_300))   # used up

    def test_starting_the_set_always_says_the_opening_never_a_cached_link(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=45)
        said = []
        made = dj.prepare_opening(s, self.dir.name, None, now=1_000_000_000, speak=self._speak_to_file(said), hour=21)
        first = dj.first_dj_track(self.dir.name)
        open(os.path.join(self.dir.name, dj.SET_FILE), 'w').close()
        # A link intro cached for the first song (as if the list had wrapped around) must not be used at the start
        wav = djcache.audio_file(self.dir.name, first)
        os.makedirs(os.path.dirname(wav), exist_ok=True)
        with open(wav, 'wb') as f:
            f.write(b'RIFF')
        djcache.put(self.dir.name, first, 'Next up, a link line.', wav)
        line = dj.run(s, self.dir.name, first, None, now=1_000_000_050, hour=21)
        self.assertEqual(line, made['text'])                                   # the recorded opening
        self.assertEqual(self.read_file(dj.LINE_FILE)['text'], made['text'])
        # Without a recorded opening, the start still gets a (new) opening, not the cached link
        line = dj.run(s, self.dir.name, first, None, now=1_000_000_100, hour=21)
        self.assertIn('Midnight', line)
        # Later in the set (a previous song given), the same song is an ordinary link
        later = dj.run(s, self.dir.name, first, None, now=1_000_000_200, hour=21,
                       prev=export.current_dj_set(os.path.join(self.dir.name, dj.HOME_FILE))[3])
        self.assertNotIn('Midnight', later or '')

    def test_the_stock_never_makes_a_link_intro_for_the_sets_first_song(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=15)
        self._speak_to_file([])
        dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=21)
        order = export.current_dj_set(os.path.join(self.dir.name, dj.HOME_FILE))
        def speak(text, out):
            with open(out, 'wb') as f:   # closed at once: a left-open file warns and holds the name on Windows
                f.write(b'R')
            return out
        made = dj.prefetch(s, self.dir.name, None, order[-3], speak=speak, hour=21)
        self.assertGreater(made, 0)
        self.assertIsNone(djcache.get(self.dir.name, order[0]))           # wrapped past the start: skipped
        self.assertIsNotNone(djcache.get(self.dir.name, order[2]))        # the first talking slot after the opening

    def test_the_first_intros_are_recorded_with_the_opening_while_the_dj_is_off(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=45)
        said = []
        made = dj.prepare_opening(s, self.dir.name, None, now=1_000_000_000, speak=self._speak_to_file(said), hour=21)
        open(os.path.join(self.dir.name, dj.OFF_FILE), 'w').close()
        order = export.current_dj_set(os.path.join(self.dir.name, dj.HOME_FILE))

        def speak(text, out):
            with open(out, 'wb') as f:
                f.write(b'RIFF')
            return out
        self.assertEqual(dj.prefetch(s, self.dir.name, None, made['path'], speak=speak, hour=21), 0)  # normally not while off
        self.assertEqual(dj.prefetch(s, self.dir.name, None, made['path'], speak=speak, hour=21,
                                     limit=dj.OPENING_STOCK, while_off=True), dj.OPENING_STOCK)
        slots = [p for p in order[1:] if dj.talks_on(order, p)]
        for path in slots[:dj.OPENING_STOCK]:
            self.assertIsNotNone(djcache.get(self.dir.name, path))
        self.assertIsNone(djcache.get(self.dir.name, order[1]))   # he talks every 2-3 songs: not right after the opening
        self.assertFalse(os.path.exists(os.path.join(self.dir.name, dj.NEXT_FILE)))   # the opening takes the next id
        self.write_file(dj.LINE_FILE, json.dumps({'id': 8}))
        opening = dj.take_opening(self.dir.name, now=1_000_000_100)
        self.assertIsNone(dj.write_next(self.dir.name, order[0]))    # the song after the opening has no intro
        ready = dj.write_next(self.dir.name, order[1])
        self.assertEqual((opening['id'], ready['id'], ready['path']), (9, 10, order[2]))

    def test_a_stale_or_mismatched_opening_is_not_used(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=45)
        made = dj.prepare_opening(s, self.dir.name, None, now=1_000_000_000, speak=self._speak_to_file([]), hour=21)
        self.assertIsNone(dj.take_opening(self.dir.name, now=1_000_000_000 + dj.OPENING_MAX_AGE + 1))  # too old
        dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=21)             # the DJ list changed since
        self.assertNotEqual(dj.first_dj_track(self.dir.name), made['path'])
        self.assertIsNone(dj.take_opening(self.dir.name, now=1_000_000_010))

    def test_no_opening_when_the_voice_fails_or_the_dj_is_disabled(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=45)
        self._speak_to_file([])
        self.assertIsNone(dj.prepare_opening(s, self.dir.name, None, now=1_000_000_000, speak=lambda t, o: None, hour=21))
        self.assertFalse(os.path.exists(os.path.join(self.dir.name, dj.OPENING_FILE)))
        self.write_file(dj.SETTINGS_FILE, json.dumps({'enabled': False}))
        self.assertIsNone(dj.prepare_opening(s, self.dir.name, None, now=1_000_000_000, speak=self._speak_to_file([]), hour=21))

    def test_fresh_set_rotates_songs_and_avoids_recent(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=90)
        first = dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=14)
        second = dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=14)
        self.assertEqual(len(first), 90)  # a set long enough to take the whole of this library
        self.assertEqual(len(second), 90)
        self.assertNotEqual(first[0], second[0])
        # what was just heard goes to the back of the next set
        self.assertTrue(set(first[:30]).isdisjoint(second[:30]))

    def test_fresh_set_small_library_fills_set_and_empty_keeps_home_tsv(self):
        empty = Store()
        self.addCleanup(empty.close)
        home_path = os.path.join(self.dir.name, 'home.tsv')
        original = b'P\tMixes\tmood\r\nT\tC:\\Music\\x.flac\tX\tY\t\t0\t0\t\r\n'
        with open(home_path, 'wb') as f:
            f.write(original)
        self.assertEqual(dj.fresh_set(empty, self.dir.name, now=1_000_000_000, hour=14), [])
        with open(home_path, 'rb') as f:
            self.assertEqual(f.read(), original)

        small = Store()
        self.addCleanup(small.close)
        for i in range(6):
            small.upsert_track(f'C:\\Music\\tiny_{i}.flac', title=f'Tiny {i}', artist=f'TinyArt{i}', genre='ambient', bpm=80, duration=200)
        expected_ids = {f'C:\\Music\\tiny_{i}.flac' for i in range(6)}
        first = dj.fresh_set(small, self.dir.name, now=1_000_000_000, hour=14)
        second = dj.fresh_set(small, self.dir.name, now=1_000_000_000, hour=14)
        self.assertEqual(len(first), 6)
        self.assertEqual(set(first), expected_ids)
        self.assertEqual(len(second), 6)
        self.assertEqual(set(second), expected_ids)

        medium = Store()
        self.addCleanup(medium.close)
        self._seed_library(medium, count=15)
        m1 = dj.fresh_set(medium, self.dir.name, now=1_000_000_000, hour=14)
        m2 = dj.fresh_set(medium, self.dir.name, now=1_000_000_000, hour=14)
        self.assertEqual(len(m1), 15)
        self.assertEqual(len(m2), 15)
        self.assertNotEqual(m1[0], m2[0])

    def test_fresh_set_replaces_only_dj_block_byte_for_byte_and_adds_when_missing(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=36)
        home_path = os.path.join(self.dir.name, 'home.tsv')
        before_bytes = b'P\tMorning Calm\tmood\tCalm\r\nT\tC:\\Music\\keep_a.flac\tKeep A\tArtA\tambient\t70\t180\t\r\n'
        old_dj_bytes = b'P\tDJ\tdj\r\nT\tC:\\Music\\stale.flac\tStale\tOld\trock\t120\t200\t\r\n'
        after_bytes = (
            b'P\tYour songs\tlibrary\r\n'
            b'T\tC:\\Music\\keep_b.flac\tKeep B\tArtB\tfolk\t90\t210\tcover.jpg\r\n'
        )
        with open(home_path, 'wb') as f:
            f.write(before_bytes + old_dj_bytes + after_bytes)

        picked = dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=14)
        self.assertEqual(len(picked), 36)  # the whole library: it is smaller than a set
        self.assertEqual(export.current_dj_set(home_path), picked)
        with open(home_path, 'rb') as f:
            raw = f.read()
        self.assertTrue(raw.startswith(before_bytes))
        self.assertTrue(raw.endswith(after_bytes))
        middle = raw[len(before_bytes):len(raw) - len(after_bytes)].decode('utf-8')
        mid_lines = middle.splitlines()
        self.assertEqual(mid_lines[0], 'P\tDJ\tdj')
        self.assertEqual([line.split('\t')[1] for line in mid_lines[1:]], picked)
        self.assertTrue(all(len(line.split('\t')) == 9 for line in mid_lines[1:]))
        self.assertFalse(any(name.endswith('.tmp') for name in os.listdir(self.dir.name)))

        # When no DJ block exists, add it at the top of the mixes and preserve all existing lines byte-for-byte
        with open(home_path, 'wb') as f:
            f.write(before_bytes + after_bytes)
        picked2 = dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=14)
        self.assertEqual(export.current_dj_set(home_path), picked2)
        with open(home_path, 'rb') as f:
            raw2 = f.read()
        self.assertTrue(raw2.startswith(b'P\tDJ\tdj\r\n'))
        self.assertTrue(raw2.endswith(before_bytes + after_bytes))

    def test_fresh_set_remembers_three_whole_sets_and_recovers_from_corrupt_sessions(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=200)
        self.write_file('dj_sessions.json', '{corrupt')
        sets = [dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=14) for _ in range(5)]
        saved = self.read_file('dj_sessions.json')
        self.assertEqual(saved['session'], 5)
        self.assertEqual(len(saved['recent']), 90)
        expected_recent = [p for subset in sets[-3:] for p in subset[:30]]
        self.assertEqual(saved['recent'], expected_recent)

    def test_fresh_set_prunes_stale_cache_entries_only(self):
        s = Store()
        self.addCleanup(s.close)
        self._seed_library(s, count=15)
        kept = 'C:\\Music\\fav_0.flac'
        stale = 'C:\\Music\\not_in_set.flac'
        for song in (kept, stale):
            wav = djcache.audio_file(self.dir.name, song)
            os.makedirs(os.path.dirname(wav), exist_ok=True)
            with open(wav, 'wb') as f:
                f.write(b'RIFF')
            djcache.put(self.dir.name, song, 'Cached line.', wav)

        picked = dj.fresh_set(s, self.dir.name, now=1_000_000_000, hour=14)
        self.assertIn(kept, picked)
        self.assertNotIn(stale, picked)
        self.assertIsNotNone(djcache.get(self.dir.name, kept))
        self.assertIsNone(djcache.get(self.dir.name, stale))

    def test_prewarm_cli_calls_fresh_set_before_prewarm_and_writes_ready_on_failure(self):
        db_store = Store(os.path.join(self.dir.name, 'taste.db'))
        self._seed_library(db_store, count=15)
        db_store.close()
        stale_first = 'C:\\Music\\stale_first.flac'
        self.write_home(stale_first)

        env = {k: v for k, v in os.environ.items() if k not in ('ANTHROPIC_API_KEY', 'MIDNIGHT_AI_MODEL')}
        env['MIDNIGHT_DIR'] = self.dir.name
        env['MIDNIGHT_AI_PROVIDER'] = 'cloud'
        env['GEMINI_API_KEY'] = 'k'

        events = []
        orig_fresh = dj.fresh_set
        orig_prewarm = dj.prewarm
        orig_write_json = dj.write_json

        def spy_fresh(store, folder, *a, **kw):
            events.append(('fresh_set', dj.first_dj_track(folder)))
            res = orig_fresh(store, folder, *a, **kw)
            events.append(('fresh_set_done', res[0] if res else None))
            return res

        def spy_prewarm(store, folder, client, *a, **kw):
            events.append(('prewarm', dj.first_dj_track(folder)))
            return orig_prewarm(store, folder, client, *a, **kw)

        def spy_write_json(path, data):
            if os.path.basename(path) == dj.READY_FILE:
                events.append(('ready', os.path.basename(path)))
            return orig_write_json(path, data)

        def spy_prefetch(store, folder, client, after_path, *a, **kw):
            events.append(('prefetch', after_path))
            return 0

        fake_wav = os.path.join(self.dir.name, 'dj_voice.wav')
        with mock.patch.dict(os.environ, env, clear=True), \
                mock.patch.object(sys, 'argv', ['dj.py', '--prewarm']), \
                mock.patch('ai.Client.complete', return_value='Fresh opener.'), \
                mock.patch('tts.synthesize_local', return_value=fake_wav), \
                mock.patch.object(dj, 'fresh_set', side_effect=spy_fresh), \
                mock.patch.object(dj, 'prewarm', side_effect=spy_prewarm), \
                mock.patch.object(dj, 'write_json', side_effect=spy_write_json), \
                mock.patch.object(dj, 'prefetch', side_effect=spy_prefetch):
            dj.main()

        new_first = dj.first_dj_track(self.dir.name)
        self.assertNotEqual(new_first, stale_first)
        self.assertEqual([e[0] for e in events], ['fresh_set', 'fresh_set_done', 'prewarm', 'ready', 'prefetch'])
        self.assertEqual(events[2][1], new_first)
        self.assertEqual(events[4][1], new_first)
        self.assertEqual(self.read_file('dj_line.json')['path'], new_first)
        self.assertTrue(os.path.exists(os.path.join(self.dir.name, 'dj_ready')))

        os.remove(os.path.join(self.dir.name, 'dj_ready'))
        os.remove(os.path.join(self.dir.name, 'dj_line.json'))
        with mock.patch.dict(os.environ, env, clear=True), \
                mock.patch.object(sys, 'argv', ['dj.py', '--prewarm']), \
                mock.patch.object(dj, 'fresh_set', side_effect=RuntimeError('boom')), \
                mock.patch.object(dj, 'prewarm') as prewarm_mock:
            with self.assertRaises(RuntimeError):
                dj.main()
        prewarm_mock.assert_not_called()
        self.assertTrue(os.path.exists(os.path.join(self.dir.name, 'dj_ready')))


class OwnIntro(unittest.TestCase):
    def test_the_listeners_recording_opens_the_session_and_nothing_is_generated(self):
        with tempfile.TemporaryDirectory() as folder:
            intro = os.path.join(folder, dj.INTRO_FILE)
            with open(intro, 'wb') as f:
                f.write(b'RIFF own intro')
            with mock.patch.object(dj, 'first_dj_track', return_value='a.flac'), \
                    mock.patch.object(dj, '_find_track', return_value={'id': 'a.flac'}), \
                    mock.patch.object(dj, 'make_line', side_effect=AssertionError('generated')):
                store = mock.Mock()
                store.tracks.return_value = []
                entry = dj.prewarm(store, folder, client=mock.Mock())
            self.assertEqual(entry['text'], dj.INTRO_TEXT)
            with open(entry['audio'], 'rb') as f:
                self.assertEqual(f.read(), b'RIFF own intro')

if __name__ == '__main__':
    unittest.main()
