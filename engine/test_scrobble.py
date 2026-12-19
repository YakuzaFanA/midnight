import contextlib
import http.server
import io
import json
import logging
import math
import os
import socket
import stat
import tempfile
import threading
import time
import unittest
from unittest import mock

import scrobble
from store import Store

FAKE_TOKEN = 'test-secret-token-do-not-leak-987654'


class _FakeListenBrainz:
    """Local HTTP server on 127.0.0.1 mimicking ListenBrainz /1/submit-listens and /1/validate-token."""

    def __init__(self):
        self.requests = []
        self.lock = threading.Lock()
        self.submit_handler = None
        self.validate_handler = None

        parent = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, format, *args):
                pass

            def _record(self, method):
                length = int(self.headers.get('Content-Length') or 0)
                raw = self.rfile.read(length) if length else b''
                body = json.loads(raw.decode('utf-8')) if raw else None
                entry = {
                    'method': method,
                    'path': self.path,
                    'headers': {k.lower(): v for k, v in self.headers.items()},
                    'body': body,
                }
                with parent.lock:
                    parent.requests.append(entry)
                return entry

            def _send_json(self, status, payload, extra_headers=None):
                data = json.dumps(payload).encode('utf-8')
                self.send_response(status)
                self.send_header('Content-Type', 'application/json')
                self.send_header('Content-Length', str(len(data)))
                for k, v in (extra_headers or {}).items():
                    self.send_header(k, str(v))
                self.end_headers()
                self.wfile.write(data)

            def do_GET(self):
                req = self._record('GET')
                if req['path'].split('?', 1)[0] == '/1/validate-token':
                    if parent.validate_handler:
                        status, payload, headers = parent.validate_handler(req)
                    elif req['headers'].get('authorization') == f'Token {FAKE_TOKEN}':
                        status, payload, headers = 200, {
                            'code': 200, 'message': 'Token valid.', 'valid': True, 'user_name': 'test_listener',
                        }, {}
                    else:
                        status, payload, headers = 200, {
                            'code': 200, 'message': 'Token invalid.', 'valid': False,
                        }, {}
                    self._send_json(status, payload, headers)
                    return
                self._send_json(404, {'error': 'not found'})

            def do_POST(self):
                req = self._record('POST')
                if req['path'].split('?', 1)[0] == '/1/submit-listens':
                    if parent.submit_handler:
                        result = parent.submit_handler(req)
                        if result is None:
                            # Simulate a dropped connection mid-request
                            self.close_connection = True
                            return
                        status, payload, headers = result
                    elif req['headers'].get('authorization') == f'Token {FAKE_TOKEN}':
                        status, payload, headers = 200, {'status': 'ok'}, {}
                    else:
                        status, payload, headers = 401, {'code': 401, 'error': 'You need to provide an Authorization header.'}, {}
                    self._send_json(status, payload, headers)
                    return
                self._send_json(404, {'error': 'not found'})

        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.base_url = f'http://127.0.0.1:{self.server.server_address[1]}'
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=5)


class _LogCapture(logging.Handler):
    def __init__(self):
        super().__init__()
        self.messages = []

    def emit(self, record):
        self.messages.append(self.format(record))


def _unused_local_url():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    return f'http://127.0.0.1:{port}'


class ScrobbleTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.lb = _FakeListenBrainz()
        self.sample_track = {
            'id': r'C:\Users\Private\Music\Daft Punk - Digital Love.flac',
            'path': r'C:\Users\Private\Music\Daft Punk - Digital Love.flac',
            'art': r'C:\Users\Private\AppData\Midnight\art\abc.jpg',
            'artist': 'Daft Punk',
            'title': 'Digital Love',
            'album': 'Discovery',
            'genre': 'Electronic',
            'bpm': 124.5,
            'rating': 5.0,
            'mood': 'Energetic',
            'duration': 301.2,
        }

    def tearDown(self):
        self.lb.close()
        self.tmp.cleanup()

    def _enable(self, token=FAKE_TOKEN, playing_now=True):
        scrobble.save_settings(self.dir, enabled=True, token=token, playing_now=playing_now)

    def test_legacy_lastfm_settings_load_disconnected_and_drop_credentials_on_save(self):
        path = os.path.join(self.dir, scrobble.SETTINGS_FILE)
        legacy = {
            'service': 'lastfm',
            'enabled': True,
            'lastfm_api_key': 'old-test-key',
            'lastfm_secret': 'old-test-secret',
            'lastfm_session': 'old-test-session',
            'user': 'old-listener',
            'auth_error': True,
            'last_error': 'rejected old-test-session',
        }
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(legacy, f)

        loaded = scrobble.load_settings(self.dir)
        self.assertEqual(loaded['service'], 'listenbrainz')
        status = scrobble.get_status(self.dir)
        self.assertFalse(status['connected'])
        self.assertEqual(status['user'], '')
        self.assertIsNone(status['last_error'])
        self.assertFalse(any(key.startswith('lastfm_') for key in loaded))
        for key in ('lastfm_api_key', 'lastfm_secret', 'lastfm_session'):
            self.assertNotIn(legacy[key], json.dumps(loaded))
        scrobble.save_settings(self.dir)
        with open(path, encoding='utf-8') as f:
            saved = json.load(f)
        self.assertEqual(saved, loaded)
        with self.assertRaises(ValueError):
            scrobble.save_settings(self.dir, service='lastfm')

    def test_disabled_by_default_and_requires_both_toggle_and_token(self):
        self.assertFalse(scrobble.enabled(self.dir))
        res = scrobble.submit_listen(self.dir, self.sample_track, 1700000000, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res['status'], 'disabled')
        self.assertEqual(self.lb.requests, [])
        self.assertFalse(os.path.exists(os.path.join(self.dir, scrobble.QUEUE_FILE)))

        # Toggle on without token: still disabled, zero network calls
        scrobble.save_settings(self.dir, enabled=True, token='   ')
        self.assertFalse(scrobble.enabled(self.dir))
        res = scrobble.submit_listen(self.dir, self.sample_track, 1700000000, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res['status'], 'disabled')
        self.assertEqual(self.lb.requests, [])

        # Token set with toggle off: still disabled, zero network calls
        scrobble.save_settings(self.dir, enabled=False, token=FAKE_TOKEN)
        self.assertFalse(scrobble.enabled(self.dir))
        res = scrobble.submit_playing_now(self.dir, self.sample_track, api_base=self.lb.base_url)
        self.assertEqual(res['status'], 'disabled')
        res = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res['status'], 'disabled')
        self.assertEqual(self.lb.requests, [])

    def test_no_online_blocks_all_network_calls_and_stops_mid_flush(self):
        self._enable()
        open(os.path.join(self.dir, 'no_online'), 'w').close()

        self.assertFalse(scrobble.enabled(self.dir))
        self.assertEqual(
            scrobble.submit_listen(self.dir, self.sample_track, 1700000000, api_base=self.lb.base_url, gap=0)['status'],
            'offline',
        )
        self.assertEqual(
            scrobble.submit_playing_now(self.dir, self.sample_track, api_base=self.lb.base_url)['status'],
            'offline',
        )
        self.assertEqual(
            scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)['status'],
            'offline',
        )
        checked = scrobble.check_token(FAKE_TOKEN, data_dir=self.dir, api_base=self.lb.base_url)
        self.assertFalse(checked['ok'])
        self.assertIsNone(checked['valid'])
        self.assertEqual(self.lb.requests, [])

        # Turning no_online on mid-flush stops before the next queued item
        os.remove(os.path.join(self.dir, 'no_online'))
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'One'}, 1700000100, api_base=self.lb.base_url, gap=0)
        scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'Two'}, 1700000200, api_base=self.lb.base_url, gap=0)
        self.lb.requests.clear()

        def create_no_online_after_first(req):
            open(os.path.join(self.dir, 'no_online'), 'w').close()
            return 200, {'status': 'ok'}, {}

        self.lb.submit_handler = create_no_online_after_first
        res = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res['status'], 'offline')
        self.assertEqual(res['sent'], 1)
        self.assertEqual(res['queued'], 1)
        self.assertEqual(len(self.lb.requests), 1)

    def test_sends_only_allowed_fields_and_headers_and_enforces_https(self):
        self._enable()
        res = scrobble.submit_listen(self.dir, self.sample_track, 1700000000, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res['ok'])
        self.assertEqual(res['sent'], 1)
        self.assertEqual(len(self.lb.requests), 1)

        req = self.lb.requests[0]
        self.assertEqual(req['path'], '/1/submit-listens')
        self.assertEqual(req['headers']['authorization'], f'Token {FAKE_TOKEN}')
        self.assertEqual(req['headers']['user-agent'], scrobble.USER_AGENT)
        self.assertNotIn(FAKE_TOKEN, req['path'])
        self.assertEqual(req['body'], {
            'listen_type': 'single',
            'payload': [{
                'listened_at': 1700000000,
                'track_metadata': {
                    'artist_name': 'Daft Punk',
                    'track_name': 'Digital Love',
                    'release_name': 'Discovery',
                    'additional_info': {'duration_ms': 301200},
                },
            }],
        })
        serialized = json.dumps(req['body'])
        for forbidden in ('Private', '.flac', 'Electronic', '124.5', 'Energetic', 'abc.jpg'):
            self.assertNotIn(forbidden, serialized)

        # Optional album and duration omitted when unknown
        minimal = {'artist': 'Artist', 'title': 'Song'}
        res2 = scrobble.submit_listen(self.dir, minimal, 1700000050, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res2['ok'])
        self.assertEqual(self.lb.requests[1]['body']['payload'][0]['track_metadata'], {
            'artist_name': 'Artist',
            'track_name': 'Song',
        })

        # Remote non-HTTPS URL is rejected without queueing anything
        with self.assertRaises(ValueError):
            scrobble.submit_listen(self.dir, minimal, 1700000060, api_base='http://api.listenbrainz.org', gap=0)
        self.assertEqual(scrobble.load_queue(self.dir), [])

        # Cross-origin redirect is refused so Authorization header never leaks to another host
        self.lb.submit_handler = lambda req: (302, {}, {'Location': 'https://example.invalid/steal'})
        redir = scrobble.submit_playing_now(self.dir, minimal, api_base=self.lb.base_url)
        self.assertFalse(redir['ok'])
        self.assertIn('302', redir['error'])
        self.assertNotIn(FAKE_TOKEN, redir['error'])

    def test_playing_now_omits_listened_at_and_never_queues(self):
        self._enable()
        res = scrobble.submit_playing_now(self.dir, self.sample_track, api_base=self.lb.base_url)
        self.assertTrue(res['ok'])
        self.assertEqual(len(self.lb.requests), 1)
        body = self.lb.requests[0]['body']
        self.assertEqual(body['listen_type'], 'playing_now')
        self.assertNotIn('listened_at', body['payload'][0])
        self.assertEqual(body['payload'][0]['track_metadata']['artist_name'], 'Daft Punk')

        # Network error does not queue playing_now
        err = scrobble.submit_playing_now(self.dir, self.sample_track, api_base=_unused_local_url(), timeout=0.3)
        self.assertFalse(err['ok'])
        self.assertEqual(scrobble.load_queue(self.dir), [])

    def test_saving_settings_retries_while_another_program_has_the_file_open(self):
        real_replace = os.replace
        attempts = {'n': 0}

        def flaky(src, dst):
            attempts['n'] += 1
            if attempts['n'] <= 2:
                raise PermissionError('antivirus holds the file')
            return real_replace(src, dst)

        with mock.patch('os.replace', side_effect=flaky), mock.patch('time.sleep'):
            scrobble.save_settings(self.dir, enabled=True, token=FAKE_TOKEN)
        self.assertTrue(scrobble.load_settings(self.dir)['enabled'])
        self.assertEqual(attempts['n'], 3)

    def test_playing_now_is_off_by_default_until_opted_in(self):
        self.assertFalse(scrobble.DEFAULT_SETTINGS['playing_now'])
        self.assertFalse(scrobble.load_settings(self.dir)['playing_now'])
        scrobble.save_settings(self.dir, enabled=True, token=FAKE_TOKEN)
        res = scrobble.submit_playing_now(self.dir, self.sample_track, api_base=self.lb.base_url)
        self.assertEqual(res['status'], 'disabled')
        self.assertEqual(self.lb.requests, [])
        scrobble.save_settings(self.dir, playing_now=True)
        sent = scrobble.submit_playing_now(self.dir, self.sample_track, api_base=self.lb.base_url)
        self.assertTrue(sent['ok'])
        self.assertEqual(len(self.lb.requests), 1)

    def test_401_stops_retrying_and_reports_until_new_token_saved(self):
        self._enable(token='bad-token-12345')
        # Queue 3 listens while server is temporarily down (503)
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        for i in range(3):
            scrobble.submit_listen(self.dir, {'artist': 'A', 'title': f'Track {i}'},
                                   1700000100 + i * 100, api_base=self.lb.base_url, gap=0)
        self.assertEqual(len(scrobble.load_queue(self.dir)), 3)
        self.lb.requests.clear()
        self.lb.submit_handler = None

        # Flush hits 401 on the first item and stops immediately (only 1 request, not 3)
        res = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertFalse(res['ok'])
        self.assertTrue(res['auth_error'])
        self.assertEqual(res['status'], 'auth_error')
        self.assertEqual(res['sent'], 0)
        self.assertEqual(res['queued'], 3)
        self.assertEqual(len(self.lb.requests), 1)

        # Further flush and submit_listen do not hammer the server while auth_error is set
        res2 = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res2['auth_error'])
        res3 = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'Track 3'},
                                      1700000400, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res3['auth_error'])
        self.assertEqual(res3['queued'], 4)
        self.assertEqual(len(self.lb.requests), 1)

        # Saving a valid token clears auth_error and lets flush_queue send all 4 in order
        scrobble.save_settings(self.dir, token=FAKE_TOKEN)
        res4 = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res4['ok'])
        self.assertFalse(res4['auth_error'])
        self.assertEqual(res4['sent'], 4)
        self.assertEqual(res4['queued'], 0)
        sent_titles = [r['body']['payload'][0]['track_metadata']['track_name'] for r in self.lb.requests[1:]]
        self.assertEqual(sent_titles, ['Track 0', 'Track 1', 'Track 2', 'Track 3'])

    def test_network_error_queues_and_retries_in_order_without_losing_on_crash(self):
        self._enable()
        # Server errors (503) and dropped connections (mid-submit crash) keep listens queued in order
        self.lb.submit_handler = lambda req: (503, {'error': 'busy'}, {})
        r1 = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'First'}, 1700001000, api_base=self.lb.base_url, gap=0)
        self.assertFalse(r1['ok'])
        self.assertEqual(r1['status'], 'queued')

        # Simulate dropped connection mid-submit
        self.lb.submit_handler = lambda req: None
        r2 = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'Second'}, 1700001200, api_base=self.lb.base_url, gap=0)
        self.assertFalse(r2['ok'])
        self.assertEqual(r2['queued'], 2)

        r3 = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'Third'}, 1700001400, api_base=_unused_local_url(), timeout=0.3, gap=0)
        self.assertFalse(r3['ok'])
        self.assertEqual(r3['queued'], 3)

        # Partial recovery: First succeeds, Second fails 500 -> First removed, Second and Third kept
        calls = {'n': 0}

        def fail_on_second(req):
            calls['n'] += 1
            if calls['n'] == 1:
                return 200, {'status': 'ok'}, {}
            return 500, {'error': 'server error'}, {}

        self.lb.requests.clear()
        self.lb.submit_handler = fail_on_second
        partial = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertFalse(partial['ok'])
        self.assertEqual(partial['sent'], 1)
        self.assertEqual(partial['queued'], 2)

        # Full recovery: sends Second then Third in exact order without duplicating First
        self.lb.submit_handler = None
        done = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertTrue(done['ok'])
        self.assertEqual(done['sent'], 2)
        self.assertEqual(done['queued'], 0)
        sent_ok = [
            r['body']['payload'][0]['track_metadata']['track_name']
            for r in self.lb.requests
        ]
        # Requests were: First (200), Second (500), Second (200), Third (200)
        self.assertEqual(sent_ok, ['First', 'Second', 'Second', 'Third'])

    def test_concurrent_append_during_submit_is_not_lost(self):
        self._enable()
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'One'}, 1700002000, api_base=self.lb.base_url, gap=0)
        self.lb.requests.clear()
        appended = {'done': False}

        def append_while_in_flight(req):
            if not appended['done']:
                appended['done'] = True
                scrobble._enqueue_item(self.dir, {
                    'listened_at': 1700002100,
                    'track_metadata': {'artist_name': 'A', 'track_name': 'Two'},
                })
            return 200, {'status': 'ok'}, {}

        self.lb.submit_handler = append_while_in_flight
        res = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res['ok'])
        self.assertEqual(res['sent'], 2)
        self.assertEqual(scrobble.load_queue(self.dir), [])
        titles = [r['body']['payload'][0]['track_metadata']['track_name'] for r in self.lb.requests]
        self.assertEqual(titles, ['One', 'Two'])

    def test_no_duplicates_offline_or_online(self):
        self._enable()
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        # Same track + same timestamp twice while offline -> queued only once
        scrobble.submit_listen(self.dir, self.sample_track, 1700003000, api_base=self.lb.base_url, gap=0)
        scrobble.submit_listen(self.dir, self.sample_track, 1700003000, api_base=self.lb.base_url, gap=0)
        self.assertEqual(len(scrobble.load_queue(self.dir)), 1)
        self.lb.requests.clear()
        self.lb.submit_handler = None

        # Flush sends once
        res = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res['sent'], 1)
        self.assertEqual(len(self.lb.requests), 1)

        # Submitting exact same track + timestamp again online is ignored as duplicate
        dup = scrobble.submit_listen(self.dir, self.sample_track, 1700003000, api_base=self.lb.base_url, gap=0)
        self.assertTrue(dup['ok'])
        self.assertEqual(dup['status'], 'duplicate')
        self.assertEqual(len(self.lb.requests), 1)

        # Same track played again at a later timestamp IS submitted
        again = scrobble.submit_listen(self.dir, self.sample_track, 1700003400, api_base=self.lb.base_url, gap=0)
        self.assertTrue(again['ok'])
        self.assertEqual(again['sent'], 1)
        self.assertEqual(len(self.lb.requests), 2)

    def test_token_never_appears_in_logs_errors_urls_cli_or_queue_file(self):
        self._enable(token=FAKE_TOKEN)
        capture = _LogCapture()
        scrobble.log.addHandler(capture)
        prev_level = scrobble.log.level
        scrobble.log.setLevel(logging.DEBUG)
        self.addCleanup(scrobble.log.removeHandler, capture)
        self.addCleanup(scrobble.log.setLevel, prev_level)

        # Even if the server echoes the token in an error response, it must be scrubbed everywhere
        self.lb.submit_handler = lambda req: (401, {'error': f'bad auth {FAKE_TOKEN}'}, {})
        res = scrobble.submit_listen(self.dir, self.sample_track, 1700004000, api_base=self.lb.base_url, gap=0)
        self.assertTrue(res['auth_error'])
        self.assertNotIn(FAKE_TOKEN, json.dumps(res))

        # Queue file must never contain the token
        with open(os.path.join(self.dir, scrobble.QUEUE_FILE), encoding='utf-8') as f:
            queue_text = f.read()
        self.assertNotIn(FAKE_TOKEN, queue_text)

        # Logs must never contain the token
        self.assertTrue(capture.messages)
        for msg in capture.messages:
            self.assertNotIn(FAKE_TOKEN, msg)

        # URLs must never contain the token
        for req in self.lb.requests:
            self.assertNotIn(FAKE_TOKEN, req['path'])

        # CLI output (stdout + stderr) must never contain the token
        out, err = io.StringIO(), io.StringIO()
        self.lb.validate_handler = lambda req: (500, {'error': f'oops {FAKE_TOKEN}'}, {})
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = scrobble.main(['--data-dir', self.dir, '--check-token'], api_base=self.lb.base_url, gap=0)
        self.assertEqual(code, 1)
        self.assertNotIn(FAKE_TOKEN, out.getvalue())
        self.assertNotIn(FAKE_TOKEN, err.getvalue())

        # Settings file permissions on POSIX must be owner-only (0600)
        if os.name != 'nt':
            mode = stat.S_IMODE(os.stat(os.path.join(self.dir, scrobble.SETTINGS_FILE)).st_mode)
            self.assertEqual(mode, 0o600)

    def test_half_length_or_four_minute_rule_and_skips_never_count(self):
        # Standard 3m20s track (200s): half is 100s
        self.assertFalse(scrobble.counts_as_listen(99.9, 200.0))
        self.assertTrue(scrobble.counts_as_listen(100.0, 200.0))

        # Long 10-minute track (600s): 4-minute cap (240s) comes before half (300s)
        self.assertFalse(scrobble.counts_as_listen(239.9, 600.0))
        self.assertTrue(scrobble.counts_as_listen(240.0, 600.0))

        # Short 1-minute track (60s): half is 30s
        self.assertFalse(scrobble.counts_as_listen(29.9, 60.0))
        self.assertTrue(scrobble.counts_as_listen(30.0, 60.0))

        # Short tracks: never under 30 s, the same rule the player uses before it sends a play
        self.assertFalse(scrobble.counts_as_listen(25.0, 40.0))
        self.assertFalse(scrobble.counts_as_listen(20.0, 20.0))
        self.assertTrue(scrobble.counts_as_listen(30.0, 40.0))
        # Fractions count: 90.8 s of 181 s is past half
        self.assertTrue(scrobble.counts_as_listen(90.8, 181.0))

        # Unknown duration: requires 4 minutes
        self.assertFalse(scrobble.counts_as_listen(239.0, None))
        self.assertTrue(scrobble.counts_as_listen(240.0, None))
        self.assertFalse(scrobble.counts_as_listen(100.0, 0))

        # Skips never count, even past the threshold
        self.assertFalse(scrobble.counts_as_listen(250.0, 300.0, skipped=True))
        self.assertFalse(scrobble.counts_as_listen(300.0, 300.0, skipped=True))

        # Bad/edge inputs never count
        for bad in (0, -10, None, True, math.nan, math.inf):
            self.assertFalse(scrobble.counts_as_listen(bad, 200.0))

        # End-to-end via submit_listen
        self._enable()
        short_play = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'B', 'duration': 200.0},
                                            1700005000, played=99.0, api_base=self.lb.base_url, gap=0)
        self.assertEqual(short_play['status'], 'ignored')
        skipped = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'B', 'duration': 200.0},
                                         1700005100, played=180.0, skipped=True, api_base=self.lb.base_url, gap=0)
        self.assertEqual(skipped['status'], 'ignored')
        self.assertEqual(self.lb.requests, [])
        self.assertEqual(scrobble.load_queue(self.dir), [])

        qualifies = scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'B', 'duration': 600.0},
                                           1700005200, played=240.0, api_base=self.lb.base_url, gap=0)
        self.assertTrue(qualifies['ok'])
        self.assertEqual(qualifies['sent'], 1)
        self.assertEqual(len(self.lb.requests), 1)

    def test_check_token_valid_invalid_and_empty(self):
        valid = scrobble.check_token(FAKE_TOKEN, data_dir=self.dir, api_base=self.lb.base_url)
        self.assertEqual(valid, {'ok': True, 'valid': True, 'user_name': 'test_listener', 'error': None})
        self.assertEqual(self.lb.requests[0]['path'], '/1/validate-token')
        self.assertEqual(self.lb.requests[0]['headers']['authorization'], f'Token {FAKE_TOKEN}')

        invalid = scrobble.check_token('wrong-token', data_dir=self.dir, api_base=self.lb.base_url)
        self.assertEqual(invalid, {'ok': True, 'valid': False, 'user_name': None, 'error': 'invalid token'})

        empty = scrobble.check_token('   ', data_dir=self.dir, api_base=self.lb.base_url)
        self.assertEqual(empty, {'ok': True, 'valid': False, 'user_name': None, 'error': 'empty token'})
        self.assertEqual(len(self.lb.requests), 2)

    def test_rate_limit_header_and_400_drop(self):
        self._enable()
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'One'}, 1700006000, api_base=self.lb.base_url, gap=0)
        scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'Two'}, 1700006100, api_base=self.lb.base_url, gap=0)
        self.lb.requests.clear()

        # X-RateLimit-Remaining: 0 with long Reset-In pauses cleanly without blocking
        self.lb.submit_handler = lambda req: (200, {'status': 'ok'}, {
            'X-RateLimit-Remaining': '0',
            'X-RateLimit-Reset-In': '30',
        })
        res = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res['status'], 'rate_limited')
        self.assertEqual(res['sent'], 1)
        self.assertEqual(res['queued'], 1)

        # HTTP 400 drops malformed listen so subsequent items are not blocked forever
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        scrobble.submit_listen(self.dir, {'artist': 'A', 'title': 'Three'}, 1700006200, api_base=self.lb.base_url, gap=0)
        self.lb.submit_handler = lambda req: (
            (400, {'error': 'bad json'}, {})
            if req['body']['payload'][0]['track_metadata']['track_name'] == 'Two'
            else (200, {'status': 'ok'}, {})
        )
        res2 = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertEqual(res2['sent'], 1)
        self.assertEqual(res2['queued'], 0)

    def test_cli_entry_points_and_corrupt_files(self):
        # Corrupt JSON files never crash
        with open(os.path.join(self.dir, scrobble.SETTINGS_FILE), 'w', encoding='utf-8') as f:
            f.write('{corrupt')
        with open(os.path.join(self.dir, scrobble.QUEUE_FILE), 'w', encoding='utf-8') as f:
            f.write('not json')
        self.assertFalse(scrobble.enabled(self.dir))
        self.assertEqual(scrobble.load_queue(self.dir), [])

        # Disabled CLI --listen does not touch taste.db or network
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scrobble.main(['--data-dir', self.dir, '--listen', r'C:\Music\x.flac'], api_base=self.lb.base_url, gap=0)
        self.assertEqual(code, 0)
        self.assertFalse(os.path.exists(os.path.join(self.dir, 'taste.db')))
        self.assertEqual(self.lb.requests, [])

        # Enabled CLI with store-backed track lookup
        self._enable()
        song_path = r'C:\Music\Daft Punk - Digital Love.flac'
        store = Store(os.path.join(self.dir, 'taste.db'))
        store.upsert_track(song_path, artist='Daft Punk', title='Digital Love', album='Discovery', duration=301.2)
        store.close()

        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scrobble.main(['--data-dir', self.dir, '--playing-now', song_path], api_base=self.lb.base_url, gap=0)
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out.getvalue())['status'], 'sent')

        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scrobble.main([
                '--data-dir', self.dir, '--listen', song_path, '--played', '160', '--at', '1700007000',
            ], api_base=self.lb.base_url, gap=0)
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out.getvalue())['sent'], 1)

        # CLI --check-token reads token from scrobble.json (never argv)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scrobble.main(['--data-dir', self.dir, '--check-token'], api_base=self.lb.base_url, gap=0)
        self.assertEqual(code, 0)
        self.assertTrue(json.loads(out.getvalue())['valid'])

        # CLI --check-token --stdin reads token from stdin
        out = io.StringIO()
        with mock.patch('sys.stdin', io.StringIO(FAKE_TOKEN + '\n')), contextlib.redirect_stdout(out):
            code = scrobble.main(['--data-dir', self.dir, '--check-token', '--stdin'], api_base=self.lb.base_url, gap=0)
        self.assertEqual(code, 0)
        self.assertTrue(json.loads(out.getvalue())['valid'])

    def _cli(self, *argv):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scrobble.main(['--data-dir', self.dir, *argv])
        return code, out.getvalue()

    def test_flush_preserves_legacy_listenbrainz_queue(self):
        # Legacy v1 queue entries (no 'service' field, 3-element recent list) belong to listenbrainz
        with open(os.path.join(self.dir, scrobble.QUEUE_FILE), 'w', encoding='utf-8') as f:
            json.dump({
                'version': 1,
                'items': [{
                    'listened_at': 1700070000,
                    'track_metadata': {'artist_name': 'LB Artist', 'track_name': 'Legacy Song'},
                }, {
                    'service': 'lastfm',
                    'listened_at': 1700070200,
                    'track_metadata': {'artist_name': 'LFM Artist', 'track_name': 'Lastfm Only'},
                }],
                'recent': [[1700069000, 'lb artist', 'already sent']],
            }, f)

        # Queue one more ListenBrainz listen while ListenBrainz is down
        scrobble.save_settings(self.dir, service='listenbrainz', enabled=True, token=FAKE_TOKEN)
        self.lb.submit_handler = lambda r: (503, {'error': 'down'}, {})
        scrobble.submit_listen(
            self.dir, {'artist': 'LB Artist', 'title': 'Second LB'}, 1700070100,
            api_base=self.lb.base_url, gap=0,
        )
        self.assertEqual(len(scrobble.load_queue(self.dir, service='listenbrainz')), 2)

        self.assertEqual(scrobble.get_status(self.dir)['queued'], 2)
        self.lb.submit_handler = None
        self.lb.requests.clear()
        lb_done = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=0)
        self.assertEqual(lb_done['sent'], 2)
        self.assertEqual(lb_done['queued'], 0)
        sent_titles = [r['body']['payload'][0]['track_metadata']['track_name'] for r in self.lb.requests]
        self.assertEqual(sent_titles, ['Legacy Song', 'Second LB'])

    def test_cli_turns_scrobbling_on_and_off(self):
        self._enable()
        code, text = self._cli('--set-enabled', 'off')
        self.assertEqual(code, 0)
        self.assertFalse(json.loads(text)['enabled'])
        self.assertFalse(scrobble.load_settings(self.dir)['enabled'])
        code, text = self._cli('--set-enabled', 'on')
        self.assertEqual(code, 0)
        self.assertTrue(json.loads(text)['enabled'])
        self.assertEqual(self._cli('--set-enabled', 'maybe')[0], 2)  # only on or off
        self._cli('--set-enabled', 'off')  # off means nothing is queued or sent
        self.assertEqual(scrobble.submit_listen(self.dir, self.sample_track, 1700000000, played=250,
                                                api_base=self.lb.base_url)['status'], 'disabled')
        self.assertEqual(self.lb.requests, [])

    def test_listenbrainz_login_checks_the_token_then_turns_scrobbling_on(self):
        bad = scrobble.listenbrainz_login(self.dir, 'wrong-token', api_base=self.lb.base_url)
        self.assertFalse(bad['ok'])
        self.assertEqual(bad['error'], 'invalid token')
        self.assertFalse(scrobble.get_status(self.dir)['connected'])  # a wrong token is not saved
        self.assertFalse(scrobble.listenbrainz_login(self.dir, '  ', api_base=self.lb.base_url)['ok'])
        good = scrobble.listenbrainz_login(self.dir, FAKE_TOKEN, api_base=self.lb.base_url)
        self.assertEqual((good['ok'], good['user_name']), (True, 'test_listener'))
        status = scrobble.get_status(self.dir)
        self.assertEqual((status['service'], status['enabled'], status['connected'], status['user']),
                         ('listenbrainz', True, True, 'test_listener'))
        self.assertNotIn(FAKE_TOKEN, json.dumps(good))

    def test_cli_login_reads_the_token_from_stdin_and_never_prints_it(self):
        out = io.StringIO()
        with mock.patch('sys.stdin', io.StringIO(FAKE_TOKEN + '\n')), contextlib.redirect_stdout(out):
            code = scrobble.main(['--data-dir', self.dir, '--listenbrainz-login', '--stdin'], api_base=self.lb.base_url)
        self.assertEqual(code, 0)
        self.assertTrue(json.loads(out.getvalue())['ok'])
        self.assertNotIn(FAKE_TOKEN, out.getvalue())
        self.assertTrue(scrobble.get_status(self.dir)['connected'])
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(self._cli('--check-token', '--token', 'x')[0], 2)

    def test_disconnect_forgets_the_listenbrainz_account_and_queue(self):
        scrobble.save_settings(self.dir, service='listenbrainz', enabled=True, token=FAKE_TOKEN, user='test_listener')
        meta = {'artist_name': 'Artist', 'track_name': 'Track'}
        scrobble._enqueue_item(self.dir, {'service': 'listenbrainz', 'listened_at': 1700000100, 'track_metadata': meta})
        code, text = self._cli('--disconnect')
        self.assertEqual(code, 0)
        status = json.loads(text)
        self.assertEqual((status['enabled'], status['connected'], status['user']), (False, False, ''))
        settings = scrobble.load_settings(self.dir)
        self.assertEqual(settings['token'], '')
        self.assertEqual(len(scrobble.load_queue(self.dir, service='listenbrainz')), 0)
        with open(os.path.join(self.dir, 'scrobble.json'), encoding='utf-8') as f:
            self.assertNotIn(FAKE_TOKEN, f.read())
        self.assertNotIn(FAKE_TOKEN, text)
        self.assertEqual(self._cli('--disconnect')[0], 0)  # twice is fine

    def test_locked_or_damaged_files_protect_saved_data_while_status_and_listen_never_raise(self):
        scrobble.save_settings(self.dir, enabled=True, token=FAKE_TOKEN, user='listener')
        item = {'service': 'listenbrainz', 'listened_at': 1700000100,
                'track_metadata': {'artist_name': 'Artist', 'track_name': 'Track'}}
        scrobble._enqueue_item(self.dir, item)
        settings_path = os.path.join(self.dir, scrobble.SETTINGS_FILE)
        queue_path = os.path.join(self.dir, scrobble.QUEUE_FILE)
        real_open = open

        def locked_for(blocked):
            blocked = os.path.abspath(blocked)

            def fake_open(target, *args, **kwargs):
                if isinstance(target, (str, os.PathLike)) and os.path.abspath(os.fspath(target)) == blocked:
                    raise PermissionError('locked')
                return real_open(target, *args, **kwargs)
            return fake_open

        with mock.patch('builtins.open', side_effect=locked_for(settings_path)):
            with self.assertRaises(PermissionError):
                scrobble.save_settings(self.dir, enabled=False)
            self.assertFalse(scrobble.enabled(self.dir))
            self.assertEqual(scrobble.get_status(self.dir)['connected'], False)
            res = scrobble.submit_listen(self.dir, self.sample_track, 1700000200, api_base=self.lb.base_url, gap=0)
            self.assertEqual(res['status'], 'disabled')
        self.assertEqual(scrobble.load_settings(self.dir)['token'], FAKE_TOKEN)

        with mock.patch('builtins.open', side_effect=locked_for(queue_path)):
            with self.assertRaises(PermissionError):
                scrobble._enqueue_item(self.dir, {
                    'service': 'listenbrainz', 'listened_at': 1700000300,
                    'track_metadata': {'artist_name': 'Artist', 'track_name': 'Second'},
                })
            with self.assertRaises(PermissionError):
                scrobble._pop_items(self.dir, [scrobble._item_key(item)], record_recent=True)
            self.assertEqual(scrobble.get_status(self.dir)['queued'], 0)
            self.assertEqual(scrobble.load_queue(self.dir), [])
        self.assertEqual(len(scrobble.load_queue(self.dir)), 1)

        with open(settings_path, 'w', encoding='utf-8') as f:
            f.write('{corrupt-settings')
        scrobble.save_settings(self.dir, enabled=False)
        with open(settings_path + '.damaged', encoding='utf-8') as f:
            self.assertEqual(f.read(), '{corrupt-settings')

        with open(queue_path, 'w', encoding='utf-8') as f:
            f.write('{corrupt-queue')
        scrobble._enqueue_item(self.dir, item)
        with open(queue_path + '.damaged', encoding='utf-8') as f:
            self.assertEqual(f.read(), '{corrupt-queue')

    def test_cli_status_reconfigures_stdout_to_utf8_for_non_latin_names(self):
        scrobble.save_settings(self.dir, enabled=True, token=FAKE_TOKEN, user='テスト太郎・Café')
        raw = io.BytesIO()
        wrapper = io.TextIOWrapper(raw, encoding='cp1252')
        with contextlib.redirect_stdout(wrapper):
            code = scrobble.main(['--data-dir', self.dir, '--status'])
        wrapper.flush()
        self.assertEqual(code, 0)
        decoded = raw.getvalue().decode('utf-8')
        self.assertEqual(json.loads(decoded), scrobble.get_status(self.dir))
        self.assertEqual(json.loads(decoded)['user'], 'テスト太郎・Café')

    def test_running_flush_touches_lock_so_second_flush_does_not_take_over(self):
        self._enable()
        self.lb.submit_handler = lambda req: (503, {'error': 'down'}, {})
        for i in range(3):
            scrobble.submit_listen(
                self.dir, {'artist': 'A', 'title': f'Queued {i}'},
                1700008000 + i * 100, api_base=self.lb.base_url, gap=0,
            )
        self.lb.requests.clear()

        clock = [time.time()]
        calls = {'n': 0}
        second_result = {}

        def fake_sleep(seconds):
            clock[0] += seconds

        def handler(req):
            with self.lb.lock:
                calls['n'] += 1
                num = calls['n']
            if num == 2:
                # 80 s since flush start (> 60 s stale), but only 40 s since pass 2 touched the lock.
                clock[0] += 40.0
                second_result['res'] = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=40.0)
            return 200, {'status': 'ok'}, {}

        self.lb.submit_handler = handler
        with mock.patch('time.time', side_effect=lambda: clock[0]), \
                mock.patch('time.sleep', side_effect=fake_sleep):
            first = scrobble.flush_queue(self.dir, api_base=self.lb.base_url, gap=40.0)

        self.assertTrue(first['ok'])
        self.assertEqual(first['sent'], 3)
        self.assertEqual(second_result['res']['status'], 'busy')
        self.assertEqual(second_result['res']['sent'], 0)
        sent_titles = [r['body']['payload'][0]['track_metadata']['track_name'] for r in self.lb.requests]
        self.assertEqual(sent_titles, ['Queued 0', 'Queued 1', 'Queued 2'])


if __name__ == '__main__':
    unittest.main()
