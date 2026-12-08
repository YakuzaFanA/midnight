import base64
import io
import json
import os
import tempfile
import unittest
import urllib.error
import wave
from unittest import mock

import ai
import tts


def djlines_greetings():
    import djlines
    return djlines.GREETINGS


def sesame_frame_budget(*args, **kwargs):
    import sesame_server
    return sesame_server.frame_budget(*args, **kwargs)


def sesame_cache_len():
    import sesame_server
    return sesame_server.CACHE_LEN


def wav_response(pcm, inline_key='inlineData', extra_parts=()):
    encoded = base64.b64encode(pcm).decode('ascii')
    parts = list(extra_parts) + [{inline_key: {'mimeType': 'audio/L16;codec=pcm;rate=24000', 'data': encoded}}]
    body = json.dumps({'candidates': [{'content': {'parts': parts}, 'finishReason': 'STOP'}]}).encode()
    return io.BytesIO(body)


def http_error(code):
    return urllib.error.HTTPError('https://example.invalid', code, 'err', {}, io.BytesIO(b''))


class Tts(unittest.TestCase):
    def setUp(self):
        from unittest import mock as _m
        patcher = _m.patch.dict(os.environ, {'MIDNIGHT_TTS_PROVIDER': 'gemini'})
        patcher.start()
        self.addCleanup(patcher.stop)
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.out = os.path.join(self.dir.name, tts.VOICE_FILE)

    def test_writes_valid_wav_and_uses_expected_request(self):
        pcm = b'\x00\x10\xff\x7f' * 120
        seen = {}

        def fake_urlopen(request, timeout=None):
            seen['url'] = request.full_url
            seen['headers'] = {k.lower(): v for k, v in request.header_items()}
            seen['body'] = json.loads(request.data.decode('utf-8'))
            seen['timeout'] = timeout
            return wav_response(pcm)

        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'secret-tts-key'}, clear=False), \
                mock.patch('ai.urllib.request.urlopen', side_effect=fake_urlopen):
            result = tts.synthesize('Up next, Slow Rain by Mira Vale.', self.out, voice='Puck')

        self.assertEqual(result, self.out)
        self.assertEqual(sorted(os.listdir(self.dir.name)), [tts.VOICE_FILE])
        self.assertEqual(seen['url'], ai.GEMINI_URL.format(model=tts.DEFAULT_MODEL))
        self.assertEqual(seen['headers']['x-goog-api-key'], 'secret-tts-key')
        self.assertNotIn('secret-tts-key', seen['url'])
        self.assertEqual(seen['timeout'], ai.TIMEOUT)
        cfg = seen['body']['generationConfig']
        self.assertEqual(cfg['responseModalities'], ['AUDIO'])
        self.assertEqual(cfg['speechConfig']['voiceConfig']['prebuiltVoiceConfig']['voiceName'], 'Puck')
        prompt = seen['body']['contents'][0]['parts'][0]['text']
        self.assertIn('Up next, Slow Rain by Mira Vale.', prompt)
        self.assertGreater(len(prompt), len('Up next, Slow Rain by Mira Vale.'))

        with wave.open(self.out, 'rb') as w:
            self.assertEqual(w.getnchannels(), 1)
            self.assertEqual(w.getsampwidth(), 2)
            self.assertEqual(w.getframerate(), 24000)
            self.assertEqual(w.readframes(w.getnframes()), pcm)

    def test_model_from_env_and_tolerant_multipart_response(self):
        part1 = base64.b64encode(b'\x01\x02\x03\x04').decode('ascii')
        part2 = base64.b64encode(b'\x05\x06\x07\x08').decode('ascii')
        body = json.dumps({'candidates': [{'content': {'parts': [
            {'text': ''},
            {'inline_data': {'data': part1}},
            {'inlineData': {'data': part2}},
        ]}}]}).encode()
        seen_urls = []

        def fake_urlopen(request, timeout=None):
            seen_urls.append(request.full_url)
            return io.BytesIO(body)

        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k', 'MIDNIGHT_TTS_MODEL': 'gemini-3.1-flash-tts-preview'}), \
                mock.patch('ai.urllib.request.urlopen', side_effect=fake_urlopen):
            tts.synthesize('Hello.', self.out)

        self.assertEqual(seen_urls[0], ai.GEMINI_URL.format(model='gemini-3.1-flash-tts-preview'))
        with wave.open(self.out, 'rb') as w:
            self.assertEqual(w.readframes(w.getnframes()), b'\x01\x02\x03\x04\x05\x06\x07\x08')

    def test_retries_on_429_and_5xx(self):
        pcm = b'\x11\x22' * 40
        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k'}), \
                mock.patch('ai.urllib.request.urlopen',
                           side_effect=[http_error(429), http_error(503), wav_response(pcm)]) as call, \
                mock.patch('ai.time.sleep') as sleep:
            result = tts.synthesize('Retry works.', self.out)
        self.assertEqual(result, self.out)
        self.assertEqual(call.call_count, 3)
        self.assertEqual(sleep.call_count, 2)

    def test_non_retryable_http_error_raises_ai_error_without_leaking_key(self):
        secret = 'SECRET_KEY_MUST_NOT_LEAK'
        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': secret}), \
                mock.patch('ai.urllib.request.urlopen', side_effect=[http_error(404)]) as call, \
                mock.patch('ai.time.sleep'):
            with self.assertRaises(ai.AiError) as ctx:
                tts.synthesize('Hi', self.out)
        self.assertEqual(call.call_count, 1)
        self.assertNotIn(secret, str(ctx.exception))
        self.assertFalse(os.path.exists(self.out))

    def test_retries_exhausted_and_timeouts_become_ai_error(self):
        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k'}), \
                mock.patch('ai.urllib.request.urlopen', side_effect=[http_error(500)] * ai.RETRIES) as call, \
                mock.patch('ai.time.sleep'):
            with self.assertRaises(ai.AiError):
                tts.synthesize('Hi', self.out)
        self.assertEqual(call.call_count, ai.RETRIES)

        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k'}), \
                mock.patch('ai.urllib.request.urlopen', side_effect=TimeoutError('slow')):
            with self.assertRaises(ai.AiError):
                tts.synthesize('Hi', self.out)

    def test_empty_or_blocked_replies_become_ai_errors(self):
        bad_bodies = [
            {},
            {'candidates': []},
            {'promptFeedback': {'blockReason': 'SAFETY'}},
            {'candidates': [{'finishReason': 'SAFETY'}]},
            {'candidates': [{'content': {'parts': []}}]},
            {'candidates': [{'content': {'parts': [{'text': 'no audio here'}]}}]},
            {'candidates': [{'content': {'parts': [{'inlineData': {'data': ''}}]}}]},
            {'candidates': [{'content': {'parts': [{'inlineData': {'data': '!!!not-base64!!!'}}]}}]},
        ]
        for body in bad_bodies:
            with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k'}), \
                    mock.patch('ai.urllib.request.urlopen', return_value=io.BytesIO(json.dumps(body).encode())):
                with self.assertRaises(ai.AiError, msg=str(body)):
                    tts.synthesize('Hi', self.out)
            self.assertFalse(os.path.exists(self.out))

    def test_no_key_skips_network_and_returns_none(self):
        env = {k: v for k, v in os.environ.items() if k != 'GEMINI_API_KEY'}
        with mock.patch.dict(os.environ, env, clear=True), \
                mock.patch('ai.urllib.request.urlopen') as call:
            self.assertIsNone(tts.synthesize('Hi', self.out))
        call.assert_not_called()
        self.assertFalse(os.path.exists(self.out))

    def test_atomic_write_keeps_previous_wav_and_cleans_temp_on_failure(self):
        pcm1 = b'\x01\x00' * 20
        pcm2 = b'\x02\x00' * 20
        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k'}), \
                mock.patch('ai.urllib.request.urlopen', return_value=wav_response(pcm1)):
            tts.synthesize('First', self.out)

        with mock.patch.dict(os.environ, {'GEMINI_API_KEY': 'k'}), \
                mock.patch('ai.urllib.request.urlopen', return_value=wav_response(pcm2)), \
                mock.patch('tts.os.replace', side_effect=OSError('disk full')):
            with self.assertRaises(OSError):
                tts.synthesize('Second', self.out)

        self.assertEqual(os.listdir(self.dir.name), [tts.VOICE_FILE])
        with wave.open(self.out, 'rb') as w:
            self.assertEqual(w.readframes(w.getnframes()), pcm1)


if __name__ == '__main__':
    unittest.main()


class TrimSilence(unittest.TestCase):
    def test_drops_leading_quiet_samples_but_keeps_a_short_lead_in(self):
        import struct
        quiet = struct.pack('<%dh' % 24000, *([0] * 24000))
        loud = struct.pack('<%dh' % 100, *([5000] * 100))
        out = tts.trim_leading_silence(quiet + loud)
        self.assertEqual(len(out) // 2, 100 + 24 * 60)
        self.assertTrue(out.endswith(loud))

    def test_all_quiet_audio_is_left_alone(self):
        import struct
        quiet = struct.pack('<%dh' % 100, *([0] * 100))
        self.assertEqual(tts.trim_leading_silence(quiet), quiet)


class TeasePause(unittest.TestCase):
    def test_split_at_the_next_cue(self):
        self.assertEqual(tts.split_tease("Begin again, don't you? Playing next, Song, by Band."),
                         ("Begin again, don't you?", 'Playing next, Song, by Band.'))

    def test_no_split_without_a_cue_or_with_a_tiny_head(self):
        self.assertEqual(tts.split_tease('Just a plain line about a song.'), (None, 'Just a plain line about a song.'))
        self.assertEqual(tts.split_tease('Hey. Up next, Song, by Band.'), (None, 'Hey. Up next, Song, by Band.'))
        self.assertEqual(tts.split_tease('Up next, Song, by Band.'), (None, 'Up next, Song, by Band.'))

    def test_two_parts_are_joined_with_exactly_one_and_a_half_seconds_of_silence(self):
        import base64, struct, tempfile, wave
        from unittest import mock
        loud = struct.pack('<%dh' % 2400, *([6000] * 2400))
        reply = {'candidates': [{'content': {'parts': [{'inlineData': {'data': base64.b64encode(loud).decode()}}]}}]}
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(tts.ai, 'post_json', return_value=reply) as post:
            out = tts.synthesize_gemini("Begin again, don't you? Playing next, Song, by Band.", folder + '/x.wav', key='k')
            with wave.open(out) as w:
                frames = w.getnframes()
        self.assertEqual(post.call_count, 2)
        self.assertEqual(frames, 2400 + int(24000 * 1.5) + 2400)

    def test_line_without_a_tease_is_one_request(self):
        import base64, struct, tempfile
        from unittest import mock
        loud = struct.pack('<%dh' % 100, *([6000] * 100))
        reply = {'candidates': [{'content': {'parts': [{'inlineData': {'data': base64.b64encode(loud).decode()}}]}}]}
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(tts.ai, 'post_json', return_value=reply) as post:
            tts.synthesize_gemini('A plain line.', folder + '/y.wav', key='k')
        self.assertEqual(post.call_count, 1)


class LocalVoice(unittest.TestCase):
    def setUp(self):
        patcher = mock.patch.dict(os.environ, {'MIDNIGHT_TTS_PROVIDER': 'local'})
        patcher.start()
        self.addCleanup(patcher.stop)
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.out = os.path.join(self.folder.name, 'dj_voice.wav')

    def test_server_down_starts_it_once_and_returns_none(self):
        with mock.patch.object(tts, '_local_up', return_value=False), \
                mock.patch.object(tts, 'start_local_server', return_value=True) as start:
            self.assertIsNone(tts.synthesize_local('Hello there friend.', self.out))
        start.assert_called_once()
        self.assertFalse(os.path.exists(self.out))

    def test_server_up_writes_the_wav_atomically(self):
        reply = io.BytesIO(b'RIFFfakewav')
        reply.status = 200
        with mock.patch.object(tts, '_local_up', return_value=True), \
                mock.patch('urllib.request.urlopen', return_value=reply) as url:
            self.assertEqual(tts.synthesize_local('Hello there friend.', self.out), self.out)
        with open(self.out, 'rb') as f:
            self.assertEqual(f.read(), b'RIFFfakewav')
        self.assertEqual(os.listdir(self.folder.name), ['dj_voice.wav'])
        self.assertTrue(url.call_args[0][0].full_url.endswith('/speak'))

    def test_a_failing_server_gives_none_and_leaves_no_file(self):
        with mock.patch.object(tts, '_local_up', return_value=True), \
                mock.patch('urllib.request.urlopen', side_effect=OSError('boom')):
            self.assertIsNone(tts.synthesize_local('Hello there friend.', self.out))
        self.assertEqual(os.listdir(self.folder.name), [])

    def test_synthesize_uses_only_midnights_voice_and_never_falls_back_to_gemini(self):
        with mock.patch.object(tts, 'synthesize_local', return_value=self.out) as local, \
                mock.patch.object(tts, 'synthesize_gemini') as gemini:
            self.assertEqual(tts.synthesize('Hi there.', self.out), self.out)
        local.assert_called_once()
        gemini.assert_not_called()
        with mock.patch.object(tts, 'synthesize_local', return_value=None), \
                mock.patch.object(tts, 'synthesize_gemini', return_value='g.wav') as gemini:
            self.assertIsNone(tts.synthesize('Hi there.', self.out, 'Algieba', 'key'))  # no line rather than another voice
        gemini.assert_not_called()

    def test_gemini_provider_never_touches_the_local_voice(self):
        with mock.patch.dict(os.environ, {'MIDNIGHT_TTS_PROVIDER': 'gemini'}), \
                mock.patch.object(tts, 'synthesize_local') as local, \
                mock.patch.object(tts, 'synthesize_gemini', return_value=None):
            tts.synthesize('Hi there.', self.out)
        local.assert_not_called()

    def test_starting_the_server_is_throttled(self):
        stamp = os.path.join(tempfile.gettempdir(), 'aimp_midnight_voice_started')
        with open(stamp, 'w') as f:
            f.write('x')
        self.addCleanup(lambda: os.path.exists(stamp) and os.unlink(stamp))
        with mock.patch('subprocess.Popen') as popen:
            self.assertFalse(tts.start_local_server())
        popen.assert_not_called()


class VoiceSettings(unittest.TestCase):
    def load(self, content=None):
        import voice_base as sesame_server
        with tempfile.TemporaryDirectory() as folder:
            if content is not None:
                with open(os.path.join(folder, 'voice.json'), 'w', encoding='utf-8') as f:
                    f.write(content)
            with mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}):
                return sesame_server.load_settings(), sesame_server.DEFAULTS

    def test_missing_or_broken_file_gives_the_defaults(self):
        for content in (None, '{not json', '[1, 2]', '"x"'):
            values, defaults = self.load(content)
            self.assertEqual(values, defaults)

    def test_user_values_apply_and_unknown_or_wrong_typed_keys_are_ignored(self):
        values, defaults = self.load('{"temperature": 0.9, "tease_pause": 2, "seed": "x", "bogus": 1, "top_k": true}')
        self.assertEqual(values['temperature'], 0.9)
        self.assertEqual(values['tease_pause'], 2.0)
        self.assertEqual(values['seed'], defaults['seed'])
        self.assertEqual(values['top_k'], defaults['top_k'])
        self.assertNotIn('bogus', values)

    def test_out_of_range_values_are_clamped(self):
        values, _ = self.load('{"temperature": 50, "max_pause": 0, "loudness": 9, "top_k": 1000}')
        self.assertEqual((values['temperature'], values['max_pause'], values['loudness'], values['top_k']), (1.2, 0.1, 0.2, 100))


class SpeechParts(unittest.TestCase):
    def test_tease_announcement_and_closing_are_found(self):
        import voice_base as sesame_server
        self.assertEqual(
            sesame_server.split_parts('What a lovely night! Coming up next, Euratcha!, by CSR. Sometimes the quietest moments are the loudest.'),
            ('What a lovely night!', 'Coming up next, Euratcha!, by CSR.', 'Sometimes the quietest moments are the loudest.'))

    def test_missing_parts_and_abbreviations(self):
        import voice_base as sesame_server
        self.assertEqual(sesame_server.split_parts('Coming up next, Song, by Band.'), (None, 'Coming up next, Song, by Band.', None))
        self.assertEqual(sesame_server.split_parts('Just a plain line here.'), (None, 'Just a plain line here.', None))
        self.assertEqual(sesame_server.split_parts('Quiet night. Up next, Song, by Band.'), (None, 'Quiet night. Up next, Song, by Band.', None))
        self.assertEqual(sesame_server.split_parts('A little warmer now. Playing next, Mr. Brightside, by The Killers. Stay.'),
                         ('A little warmer now.', 'Playing next, Mr. Brightside, by The Killers.', 'Stay.'))

    def test_the_closing_pause_is_a_setting_with_limits(self):
        import voice_base as sesame_server
        self.assertEqual(sesame_server.DEFAULTS['closing_pause'], 0.8)
        self.assertEqual(sesame_server.LIMITS['closing_pause'], (0.2, 3.0))


class FastVoiceBudget(unittest.TestCase):
    def test_warm_up_fills_the_fixed_cache_and_parts_keep_their_word_cap(self):
        import voice_base as s
        cfg = dict(s.DEFAULTS)
        self.assertEqual(sesame_frame_budget('one two three', cfg, 200, warmup=True), sesame_cache_len() - 200)
        self.assertEqual(sesame_frame_budget('one two three', cfg, sesame_cache_len(), warmup=True), 16)
        self.assertEqual(sesame_frame_budget('one two three', cfg, 200), 12 + cfg['frames_per_word'] * 3)

    def test_compiled_mode_can_be_switched_off(self):
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sesame_server.py'), encoding='utf-8') as f:
            self.assertIn("MIDNIGHT_TTS_COMPILE", f.read())


class BroadcastSettings(unittest.TestCase):
    def test_warmth_and_compression_are_dials_with_limits(self):
        import voice_base as s
        self.assertEqual((s.DEFAULTS['warmth'], s.DEFAULTS['compression']), (3.0, 2.5))
        self.assertEqual((s.LIMITS['warmth'], s.LIMITS['compression']), ((0.0, 6.0), (1.0, 4.0)))

    def test_both_tuners_offer_the_new_dials(self):
        root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools')
        for name in ('voice_tuner.py', 'voice_tuner_web.py'):
            with open(os.path.join(root, name), encoding='utf-8') as f:
                text = f.read()
            self.assertIn("'warmth'", text)
            self.assertIn("'compression'", text)


class ParkedVoice(unittest.TestCase):
    """VoxCPM2 waits in RAM and borrows the graphics card only to record."""

    def voice(self, card=True, fails=False):
        import voxcpm_server
        voice = voxcpm_server.VoxVoice.__new__(voxcpm_server.VoxVoice)
        moves = []

        def move(device):
            if device == 'cuda' and fails:
                raise RuntimeError('CUDA out of memory')
            moves.append(device)
            voice.on_card = device == 'cuda'
        voice.move = move
        voice.on_card = False
        voice.torch = mock.Mock()
        voice.torch.cuda.is_available.return_value = card
        return voice, moves

    def test_the_card_is_borrowed_to_record_and_given_back_when_idle(self):
        import voxcpm_server
        with mock.patch.object(voxcpm_server, 'DEVICE', 'park'):
            voice, moves = self.voice()
            voice.wake()
            voice.wake()                                   # already on the card: no second move
            voice.rest(voxcpm_server.PARK_AFTER - 1)       # more lines may follow: keep the card a moment
            self.assertEqual(moves, ['cuda'])
            voice.rest(voxcpm_server.PARK_AFTER)
            self.assertEqual(moves, ['cuda', 'cpu'])
            self.assertFalse(voice.on_card)

    def test_a_busy_or_missing_card_means_recording_from_ram(self):
        import voxcpm_server
        with mock.patch.object(voxcpm_server, 'DEVICE', 'park'):
            voice, moves = self.voice(fails=True)
            voice.wake()                                   # out of graphics memory: back to RAM, no crash
            self.assertEqual(moves, ['cpu'])
            voice, moves = self.voice(card=False)
            voice.wake()
            self.assertEqual(moves, [])
        with mock.patch.object(voxcpm_server, 'DEVICE', 'cpu'):
            voice, moves = self.voice()
            voice.wake()                                   # cpu mode never touches the card
            self.assertEqual(moves, [])


class OneVoiceServer(unittest.TestCase):
    def test_a_second_server_cannot_bind_the_same_port(self):
        import voice_base as sesame_server
        from http.server import BaseHTTPRequestHandler
        first = sesame_server.ExclusiveServer(('127.0.0.1', 0), BaseHTTPRequestHandler)
        self.addCleanup(first.server_close)
        port = first.server_address[1]
        with self.assertRaises(OSError):
            sesame_server.ExclusiveServer(('127.0.0.1', port), BaseHTTPRequestHandler).server_close()

    def test_sound_dials_reuse_the_recording_and_voice_dials_record_again(self):
        try:
            import numpy as np
            import scipy  # noqa: F401
        except ImportError:
            self.skipTest('needs the voice environment (numpy, scipy)')
        import voice_base as s
        voice = s.BaseVoice.__new__(s.BaseVoice)
        calls = []

        def generate(text, previous=None, cfg=None, warmup=False):
            calls.append(text)
            rng = np.random.default_rng(len(calls))
            return (rng.standard_normal(s.RATE // 2) * 0.1).astype(np.float32)
        voice.generate = generate
        line = 'That one stays with you a while. Up next, Blackbird, by Alter Bridge.'
        cfg = dict(s.DEFAULTS)
        first = voice.speak.__func__
        with mock.patch.object(s, 'load_settings', side_effect=lambda: dict(cfg)):
            a = first(voice, line)
            self.assertEqual(len(calls), 2)
            cfg.update(warmth=0.0, compression=1.0, loudness=0.15, tease_pause=0.5, max_pause=0.8)
            b = first(voice, line)
            self.assertEqual(len(calls), 2)
            self.assertNotEqual(a, b)
            cfg['temperature'] = 0.9
            first(voice, line)
            self.assertEqual(len(calls), 4)
            cfg['one_take'] = 1
            first(voice, line)
            self.assertEqual(calls[-1], line)
            self.assertEqual(len(calls), 5)

    def test_voxcpm_is_preferred_then_turbo_then_sesame(self):
        with mock.patch.dict(os.environ, {'MIDNIGHT_TTS_ENGINE': ''}):
            self.assertEqual(tts.local_voice(lambda p: True)[0], 'voxcpm')
            self.assertTrue(tts.local_voice(lambda p: True)[2].endswith('voxcpm_server.py'))
            self.assertEqual(tts.local_voice(lambda p: 'voxcpm' not in p)[0], 'turbo')
            self.assertEqual(tts.local_voice(lambda p: 'csm' in p or 'sesame' in p)[0], 'sesame')
            self.assertIsNone(tts.local_voice(lambda p: False))
        for name in ('sesame', 'turbo'):
            with mock.patch.dict(os.environ, {'MIDNIGHT_TTS_ENGINE': name}):
                self.assertEqual(tts.local_voice(lambda p: True)[0], name)

    def test_hard_names_are_respelled_for_the_voice_only(self):
        import voice_base as s
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}):
            self.assertEqual(s.pronounce('Up next, Africa, by Toto.'), 'Up next, Africa, by Toe-toe.')
            self.assertEqual(s.pronounce('Best Part, by Daniel Caesar and H.E.R.'), 'Best Part, by Daniel Caesar and Her.')
            self.assertEqual(s.pronounce('H.E.R., by Prep.'), 'Her, by Prep.')
            self.assertEqual(s.pronounce('Totoro and Toto'), 'Totoro and Toe-toe')
            with open(os.path.join(folder, 'pronounce.json'), 'w', encoding='utf-8') as f:
                json.dump({'Beyonce': 'Bee-yon-say', '': 'x'}, f)
            self.assertEqual(s.pronounce('Halo, by Beyonce.'), 'Halo, by Bee-yon-say.')
            with open(os.path.join(folder, 'pronounce.json'), 'w', encoding='utf-8') as f:
                f.write('not json')
            self.assertEqual(s.pronounce('Toto'), 'Toe-toe')

    def test_turbo_uses_the_picked_voice_clip_only_when_long_enough(self):
        try:
            import numpy as np
            import soundfile as sf
        except ImportError:
            self.skipTest('needs the voice environment (numpy, soundfile)')
        import turbo_server
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}):
            path = os.path.join(folder, 'voice_ref.wav')
            self.assertIsNone(turbo_server.chosen_clip())
            sf.write(path, np.zeros(24000 * 3, np.float32), 24000)
            self.assertIsNone(turbo_server.chosen_clip())
            sf.write(path, np.zeros(24000 * 8, np.float32), 24000)
            self.assertEqual(turbo_server.chosen_clip(), path)

    def test_the_session_intro_is_recorded_in_parts_with_pauses_and_matches_the_line_bank(self):
        import voice_base as s
        cfg = dict(s.DEFAULTS)
        text = "Hey, I'm your personal DJ. Yes, I'm AI — but I still have those grooves. Let's start off with Africa, by Toto."
        self.assertEqual(cfg['intro_split'], 0)
        self.assertEqual(s.intro_parts(text, cfg), [(text, 0.0)])   # default: the whole opening is one take
        self.assertAlmostEqual(s.greeting_end(text), 5 / len(text.split()))
        self.assertIsNone(s.greeting_end('Up next, Africa, by Toto.'))
        parts = s.intro_parts(text, dict(cfg, intro_split=1))
        self.assertEqual([p for p, _ in parts], ["Hey, I'm your personal DJ.", "Yes, I'm AI — but I still have those grooves.",
                                                  "Let's start off with Africa, by Toto."])
        self.assertEqual([g for _, g in parts], [cfg['intro_pause'], cfg['intro_gap'], 0.0])
        self.assertEqual(s.intro_parts("Hey, I'm your personal DJ. Yes, I'm AI — but I still have those grooves.", dict(cfg, intro_split=1))[1][1], 0.0)
        self.assertIsNone(s.intro_parts('Up next, Africa, by Toto.', cfg))
        self.assertIsNone(s.intro_parts("Hey, I'm your personal DJ. Welcome back.", cfg))
        # Every greeting (with the DJ's name) counts as the introduction; a long sentence ending the same way does not
        self.assertIsNone(s.intro_parts("Here's a long story about something else entirely, personal DJ. " + s.AI_LINE, cfg))
        for greeting in djlines_greetings():
            self.assertIsNotNone(s.intro_parts(greeting + ' ' + s.AI_LINE + ' First up — X.', cfg))
        import djlines
        self.assertEqual(djlines.AI_LINE, s.AI_LINE)
        self.assertEqual(s.LIMITS['intro_pause'], (0.0, 1.5))

    def test_clarity_scores_garbled_words_lower(self):
        import voice_base as s
        meant = "Yes, I'm AI — but I still have those grooves."
        self.assertEqual(s.clarity(meant, "yes im ai but i still have those grooves"), 1.0)
        self.assertGreaterEqual(s.clarity(meant, "Yes, I'm AI, but I still have those grooves."), s.CLEAR_ENOUGH)
        self.assertGreaterEqual(s.clarity(meant, "Yes, I am AI, but I still have those grooves."), s.CLEAR_ENOUGH)
        self.assertLess(s.clarity(meant, "Yes, I may I, but I still have those groups."), s.CLEAR_ENOUGH)
        self.assertLess(s.clarity(meant, "Yes, I'm AI, but I still have those screws."), s.CLEAR_ENOUGH)
        self.assertLess(s.clarity("Hey, I'm your personal DJ.", "I am your personal DJ."), s.CLEAR_ENOUGH)
        # a respelling for the voice still counts as the real name
        self.assertGreaterEqual(s.clarity("Let's start off with Africa by Toe-toe.", "Let's start off with Africa by Toto."), s.CLEAR_ENOUGH)
        self.assertEqual(s.clarity(meant, ''), 0.0)

    def test_the_voice_listens_to_each_take_and_keeps_the_clearest(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest('needs numpy')
        import voice_base as s
        import turbo_server
        voice = turbo_server.TurboVoice.__new__(turbo_server.TurboVoice)
        logged = mock.patch.object(turbo_server, 'log_heard', lambda *a: None)
        logged.start()
        self.addCleanup(logged.stop)
        said, tried = {}, []
        first = s.DEFAULTS['seed']
        heard_by_seed = {first: 'yes im ai but i still have those groups', first + 1: 'yes im ai but i still have those screws',
                         first + 2: 'yes im ai but i still have those grooves'}

        def say(text, cfg, seed):
            tried.append(seed)
            said[id(audio := np.full(5000, seed, dtype=np.float32))] = seed
            return audio
        voice.say = say
        voice.hear = lambda audio: heard_by_seed.get(int(audio[0]), 'garbled')
        voice.listener = object()
        voice.similarity = lambda audio: 0.92
        voice.pitch_ratio = lambda audio: 1.0
        cfg = dict(s.DEFAULTS, end_trick=0, clear_takes=1)
        take = voice.generate("Yes, I'm AI — but I still have those grooves.", cfg=cfg)
        self.assertEqual(tried, [first, first + 1, first + 2])          # stops at the first clear take
        self.assertEqual(int(take[0]), first + 2)
        # nothing is clear enough: the best of the takes is used, and no more than MAX_TAKES are made
        tried.clear()
        voice.hear = lambda audio: 'yes i may i but those groups' if int(audio[0]) == first + 3 else 'something else entirely'
        take = voice.generate("Yes, I'm AI — but I still have those grooves.", cfg=cfg)
        self.assertEqual(len(tried), turbo_server.MAX_TAKES)
        self.assertEqual(int(take[0]), first + 3)
        # with the check switched off the first take is used, and a missing listener never blocks speech
        tried.clear()
        self.assertEqual(int(voice.generate('Hello there.', cfg=dict(cfg, clear_takes=0))[0]), first)
        voice.hear = lambda audio: None
        tried.clear()
        self.assertEqual(int(voice.generate('Hello there.', cfg=cfg)[0]), first)
        self.assertEqual(len(tried), 1)

    def test_a_take_in_another_speakers_voice_is_retaken_even_when_its_words_are_clear(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest('needs numpy')
        import voice_base as s
        import turbo_server
        voice = turbo_server.TurboVoice.__new__(turbo_server.TurboVoice)
        logged = mock.patch.object(turbo_server, 'log_heard', lambda *a: None)
        logged.start()
        self.addCleanup(logged.stop)
        first, tried = s.DEFAULTS['seed'], []

        def say(text, cfg, seed):
            tried.append(seed)
            return np.full(5000, seed, dtype=np.float32)
        voice.say = say
        voice.listener = object()
        voice.hear = lambda audio: 'up next california gurls by katy perry'
        # the first two takes drifted into another voice; the third is Midnight again
        voice.similarity = lambda audio: {first: 0.7, first + 1: 0.8}.get(int(audio[0]), 0.93)
        voice.pitch_ratio = lambda audio: 1.0
        cfg = dict(s.DEFAULTS, end_trick=0, clear_takes=1)
        take = voice.generate('Up next, California Gurls by Katy Perry.', cfg=cfg)
        self.assertEqual(int(take[0]), first + 2)
        self.assertEqual(len(tried), 3)
        # never his voice: the closest take is still spoken rather than nothing
        tried.clear()
        voice.similarity = lambda audio: 0.5
        voice.hear = lambda audio: 'up next' if int(audio[0]) == first else 'up next california gurls by katy perry'
        self.assertEqual(len(tried), 0)
        take = voice.generate('Up next, California Gurls by Katy Perry.', cfg=cfg)
        self.assertEqual(len(tried), turbo_server.MAX_TAKES)
        self.assertNotEqual(int(take[0]), first)
        # an unavailable speaker check never blocks speech
        self.assertEqual(turbo_server.take_score(0.9, None), (1, 0.9, 0.0))
        self.assertLess(turbo_server.take_score(1.0, 0.6), turbo_server.take_score(0.5, 0.9))
        # equally clear takes in his voice: the one closest to his clip wins
        self.assertLess(turbo_server.take_score(1.0, 0.88), turbo_server.take_score(1.0, 0.94))

    def test_a_take_far_from_his_usual_pitch_counts_as_another_voice(self):
        import turbo_server
        self.assertTrue(turbo_server.his_voice(0.93, 1.1))
        self.assertTrue(turbo_server.his_voice(0.93, None))
        self.assertFalse(turbo_server.his_voice(0.93, 1.45))  # the First Luck take that sounded like someone else
        self.assertTrue(turbo_server.his_voice(0.93, 0.72))   # the calm opening sits lower
        self.assertFalse(turbo_server.his_voice(0.93, 0.55))
        self.assertFalse(turbo_server.his_voice(0.84, 1.0))
        self.assertLess(turbo_server.take_score(1.0, 0.95, 1.6), turbo_server.take_score(0.9, 0.9, 1.0))

    def test_what_was_heard_in_each_line_is_logged_newest_last_and_capped(self):
        import turbo_server
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}), \
                mock.patch.object(turbo_server, 'HEARD_KEPT', 3):
            for n in range(5):
                turbo_server.log_heard(f'Up next,\tsong {n}.', f'up next song {n}', (1, 0.9), 0.912, None)
            with open(os.path.join(folder, turbo_server.HEARD_LOG), encoding='utf-8') as f:
                rows = [line.rstrip('\n').split('\t') for line in f]
        self.assertEqual(rows, [['0.90', '1', '0.91', '', f'Up next, song {n}.', f'up next song {n}'] for n in (2, 3, 4)])

    def test_the_extra_closing_sentence_is_cut_off_and_a_missing_pause_is_reported(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest('needs numpy')
        import voice_base as s
        rate = s.RATE
        t = np.arange(int(rate * 0.5)) / rate
        word = (0.3 * np.sin(2 * np.pi * 150 * t)).astype(np.float32)
        gap = np.zeros(int(rate * 0.3), dtype=np.float32)
        voice = np.concatenate([word, gap, word, gap, word])           # name, pause, extra sentence
        cut = s.trim_extra_sentence(voice)
        self.assertIsNotNone(cut)
        self.assertLess(len(cut), len(voice) * 0.8)
        self.assertGreater(len(cut), len(word) * 2)                     # everything before the extra sentence stays
        self.assertAlmostEqual(float(cut[-1]), 0.0, places=3)            # and it ends with a fade
        self.assertIsNone(s.trim_extra_sentence(np.concatenate([word, word, word])))   # no pause: not cut
        self.assertIsNone(s.trim_extra_sentence(np.zeros(100, dtype=np.float32)))


        # The pause nearest the end of the greeting (not the first one) becomes a breath; nothing is stretched
        short = np.zeros(int(rate * 0.12), dtype=np.float32)
        take = np.concatenate([word, short, word, short, word, word, short, word, word, word, word])
        second_pause = len(word) * 2 + len(short)                       # starts after "word short word"
        fraction = (second_pause + len(short) / 2) / len(take)
        breath = s.lengthen_pause_near(take, fraction, 0.4)
        self.assertAlmostEqual(len(breath) - len(take), int(rate * 0.4) - len(short), delta=rate * 0.03)
        self.assertTrue(np.array_equal(breath[:second_pause], take[:second_pause]))       # first pause untouched
        self.assertTrue(np.array_equal(breath[-len(word) * 4:], take[-len(word) * 4:]))
        self.assertIs(s.lengthen_pause_near(take, fraction, 0.05), take)                  # already long enough
        steady = np.concatenate([word] * 8)
        self.assertIs(s.lengthen_pause_near(steady, 0.3, 0.4), steady)                    # no pause: left alone

    def test_radio_extras_change_the_sound_only_when_turned_up(self):
        try:
            import numpy as np
            import scipy  # noqa: F401
        except ImportError:
            self.skipTest('needs numpy and scipy')
        import voice_base as s
        rng = np.random.default_rng(0)
        noise = (0.1 * rng.standard_normal(s.RATE)).astype(np.float32)
        self.assertTrue(np.allclose(s.broadcast(noise, 0, 1, 0, 0), noise, atol=1e-6))
        spec = lambda y: np.abs(np.fft.rfft(y)) ** 2  # noqa: E731
        f = np.fft.rfftfreq(s.RATE, 1 / s.RATE)
        band = (f > 2500) & (f < 4500)
        share = lambda y: spec(y)[band].sum() / spec(y).sum()  # noqa: E731
        self.assertGreater(share(s.broadcast(noise, 0, 1, 4.0, 0)), share(noise) * 1.3)   # presence lifts 3.5 kHz
        driven = s.broadcast(noise, 0, 1, 0, 0.5)
        self.assertAlmostEqual(float(np.max(np.abs(driven))), float(np.max(np.abs(noise))), places=4)  # same peak
        self.assertEqual((s.DEFAULTS['presence'], s.DEFAULTS['drive']), (0.0, 0.0))

    def test_turbo_voice_dials_are_known_and_change_the_recording(self):
        import voice_base as s
        self.assertEqual(s.DEFAULTS['turbo_temperature'], 0.8)
        self.assertEqual(s.LIMITS['turbo_temperature'], (0.3, 1.3))
        other = dict(s.DEFAULTS, turbo_temperature=1.0)
        self.assertNotEqual(s.voice_key(s.DEFAULTS), s.voice_key(other))
        self.assertTrue(set(s.TURBO_DIALS) <= set(s.VOICE_DIALS))

    def test_a_caller_hanging_up_is_not_reported_but_real_faults_are(self):
        import contextlib
        import io
        import voice_base as sesame_server
        from http.server import BaseHTTPRequestHandler
        server = sesame_server.ExclusiveServer(('127.0.0.1', 0), BaseHTTPRequestHandler)
        self.addCleanup(server.server_close)
        for error, reported in ((ConnectionAbortedError(10053, 'aborted'), False), (ConnectionResetError(), False),
                                (BrokenPipeError(), False), (ValueError('real fault'), True)):
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                try:
                    raise error
                except Exception:
                    server.handle_error(None, ('127.0.0.1', 1))
            self.assertEqual(bool(err.getvalue()), reported, type(error).__name__)


class VoiceIdleExit(unittest.TestCase):
    def test_should_exit_boundaries(self):
        import voice_base as s
        self.assertEqual((s.IDLE_EXIT_DJ_OFF, s.IDLE_EXIT), (120, 600))
        self.assertFalse(s.should_exit(119, True))
        self.assertTrue(s.should_exit(120, True))
        self.assertFalse(s.should_exit(599, False))
        self.assertTrue(s.should_exit(600, False))
        self.assertTrue(s.should_exit(600, True))
        self.assertFalse(s.should_exit(0, False))

    def fake_server(self, on_request):
        class FakeServer:
            closed = False
            handled = 0

            def handle_request(self):
                self.handled += 1
                on_request(self)

            def server_close(self):
                self.closed = True
        return FakeServer()

    def test_loop_exits_after_quit_and_closes_the_server(self):
        import voice_base as s
        server = self.fake_server(lambda srv: setattr(srv, 'quit', True))
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}):
            s.serve_until_idle(server)
        self.assertEqual((server.handled, server.closed, server.timeout), (1, True, s.POLL_SECONDS))

    def test_loop_exits_when_the_dj_is_off_and_idle(self):
        import voice_base as s
        server = self.fake_server(lambda srv: setattr(srv, 'last_request', srv.last_request - 30))
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}):
            open(os.path.join(folder, 'dj_off'), 'w').close()
            s.serve_until_idle(server)
        self.assertEqual((server.handled, server.closed), (4, True))

    def test_loop_keeps_serving_while_the_dj_is_on(self):
        import voice_base as s
        server = self.fake_server(lambda srv: setattr(srv, 'last_request', srv.last_request - 30))
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MIDNIGHT_DIR': folder}):
            s.serve_until_idle(server)
        self.assertEqual((server.handled, server.closed), (20, True))


class StopLocalVoice(unittest.TestCase):
    def test_posts_quit_and_reports_success(self):
        reply = io.BytesIO(b'')
        reply.status = 200
        with mock.patch('urllib.request.urlopen', return_value=reply) as url, \
                mock.patch.object(tts, 'start_local_server') as start:
            self.assertTrue(tts.stop_local_server())
        request = url.call_args[0][0]
        self.assertEqual(request.full_url, tts.LOCAL_URL + '/quit')
        self.assertEqual(request.get_method(), 'POST')
        self.assertLessEqual(url.call_args[1]['timeout'], 2)
        start.assert_not_called()

    def test_a_server_that_is_not_running_gives_false(self):
        with mock.patch('urllib.request.urlopen', side_effect=OSError('refused')), \
                mock.patch.object(tts, 'start_local_server') as start:
            self.assertFalse(tts.stop_local_server())
        start.assert_not_called()


class UnloadLocalModel(unittest.TestCase):
    def test_asks_ollama_to_free_the_model_now(self):
        with mock.patch.dict(os.environ, {'MIDNIGHT_LOCAL_MODEL': ''}), \
                mock.patch('urllib.request.urlopen', return_value=io.BytesIO(b'{}')) as url:
            self.assertTrue(ai.unload_local_model())
        request = url.call_args[0][0]
        self.assertEqual(request.full_url, ai.OLLAMA_URL + '/api/generate')
        self.assertEqual(json.loads(request.data), {'model': 'gemma2:9b', 'keep_alive': 0})
        self.assertLessEqual(url.call_args[1]['timeout'], 3)

    def test_uses_the_configured_model(self):
        with mock.patch.dict(os.environ, {'MIDNIGHT_LOCAL_MODEL': 'llama3:8b'}), \
                mock.patch('urllib.request.urlopen', return_value=io.BytesIO(b'{}')) as url:
            ai.unload_local_model()
        self.assertEqual(json.loads(url.call_args[0][0].data)['model'], 'llama3:8b')

    def test_ollama_not_running_gives_false_without_raising(self):
        with mock.patch('urllib.request.urlopen', side_effect=OSError('refused')):
            self.assertFalse(ai.unload_local_model())

    def test_local_requests_keep_the_model_only_five_minutes(self):
        reply = {'message': {'content': 'hello'}}
        with mock.patch('ai.urllib.request.urlopen', return_value=io.BytesIO(json.dumps(reply).encode())) as url:
            self.assertEqual(ai.Client('local', '', 'gemma2:9b').complete('sys', 'user'), 'hello')
        self.assertEqual(json.loads(url.call_args[0][0].data)['keep_alive'], '5m')


class VoiceServerCallers(unittest.TestCase):
    """Only Midnight's own programs may use the voice server; a web page in a browser is turned away."""

    def setUp(self):
        import threading
        from http.server import HTTPServer
        import voice_base
        self.spoken = []
        voice = mock.Mock()
        voice.speak = lambda text: self.spoken.append(text) or b'RIFF'
        self.server = HTTPServer(('127.0.0.1', 0), voice_base.make_handler(voice))
        self.server.quit = False
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.port = self.server.server_address[1]

    def post(self, path, body, headers):
        import http.client
        conn = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        conn.request('POST', path, body, headers)
        status = conn.getresponse().status
        conn.close()
        return status

    def test_midnight_is_heard(self):
        self.assertEqual(self.post('/speak', '{"text": "hello"}', {'content-type': 'application/json'}), 200)
        self.assertEqual(self.spoken, ['hello'])

    def test_a_web_page_cannot_speak_or_stop_the_voice(self):
        page = {'content-type': 'text/plain', 'origin': 'https://example.com'}
        self.assertEqual(self.post('/quit', '{}', page), 403)
        self.assertEqual(self.post('/speak', '{"text": "hi"}', page), 403)
        self.assertEqual(self.post('/speak', '{"text": "hi"}', {'content-type': 'application/json',
                                                               'origin': 'https://example.com'}), 403)
        self.assertEqual(self.post('/quit', '{}', {'content-type': 'application/json', 'host': 'evil.example:8765'}), 403)
        self.assertFalse(self.server.quit)
        self.assertEqual(self.spoken, [])

    def test_a_negative_length_is_not_an_endless_read(self):
        self.assertEqual(self.post('/speak', '{"text": "x"}', {'content-type': 'application/json',
                                                               'content-length': '-1'}), 400)

    def test_a_huge_length_is_not_an_endless_read(self):
        self.assertEqual(self.post('/speak', '{"text": "x"}', {'content-type': 'application/json',
                                                               'content-length': '999999999'}), 400)
