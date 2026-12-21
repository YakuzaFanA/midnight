"""Phone sync: the Python tests (engine/test_phone_sync.py) run against the Rust server, then made-up libraries merged
by both engines.

    python phone_compare.py [rounds]
"""
import hashlib
import http.client
import json
import os
import random
import shutil
import ssl
import socket
import sys
import tempfile
import time
import unittest
from contextlib import contextmanager
from pathlib import Path
from unittest import mock

from compare_common import call    # first: it puts the Python engine on the path
import phone_sync
from store import Store

PythonData = phone_sync.SyncData
python_scan = phone_sync.scan_folders
real_patch_object = mock.patch.object


def phone(folder, mode, **more):
    return call(dict(more, call='phone', mode=mode, data_dir=str(folder)))


class RustData:
    def __init__(self, folder):
        self.folder = folder

    def merge(self, body):
        answer = phone(self.folder, 'merge', body=json.dumps(body))
        if answer.get('error') == 'invalid sync data':
            raise ValueError(answer['error'])
        assert 'error' not in answer, answer
        return answer

    @staticmethod
    def final_path(target, name):
        return phone('.', 'final_path', target=target, name='' if name is None else name)['path']


class Stopping:
    def __init__(self, server):
        self.server = server

    def set(self):
        phone(self.server.folder, 'stop')


RUNNING = []


class RustServer:
    def __init__(self, address, folder, **more):
        self.folder = folder
        answer = phone(folder, 'start', bind=f'{address[0]}:{address[1]}', **more)
        assert 'error' not in answer, answer
        self.server_address = (address[0], answer['port'])
        self.code, self.fingerprint = answer['code'], answer['fingerprint']
        self.stopping = Stopping(self)
        RUNNING.append(self)

    @property
    def secret(self):
        return phone_sync.text(Path(self.folder) / 'phone_sync.secret').strip()

    def run(self):
        while phone(self.folder, 'status')['running']:
            time.sleep(0.02)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        phone(self.folder, 'stop')


@contextmanager
def keep_free(value):
    for server in RUNNING:
        phone(server.folder, 'keep_free', keep_free=value)
    try:
        yield
    finally:
        for server in RUNNING:
            phone(server.folder, 'keep_free')


def patch_object(target, name, *args, **kwargs):
    if target is phone_sync and name == 'KEEP_FREE':
        return keep_free(args[0])
    return real_patch_object(target, name, *args, **kwargs)


def scan_folders(folder, stopping):
    # a test that fakes ffprobe can only fake the Python one
    if isinstance(phone_sync.library.probe_tags, type(lambda: 0)) and phone_sync.library.probe_tags.__name__ == '<lambda>':
        return python_scan(folder, stopping)
    assert 'error' not in phone(folder, 'scan')


phone_sync.SyncData, phone_sync.PhoneSyncServer, phone_sync.scan_folders = RustData, RustServer, scan_folders
mock.patch.object = patch_object
import test_phone_sync    # noqa: E402  (takes the Rust classes from phone_sync)

# The rest of its tests look inside the Python server or set its fields; what they check is below or in the Rust tests
FROM_PYTHON = ['test_phone_song_arrives_in_parts_and_then_merges', 'test_phone_songs_keep_their_file_names_but_never_leave_the_folder',
               'test_catalog_includes_songs_added_only_to_a_user_playlist', 'test_what_was_removed_on_the_pc_does_not_come_back',
               'test_pinned_pairing_merge_twice_and_resume', 'test_songs_the_pc_has_elsewhere_or_cannot_read_are_not_sent_again',
               'test_a_song_whose_folder_was_moved_is_not_sent_again', 'test_songs_already_in_the_folder_are_not_sent_again',
               'test_another_song_of_the_same_size_and_length_is_sent_and_never_credited_to_the_pc_song',
               'test_guessing_the_code_stops_the_server', 'test_reserved_names_fallback_works_without_os_path_isreserved']


class RustOnly(unittest.TestCase):
    def test_the_certificate_the_python_made_is_kept(self):
        with tempfile.TemporaryDirectory() as tmp:
            _, fingerprint = phone_sync.tls(Path(tmp))
            with RustServer(('127.0.0.1', 0), Path(tmp)) as server:
                self.assertEqual(fingerprint, server.fingerprint)
                client = ssl.create_default_context()
                client.check_hostname, client.verify_mode = False, ssl.CERT_NONE
                with client.wrap_socket(socket.create_connection(server.server_address, timeout=5)) as sock:
                    self.assertEqual(fingerprint, hashlib.sha256(sock.getpeercert(True)).hexdigest())

    def test_a_new_certificate_and_the_code(self):
        with tempfile.TemporaryDirectory() as tmp:
            with RustServer(('127.0.0.1', 0), Path(tmp)) as server:
                first = server.fingerprint
                self.assertRegex(server.code, '^[2-9A-HJ-NP-Z]{10}$')
                value = 0
                for letter in server.code:
                    value = value << 5 | phone_sync.LETTERS.index(letter)
                address = [int(p) for p in (phone_sync.lan_address() or '127.0.0.1').split('.')]
                self.assertEqual(address[2] << 8 | address[3], value >> 34)
            with RustServer(('127.0.0.1', 0), Path(tmp)) as server:
                self.assertEqual(first, server.fingerprint)

    def test_damaged_seen_file_is_kept(self):
        with tempfile.TemporaryDirectory() as tmp:
            seen = Path(tmp) / 'phone_sync_seen.json'
            seen.write_text('{corrupt', encoding='utf-8')
            RustData(Path(tmp)).merge(dict(version=1, liked=[], playlists=[], plays=[], songs={}))
            self.assertEqual('{corrupt', (Path(tmp) / 'phone_sync_seen.json.damaged').read_text(encoding='utf-8'))

    def test_one_title_at_another_length_is_another_song(self):
        for gap, wanted in ((1500, 1), (5000, 2)):
            with tempfile.TemporaryDirectory() as tmp:
                songs = {letter * 64: dict(title='Same', artist='Band', album='', durationMs=length, size=size, extension='flac')
                         for letter, length, size in (('a', 200000, 1000), ('b', 200000 + gap, 2000))}
                (Path(tmp) / 'music_dirs.txt').write_text(tmp, encoding='utf-8')
                answer = RustData(Path(tmp)).merge(dict(version=1, liked=list(songs), playlists=[], plays=[], songs=songs))
                self.assertEqual(wanted, len(answer['wanted']), answer)

    def test_a_slow_sender_does_not_hold_the_server(self):
        with tempfile.TemporaryDirectory() as tmp:
            server = RustServer(('127.0.0.1', 0), Path(tmp))
            with socket.create_connection(server.server_address, timeout=5) as sock:
                sock.sendall(b'\x16\x03\x01\x40\x00')    # the start of a long TLS greeting, never finished
                time.sleep(0.5)
                sock.sendall(b'\x01')
                started = time.monotonic()
                phone(tmp, 'stop')
                self.assertLess(time.monotonic() - started, 3, 'stop waited for the slow sender')

    def test_no_room_is_told_while_the_phone_is_still_sending(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder, size = Path(tmp), 16 * 1024 * 1024
            (folder / 'music_dirs.txt').write_text(tmp, encoding='utf-8')
            (folder / 'phone_sync.secret').write_text('secret', encoding='utf-8')
            song = 'a' * 64
            fp = dict(title='Big', artist='', album='', durationMs=1000, size=size, extension='flac')
            with RustServer(('127.0.0.1', 0), folder, keep_free=1 << 62) as server:
                def ask(method, route, body, headers=()):
                    connection = http.client.HTTPSConnection(*server.server_address, timeout=20,
                                                             context=ssl._create_unverified_context())
                    try:
                        connection.request(method, route, body, {'Authorization': 'Bearer secret', **dict(headers)})
                        return connection.getresponse().status
                    finally:
                        connection.close()
                self.assertEqual(200, ask('POST', '/sync', json.dumps(dict(version=1, liked=[], playlists=[], plays=[],
                                                                           songs={song: fp}))))
                self.assertEqual(507, ask('PUT', '/song/' + song, bytes(size), {'Content-Range': f'bytes 0-{size - 1}/{size}'}))

    def test_hostile_requests(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'phone_sync.secret').write_text('secret', encoding='utf-8')
            with RustServer(('127.0.0.1', 0), folder) as server:
                client = ssl.create_default_context()
                client.check_hostname, client.verify_mode = False, ssl.CERT_NONE

                def send(raw):
                    try:
                        with client.wrap_socket(socket.create_connection(server.server_address, timeout=15)) as sock:
                            sock.sendall(raw)
                            answer = b''
                            while part := sock.recv(4096):
                                answer += part
                            return answer.split(b' ')[1] if answer else b''
                    except (OSError, ssl.SSLError):
                        return b''

                auth = b'Authorization: Bearer secret\r\n'
                self.assertEqual(b'401', send(b'POST /sync HTTP/1.1\r\n\r\n'))
                self.assertEqual(b'401', send(b'GET /song/x HTTP/1.1\r\nAuthorization: Bearer secre\r\n\r\n'))
                for length in (b'-1', b'0', b'99999999999', b'abc'):
                    self.assertEqual(b'400', send(b'POST /sync HTTP/1.1\r\n' + auth + b'Content-Length: ' + length + b'\r\n\r\n'))
                for body in (b'{', b'[]', b'{"version":2}', b'{"version":1,"songs":[],"liked":[],"playlists":[],"plays":[]}',
                             b'[' * 100000):
                    head = b'POST /sync HTTP/1.1\r\n' + auth + b'Content-Length: %d\r\n\r\n' % len(body)
                    self.assertEqual(b'400', send(head + body), body[:40])
                self.assertEqual(b'404', send(b'GET /song/../phone_sync.secret HTTP/1.1\r\n' + auth + b'\r\n'))
                self.assertEqual(b'404', send(b'PUT /song/' + b'a' * 64 + b' HTTP/1.1\r\n' + auth + b'\r\n'))
                self.assertEqual(b'', send(b'x' * 100_000))    # headers that never end
                self.assertEqual(b'', send(b'nonsense\r\n\r\n'))
                self.assertEqual(b'401', send(b'POST /sync HTTP/1.1\r\n\r\n'), 'the server is still there')


TITLES = ['Rain', 'Rain (Live)', 'Night Drive', 'Forget You', 'ü 曲', '']
ARTISTS = ['Band', 'Band Two', 'Someone', '山下達郎', '']


def made_up(rng, folder, music):
    os.makedirs(music)
    paths = []
    store = Store(str(folder / 'taste.db'))
    for i in range(rng.randint(0, 12)):
        path = music / f'{rng.choice("Ab")}{i}.{rng.choice(["mp3", "flac", "wav", "txt"])}'
        if rng.random() < .85:
            path.write_bytes(b'x' * rng.choice([0, 5, 50, 70]))
        paths.append(str(path))
        if rng.random() < .8:
            store.upsert_track(str(path), title=rng.choice(TITLES), artist=rng.choice(ARTISTS), album=rng.choice(['A', '']),
                               genre=rng.choice(['Pop', None]), duration=rng.choice([None, 0, 60.0, 60.05, 61.4, 200.0005]))
    store.close()
    some = lambda n: rng.sample(paths, min(len(paths), rng.randint(0, n)))    # noqa: E731
    row = lambda p: f'T\t{p}\t{rng.choice(TITLES)}\t{rng.choice(ARTISTS)}\tPop\t0\t{rng.choice(["60", "x", "-4"])}\t\tAl\n'    # noqa: E731
    files = {
        'music_dirs.txt': f'# mine\n{music}\n' if rng.random() < .9 else '',
        'home.tsv': 'P\tYour songs\tlibrary\n' + ''.join(map(row, some(6))),
        'user_playlists.tsv': ''.join(f'P\t{n}\tuser\n' + ''.join(map(row, some(4))) for n in rng.sample(['Road', 'Gym'], rng.randint(0, 2))),
        'likes.txt': ''.join(p + '\n' for p in some(5)),
        'plays.jsonl': ''.join(json.dumps(dict(path=p, at=rng.choice([1000, '20', -1]), listened=30, duration=60.5)) + '\n'
                               for p in some(5)),
    }
    for name, body in files.items():
        (folder / name).write_text(body, encoding='utf-8')
    return paths


def payload(rng, paths):
    songs = {}
    for i in range(rng.randint(0, 10)):
        ext = rng.choice(['mp3', 'flac', 'wav', 'exe'])
        name = rng.choice([os.path.basename(rng.choice(paths or ['z.mp3'])), 'New song.mp3', '..\\up.mp3', None])
        fp = dict(title=rng.choice(TITLES), artist=rng.choice(ARTISTS), album=rng.choice(['A', '']),
                  durationMs=rng.choice([0, 60000, 60050, 61400, 200000]), size=rng.choice([0, 5, 50, 70, 999]), extension=ext)
        if name:
            fp['name'] = name
        songs[str(i) * 64 if i < 10 else 'a' * 64] = fp
    order = rng.sample(list(songs), len(songs))    # not sorted: the order a phone sends its songs in matters
    songs = {k: songs[k] for k in order}
    some = lambda n: rng.sample(list(songs), min(len(songs), rng.randint(0, n)))    # noqa: E731
    lists = [dict(id=n, name=n, tracks=some(4)) for n in rng.sample(['Road', 'Gym', 'New'], rng.randint(0, 3))]
    plays = [[s, 2000 + n, 40, 65.5, str(n) * 64] for n, s in enumerate(some(4))]
    return dict(version=1, songs=songs, liked=some(5), playlists=lists, plays=plays)


def state(folder):
    out = {}
    batch, likes, lists = phone_sync.pending_merge(folder / 'sync_merge.tsv')
    out['pending'] = likes, lists, (folder / 'sync_merge.tsv').exists()
    seen = folder / 'phone_sync_seen.json'
    out['had'] = json.loads(seen.read_text(encoding='utf-8'))['had'] if seen.exists() else None
    log = folder / 'plays.jsonl'
    out['log'] = [json.loads(x) for x in log.read_text(encoding='utf-8').splitlines()] if log.exists() else []
    text = (folder / 'sync_merge.tsv').read_text(encoding='utf-8') if (folder / 'sync_merge.tsv').exists() else ''
    out['text'] = text.split('\n')[1:]
    return out, batch


def compare(rounds):
    totals = dict(merges=0, songs=0, wanted=0, added=0)
    for n in range(rounds):
        rng = random.Random(n)
        with tempfile.TemporaryDirectory() as tmp:
            folder, music, keep = Path(tmp) / 'data', Path(tmp) / 'music', Path(tmp) / 'start'
            folder.mkdir()
            paths = made_up(rng, folder, music)
            shutil.copytree(folder, keep)
            results = []
            for engine in (PythonData, RustData):
                shutil.rmtree(folder)
                shutil.copytree(keep, folder)
                steps, again = [], random.Random(n + 1)
                for step in range(3):
                    body = payload(again, paths)
                    answer = engine(folder).merge(body)
                    # a file's id holds how each engine notes its last change
                    answer['catalog'] = [{k: v for k, v in c.items() if k != 'id'} for c in answer['catalog']]
                    after, batch = state(folder)
                    steps.append((answer, after))
                    if again.random() < .5 and batch:
                        (folder / 'sync_merge.applied').write_text(batch, encoding='utf-8')
                results.append(steps)
            for step, (a, b) in enumerate(zip(*results)):
                for part, name in ((0, 'answer'), (1, 'files')):
                    if a[part] != b[part]:
                        keys = [k for k in set(a[part]) | set(b[part]) if a[part].get(k) != b[part].get(k)]
                        sys.exit(f'round {n} step {step}: {name} differ in {keys}\n'
                                 + '\n'.join(f' {k}\n  python {a[part].get(k)}\n  rust   {b[part].get(k)}' for k in keys))
                totals['merges'] += 1
                totals['songs'] += len(a[0]['songs'])
                totals['wanted'] += len(a[0]['wanted'])
                totals['added'] += len(a[1]['pending'][0])
    assert totals['wanted'] and totals['added'], totals
    print(f'OK: made-up libraries merge the same {totals}')


if __name__ == '__main__':
    suite = unittest.TestSuite([test_phone_sync.PhoneSyncTest(n) for n in FROM_PYTHON])
    suite.addTests(unittest.defaultTestLoader.loadTestsFromTestCase(RustOnly))
    ran = unittest.TextTestRunner(verbosity=1).run(suite)
    for server in RUNNING:    # a failed test must not leave one waiting out its five idle minutes
        phone(server.folder, 'stop')
    compare(int(sys.argv[1]) if len(sys.argv) > 1 else 300)
    sys.exit(not ran.wasSuccessful())
