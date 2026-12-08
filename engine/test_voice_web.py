import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import voice_tuner_web as web  # noqa: E402


class VoiceWeb(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        patcher = mock.patch.dict(os.environ, {'MIDNIGHT_DIR': self.folder.name})
        patcher.start()
        self.addCleanup(patcher.stop)
        self.spoken = []
        self.result = 'wav'

    def start(self):
        def fake(text, out):
            self.spoken.append(text)
            if self.result == 'wav':
                with open(out, 'wb') as f:
                    f.write(b'RIFFfake')
                return out
            if self.result == 'boom':
                raise RuntimeError('x')
            return None
        server = ThreadingHTTPServer(('127.0.0.1', 0), web.make_handler('secret', speak=fake))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        return 'http://127.0.0.1:%d' % server.server_address[1]

    def call(self, url, body=None, method=None):
        request = urllib.request.Request(url, body, method=method)
        try:
            with urllib.request.urlopen(request, timeout=5) as response:
                return response.status, response.read()
        except urllib.error.HTTPError as error:
            error.close()
            return error.code, b''

    def test_every_request_needs_the_token(self):
        base = self.start()
        for path in ('/', '/settings', '/speak', '/reset'):
            self.assertEqual(self.call(base + path)[0], 403)
            self.assertEqual(self.call(base + path + '?t=wrong', b'{}')[0], 403)
        self.assertEqual(self.spoken, [])

    def test_page_and_settings(self):
        base = self.start()
        status, body = self.call(base + '/?t=secret')
        self.assertEqual(status, 200)
        self.assertIn(b'Midnight voice tuner', body)
        self.assertNotIn(b'%DIALS%', body)
        self.assertEqual(json.loads(self.call(base + '/settings?t=secret')[1]), web.voice_base.DEFAULTS)
        self.assertEqual(self.call(base + '/nope?t=secret')[0], 404)

    def test_speak_saves_clamped_settings_and_returns_the_audio(self):
        base = self.start()
        payload = json.dumps({'text': 'Hello there.', 'settings': {'temperature': 99, 'seed': 7, 'bogus': 1, 'top_k': True}})
        status, body = self.call(base + '/speak?t=secret', payload.encode())
        self.assertEqual((status, body), (200, b'RIFFfake'))
        self.assertEqual(self.spoken, ['Hello there.'])
        with open(os.path.join(self.folder.name, 'voice.json'), encoding='utf-8') as f:
            saved = json.load(f)
        self.assertEqual((saved['temperature'], saved['seed']), (1.2, 7))
        self.assertEqual(saved['top_k'], web.voice_base.DEFAULTS['top_k'])
        self.assertNotIn('bogus', saved)

    def test_bad_requests_and_voice_not_ready(self):
        base = self.start()
        self.assertEqual(self.call(base + '/speak?t=secret', b'{"text": "  "}')[0], 400)
        self.assertEqual(self.call(base + '/speak?t=secret', b'nope')[0], 400)
        self.assertEqual(self.call(base + '/speak?t=secret', b'x' * 5000)[0], 413)
        self.result = None
        self.assertEqual(self.call(base + '/speak?t=secret', b'{"text": "Hi there"}')[0], 503)
        self.result = 'boom'
        self.assertEqual(self.call(base + '/speak?t=secret', b'{"text": "Hi there"}')[0], 500)

    def test_long_text_is_cut_and_reset_restores_defaults(self):
        base = self.start()
        self.call(base + '/speak?t=secret', json.dumps({'text': 'a' * 900, 'settings': {'seed': 5}}).encode())
        self.assertEqual(len(self.spoken[0]), web.MAX_TEXT)
        self.assertEqual(self.call(base + '/reset?t=secret', b'')[0], 200)
        self.assertEqual(json.loads(self.call(base + '/settings?t=secret')[1]), web.voice_base.DEFAULTS)


if __name__ == '__main__':
    unittest.main()
