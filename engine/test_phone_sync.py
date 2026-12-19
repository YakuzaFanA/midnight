import hashlib
import http.client
import json
import os
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

import phone_sync
from phone_sync import PhoneSyncServer, SyncData, code_proof, new_code, pending_merge
from store import Store


class PhoneSyncTest(unittest.TestCase):
    def test_phone_song_arrives_in_parts_and_then_merges(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            music = folder / 'music'
            music.mkdir()
            body = b'fLaC' + os.urandom(300_000)
            song, bad = 'a' * 64, 'b' * 64
            payload = dict(version=1, liked=[song], plays=[[song, 2000, 40, 65, '1' * 64]],
                           playlists=[dict(id='p', name='Road', tracks=[song])], songs={
                song: dict(title='Phone\\..\\song', artist='', album='', durationMs=65000, size=len(body), extension='flac',
                           name='01 - Sång.flac'),
                bad: dict(title='Trick', artist='', album='', durationMs=1, size=9, extension='exe'),
                '..': dict(title='Trick 2', artist='', album='', durationMs=1, size=9, extension='flac')})
            (folder / 'phone_sync.secret').write_text('secret', encoding='utf-8')
            # Without a music folder there is nowhere to put the phone's songs
            self.assertEqual([], SyncData(folder).merge(payload)['wanted'])
            (folder / 'music_dirs.txt').write_text(f'# mine\n{music}\n', encoding='utf-8')
            with PhoneSyncServer(('127.0.0.1', 0), folder) as server:
                worker = threading.Thread(target=server.run)
                worker.start()
                self.addCleanup(worker.join, 5)

                def request(method, route, data, start=None, size=len(body), close_after=None):
                    connection = http.client.HTTPSConnection(
                        *server.server_address, context=ssl._create_unverified_context(), timeout=4)
                    headers = {'Authorization': 'Bearer secret'}
                    if start is not None:
                        headers['Content-Range'] = f'bytes {start}-{size - 1}/{size}'
                        headers['Content-Length'] = str(size - start)
                    try:
                        connection.request(method, route, data if close_after is None else data[:close_after], headers)
                        if close_after is not None:
                            connection.sock.shutdown(socket.SHUT_WR)
                            while connection.sock.recv(4096):
                                pass
                            return None
                        response = connection.getresponse()
                        return response.status, json.loads(response.read())
                    finally:
                        connection.close()

                def sync():
                    return request('POST', '/sync', json.dumps(payload))[1]

                try:
                    self.assertEqual([dict(id=song, offset=0)], sync()['wanted'])
                    self.assertFalse((folder / 'sync_merge.tsv').read_text(encoding='utf-8').count('T\t'))
                    self.assertEqual(404, request('PUT', '/song/' + bad, b'x' * 9, 0, 9)[0])
                    self.assertEqual(400, request('PUT', '/song/' + song, b'', 0, 5)[0])
                    with mock.patch.object(phone_sync, 'KEEP_FREE', 1 << 62):
                        self.assertEqual(507, request('PUT', '/song/' + song, b'', 0)[0])
                    request('PUT', '/song/' + song, body, 0, close_after=100_000)   # the phone goes away half way
                    offset = sync()['wanted'][0]['offset']
                    self.assertEqual(100_000, offset)
                    self.assertEqual((409, dict(offset=offset)), request('PUT', '/song/' + song, b'', 7))
                    # Midnight was closed after the last byte, before the song got its name
                    [part] = music.rglob('*.part')
                    part.write_bytes(body)
                    self.assertEqual([dict(id=song, offset=0)], sync()['wanted'])
                    self.assertEqual(200, request('PUT', '/song/' + song, body, 0)[0])

                    saved = [p for p in folder.rglob('*') if 'phone' in str(p.parent).lower() and p.is_file()]
                    self.assertEqual([music / 'From phone'], [p.parent for p in saved])
                    self.assertEqual('01 - Sång.flac', saved[0].name)
                    self.assertEqual(body, saved[0].read_bytes())
                    result = sync()
                    self.assertEqual([], result['wanted'])
                    self.assertEqual([('Phone\\..\\song', 65000, len(body))],
                                     [(c['title'], c['durationMs'], c['size']) for c in result['catalog']])
                    self.assertEqual(1, len(result['liked']))
                    saved[0].write_bytes(body + b'new tags')
                    store = Store(str(folder / 'taste.db'))
                    store.upsert_track(str(saved[0]), title='Renamed', artist='Me')
                    store.close()
                    self.assertEqual([], sync()['wanted'])
                    saved[0].write_bytes(body)
                    _, likes, lists = pending_merge(folder / 'sync_merge.tsv')
                    self.assertEqual(([str(saved[0])], {'Road': [str(saved[0])]}), (likes, lists))
                    self.assertEqual(str(saved[0]), json.loads((folder / 'plays.jsonl').read_text(encoding='utf-8'))['path'])
                finally:
                    server.stopping.set()
                    worker.join(5)

    def test_phone_songs_keep_their_file_names_but_never_leave_the_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            coded = os.path.join(tmp, 'abc-9.flac')
            for name, expected in (('A song.FLAC', 'A song.FLAC'), ('Taken.flac', 'Taken (2).flac'), ('..\\up.flac', 'abc-9.flac'),
                                   ('../up.flac', 'abc-9.flac'), ('C:up.flac', 'abc-9.flac'), ('NUL.flac', 'abc-9.flac'),
                                   ('a?.flac', 'abc-9.flac'), ('a.exe', 'abc-9.flac'), ('x' * 240 + '.flac', 'abc-9.flac'), (None, 'abc-9.flac')):
                (Path(tmp) / 'Taken.flac').touch()
                self.assertEqual(os.path.join(tmp, expected), SyncData.final_path(coded, name), name)

    def test_catalog_includes_songs_added_only_to_a_user_playlist(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            selected = folder / 'Chosen.flac'
            selected.write_bytes(b'fLaC')
            logged = folder / 'Only played.flac'
            logged.write_bytes(b'fLaC')
            (folder / 'user_playlists.tsv').write_text(
                f'P\tRoad\tuser\nT\t{selected}\tChosen\tArtist\t\t0\t60\n', encoding='utf-8')
            (folder / 'plays.jsonl').write_text(json.dumps(dict(
                path=str(logged), at=1000, listened=30, duration=60)) + '\n', encoding='utf-8')
            result = SyncData(folder).merge(dict(version=1, liked=[], playlists=[], plays=[], songs={}))
            self.assertEqual(['Chosen'], [s['title'] for s in result['catalog']])
            self.assertEqual(1, len(result['plays']))

    def test_what_was_removed_on_the_pc_does_not_come_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            songs, rows = {}, []
            for n, name in enumerate('AB'):
                path = folder / (name + '.flac')
                path.write_bytes(b'fLaC' + bytes(n + 1))
                rows.append(f'T\t{path}\tSong {name}\tArtist\t\t0\t{60 + n * 60}\n')
                songs[name.lower() * 64] = dict(title='Song ' + name, artist='Artist', album='',
                                                durationMs=60_000 + n * 60_000, size=5 + n)
            a, b = 'a' * 64, 'b' * 64
            (folder / 'home.tsv').write_text('P\tYour songs\tlibrary\n' + ''.join(rows), encoding='utf-8')

            def sync(liked, lists):
                SyncData(folder).merge(dict(version=1, liked=liked, plays=[], songs=songs,
                                            playlists=[dict(id='x', name=n, tracks=t) for n, t in lists.items()]))
                batch, likes, added = pending_merge(folder / 'sync_merge.tsv')
                if batch == phone_sync.text(folder / 'sync_merge.applied').strip():
                    return [], {}
                (folder / 'sync_merge.applied').write_text(batch, encoding='utf-8')   # Midnight has added them
                return [Path(p).stem for p in likes], {n: [Path(p).stem for p in ids] for n, ids in added.items()}

            self.assertEqual((['A', 'B'], {'Road': ['A']}), sync([a, b], {'Road': [a]}))
            # The PC then removes the like of A and the whole playlist. The phone still has both, sync after sync
            (folder / 'likes.txt').write_text(f'{folder / "B.flac"}\n', encoding='utf-8')
            self.assertEqual(([], {}), sync([a, b], {'Road': [a]}))
            self.assertEqual(([], {}), sync([a, b], {'Road': [a]}))
            # Also when the drive with the song was away for a sync
            (folder / 'A.flac').rename(folder / 'away')
            sync([a, b], {'Road': [a]})
            (folder / 'away').rename(folder / 'A.flac')
            self.assertEqual(([], {}), sync([a, b], {'Road': [a]}))
            # Unliked on the phone too, then liked there again: that is a new like
            sync([b], {'Road': [a]})
            self.assertEqual((['A'], {}), sync([a, b], {'Road': [a]}))
            # A song added to the removed playlist does not bring it back; a new playlist comes over
            self.assertEqual(([], {'New': []}), sync([a, b], {'Road': [a, b], 'New': []}))

    def test_pinned_pairing_merge_twice_and_resume(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            music = folder / 'music'
            music.mkdir()
            song = music / 'First.flac'
            original = b'fLaC' + b'original bytes' * 800
            song.write_bytes(original)
            time.sleep(0.1)
            os.utime(song)   # like a real song, changed some time after it was created
            other = music / 'Second.flac'
            other.write_bytes(b'fLaC second')
            (folder / 'music_dirs.txt').write_text(str(music), encoding='utf-8')
            store = Store(str(folder / 'taste.db'))
            store.upsert_track(str(song), title='First', artist='Artist', duration=60)
            store.upsert_track(str(other), title='Second', artist='Artist', duration=65)
            store.close()
            (folder / 'likes.txt').write_text(str(song) + '\n', encoding='utf-8')
            (folder / 'user_playlists.tsv').write_text(
                f'P\tRoad\tuser\nT\t{song}\tFirst\tArtist\t\t0\t60\n', encoding='utf-8')
            log = folder / 'plays.jsonl'
            desktop_play = dict(path=str(song), at=1000, listened=30, duration=60)
            log.write_text(json.dumps(desktop_play) + '\n', encoding='utf-8')

            with PhoneSyncServer(('127.0.0.1', 0), folder) as server:
                worker = threading.Thread(target=server.run)
                worker.start()
                self.addCleanup(worker.join, 5)
                address = server.server_address

                def request(method, route, token, data=None, headers=None, pin=server.fingerprint, limit=None):
                    connection = http.client.HTTPSConnection(
                        *address, context=ssl._create_unverified_context(), timeout=4)
                    try:
                        connection.connect()
                        actual = hashlib.sha256(connection.sock.getpeercert(binary_form=True)).hexdigest()
                        if actual != pin:
                            raise ssl.SSLCertVerificationError('wrong fingerprint')
                        connection.request(method, route, None if data is None else json.dumps(data),
                                           {'Authorization': 'Bearer ' + token, **(headers or {})})
                        response = connection.getresponse()
                        return response.status, response.read() if limit is None else response.read(limit)
                    finally:
                        connection.close()

                try:
                    code = code_proof(server.code, server.fingerprint, 'phone')
                    with self.assertRaises(ssl.SSLCertVerificationError):
                        request('POST', '/pair', code, pin='0' * 64)
                    status, body = request('POST', '/pair', code)
                    self.assertEqual(200, status)
                    token = json.loads(body)['secret']
                    self.assertEqual(code_proof(server.code, server.fingerprint, 'pc ' + token), json.loads(body)['proof'])
                    self.assertEqual(401, request('POST', '/pair', code)[0])
                    self.assertEqual(401, request('POST', '/sync', 'wrong', {})[0])
                    payload = dict(version=1, liked=['phone'], playlists=[
                        dict(id='local-list', name='Road', tracks=['phone'])],
                        plays=[['phone', 2000, 40, 65, '1' * 64]], songs={
                            'phone': dict(title='Second', artist='Artist', album='', durationMs=65000, size=0)})
                    status, body = request('POST', '/sync', token, payload)
                    self.assertEqual(200, status, body)
                    result = json.loads(body)
                    self.assertEqual(2, len(result['liked']))
                    self.assertEqual(2, len(result['playlists'][0]['tracks']))
                    self.assertEqual(2, len(result['plays']))
                    self.assertEqual(['First', 'Second'], sorted(s['title'] for s in result['catalog']))
                    pending = folder / 'sync_merge.tsv'
                    first = pending.read_bytes()
                    batch, likes, lists = pending_merge(pending)
                    self.assertEqual(([str(other)], {'Road': [str(other)]}), (likes, lists))
                    self.assertEqual(str(song), (folder / 'likes.txt').read_text(encoding='utf-8').strip())
                    self.assertEqual(2, len(log.read_bytes().splitlines()))
                    self.assertEqual(result, json.loads(request('POST', '/sync', token, payload)[1]))
                    self.assertEqual(first, pending.read_bytes())
                    self.assertEqual(2, len(log.read_bytes().splitlines()))

                    item = next(s for s in result['catalog'] if s['title'] == 'First')
                    route = '/song/' + item['id']
                    self.assertEqual(404, request('GET', '/song/unknown', token)[0])
                    status, part = request('GET', route, token, limit=17)
                    self.assertEqual(200, status)
                    status, rest = request('GET', route, token, headers={'Range': f'bytes={len(part)}-'})
                    self.assertEqual(206, status)
                    self.assertEqual(original, part + rest)

                    (folder / 'sync_merge.applied').write_text(batch + '\n', encoding='utf-8')
                    (folder / 'likes.txt').write_text(f'{song}\n{other}\n', encoding='utf-8')
                    (folder / 'user_playlists.tsv').write_text(
                        f'P\tRoad\tuser\nT\t{song}\tFirst\tArtist\t\t0\t60\nT\t{other}\tSecond\tArtist\t\t0\t65\n', encoding='utf-8')
                    payload['playlists'].append(dict(id='new-list', name='New', tracks=['phone']))
                    self.assertEqual(200, request('POST', '/sync', token, payload)[0])
                    next_batch, likes, _ = pending_merge(pending)
                    self.assertEqual([], likes)
                    self.assertNotEqual(batch, next_batch)
                    song.write_bytes(original + b'changed')
                    self.assertEqual(409, request('GET', route, token, headers={'Range': 'bytes=17-'})[0])
                    self.assertEqual(200, request('POST', '/done', token)[0])
                finally:
                    server.stopping.set()
                    worker.join(5)
                    self.assertFalse(worker.is_alive())
            with PhoneSyncServer(('127.0.0.1', 0), folder) as restarted:
                self.assertEqual(server.fingerprint, restarted.fingerprint)
                self.assertEqual(token, restarted.secret)
                self.assertNotEqual(server.code, restarted.code)

    def test_songs_the_pc_has_elsewhere_or_cannot_read_are_not_sent_again(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            music, other = folder / 'music', folder / 'other'
            music.mkdir(), other.mkdir()
            (folder / 'music_dirs.txt').write_text(str(music), encoding='utf-8')
            (music / 'Broken.m4a').write_bytes(b'x' * 50)   # no tags can be read, so it is not in the library
            outside = other / 'Die.flac'                      # in the library, outside the music folder
            outside.write_bytes(b'y' * 70)
            store = Store(str(folder / 'taste.db'))
            store.upsert_track(str(outside), title='Die For You', artist='Joji', duration=211.667)
            store.close()
            one, two = 'a' * 64, 'b' * 64
            payload = dict(version=1, liked=[two], playlists=[], plays=[], songs={
                one: dict(title='Broken', artist='', album='', durationMs=0, size=50, extension='m4a', name='Broken.m4a'),
                two: dict(title='Die for You', artist='Joji', album='', durationMs=211666, size=99, extension='flac',
                          name='Die for You.flac')})
            answer = SyncData(folder).merge(payload)
            self.assertEqual([], answer['wanted'])
            self.assertEqual([], answer['catalog'])   # and what is outside the folder is not offered to the phone
            self.assertEqual([str(outside)], pending_merge(folder / 'sync_merge.tsv')[1])

    def test_a_song_whose_folder_was_moved_is_not_sent_again(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            music, artist = folder / 'music', folder / 'other' / 'Anri'
            moved = artist / 'Somewhere' / 'Timely'
            music.mkdir(), moved.mkdir(parents=True)
            (folder / 'music_dirs.txt').write_text(str(music), encoding='utf-8')
            (moved / '11 Summer.flac').write_bytes(b'x' * 50)
            store = Store(str(folder / 'taste.db'))   # still under the folder it was in before
            store.upsert_track(str(artist / 'Timely' / '11 Summer.flac'), title='New Take', artist='Anri', duration=295)
            store.close()
            payload = dict(version=1, liked=[], playlists=[], plays=[], songs={
                'a' * 64: dict(title='Summer Days', artist='', album='', durationMs=0, size=50, extension='flac',
                               name='11 Summer.flac')})
            self.assertEqual([], SyncData(folder).merge(payload)['wanted'])

    def test_a_full_pc_says_so_while_the_phone_is_still_sending(self):
        with tempfile.TemporaryDirectory() as tmp, PhoneSyncServer(('127.0.0.1', 0), Path(tmp)) as server:
            server.secret, song, size = 'secret', 'a' * 64, 16 * 1024 * 1024
            server.data.wanted = {song: (str(Path(tmp) / 'song.flac'), dict(size=size))}
            worker = threading.Thread(target=server.run)
            worker.start()
            self.addCleanup(worker.join, 5)
            connection = http.client.HTTPSConnection(
                *server.server_address, context=ssl._create_unverified_context(), timeout=10)
            try:
                with mock.patch.object(phone_sync, 'KEEP_FREE', 1 << 62):
                    connection.request('PUT', '/song/' + song, bytes(size), {
                        'Authorization': 'Bearer secret', 'Content-Range': f'bytes 0-{size - 1}/{size}'})
                    self.assertEqual(507, connection.getresponse().status)
            finally:
                connection.close()
                server.stopping.set()

    def test_command_prints_the_link_and_stops_when_midnight_closes(self):
        script = Path(__file__).with_name('phone_sync.py')
        with tempfile.TemporaryDirectory() as tmp:
            result = subprocess.run(
                [sys.executable, '-B', str(script)], input='', text=True, capture_output=True,
                env={**os.environ, 'MIDNIGHT_DIR': tmp}, timeout=15,
            )
            self.assertEqual(0, result.returncode, result.stderr)
            [line] = result.stdout.splitlines()
            self.assertRegex(line, r'^ready\t[2-9A-HJ-NP-Z]{10}$')

    def test_songs_already_in_the_folder_are_not_sent_again(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'music_dirs.txt').write_text(str(folder), encoding='utf-8')
            for name, size in (('Tagged.flac', 5000), ('Untagged.flac', 6000), ('Dropped in later.flac', 7000)):
                (folder / name).write_bytes(b'x' * size)
            store = Store(str(folder / 'taste.db'))
            store.upsert_track(str(folder / 'Tagged.flac'), title='Song', artist='Artist', duration=100)
            store.upsert_track(str(folder / 'Untagged.flac'), title='Untagged', duration=200)
            store.close()
            with mock.patch.object(phone_sync.library, 'probe_tags', lambda _: {'duration': 300}):
                phone_sync.scan_folders(folder, threading.Event())

            def song(title, artist, seconds, size):
                return dict(title=title, artist=artist, album='', durationMs=round(seconds * 1000), size=size, extension='mp3')
            songs = dict(zip('abcdef012', [
                song('Song', 'Artist', 101, 1234),            # the same song in another format
                song('Other title', 'Someone', 200, 6000),    # the same file with other tags
                song('Anything', 'Someone', 300, 7000),       # a file the library had not seen yet
                song('New', 'Band', 150, 4321),
                song('New', 'Band', 150, 9999),               # on the phone twice
                song('Song', 'Artist', 250, 8888),            # another version of the song
                song('Song', 'Artist Band', 100, 3333),       # the same song under a longer artist name
                song('Song', 'Someone', 101, 4444),           # another song with that title
                song('New', 'Band Two', 150, 5555),           # on the phone again, under a longer artist name
            ]))
            songs['9'] = {**song('Karaoke', 'Someone', 200, 6000), 'extension': 'wav'}  # equal size means nothing here
            (folder / '01 Song.wav').write_bytes(b'x' * 9500)
            store = Store(str(folder / 'taste.db'))
            store.upsert_track(str(folder / '01 Song.wav'), title='Tagged', artist='Artist', duration=400)
            store.close()
            wav = {**song('01 Song', '', 400, 9500), 'extension': 'wav'}   # the phone can't read a WAV's tags
            songs['7'] = {**wav, 'name': '01 song.wav'}
            songs['8'] = {**wav, 'name': '02 Other.wav'}                   # another song of that length
            songs['3'] = song('Song', 'Another Artist', 100.05, 2345)      # different song from the desktop track
            songs['4'] = song('New', 'Another Band', 150.05, 5656)         # and from the new one on the phone
            result = SyncData(folder).merge(dict(version=1, liked=[], playlists=[], plays=[],
                                                 songs={k * 64: v for k, v in songs.items()}))
            self.assertEqual([k * 64 for k in 'df19834'], [w['id'] for w in result['wanted']])

    def test_another_song_of_the_same_size_and_length_is_sent_and_never_credited_to_the_pc_song(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'music_dirs.txt').write_text(str(folder), encoding='utf-8')
            song = folder / 'A.mp3'
            song.write_bytes(b'x' * 65274)
            store = Store(str(folder / 'taste.db'))
            store.upsert_track(str(song), title='Song A', artist='Artist A', duration=4.0)
            store.close()
            phone = 'b' * 64
            result = SyncData(folder).merge(dict(
                version=1, liked=[phone], playlists=[], plays=[[phone, 1700000000, 4.0, 4.0, 'c' * 64]],
                songs={phone: dict(title='Song B', artist='Artist B', album='', durationMs=4000, size=65274, extension='mp3')}))
            self.assertEqual([phone], [w['id'] for w in result['wanted']])
            self.assertNotIn(str(song), (folder / 'sync_merge.tsv').read_text(encoding='utf-8') if (folder / 'sync_merge.tsv').exists() else '')
            self.assertFalse((folder / 'plays.jsonl').exists())

    def test_the_certificate_needs_no_extra_program(self):
        with tempfile.TemporaryDirectory() as scratch, mock.patch.dict(os.environ, {'PATH': ''}):
            folder = Path(scratch)
            server, fingerprint = phone_sync.tls(folder)
            self.assertEqual(phone_sync.tls(folder)[1], fingerprint)   # made once, then kept
            self.assertEqual([p.name for p in folder.iterdir()], ['phone_sync.pem'])
            # A handshake the way the phone does it: no authority, only the certificate's fingerprint
            client = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            client.check_hostname, client.verify_mode = False, ssl.CERT_NONE
            to_server, to_client = ssl.MemoryBIO(), ssl.MemoryBIO()
            sides = [client.wrap_bio(to_client, to_server), server.wrap_bio(to_server, to_client, server_side=True)]
            for _ in range(5):
                for side in sides:
                    try:
                        side.do_handshake()
                    except ssl.SSLWantReadError:
                        pass
            self.assertEqual(hashlib.sha256(sides[0].getpeercert(True)).hexdigest(), fingerprint)

    def test_code_holds_the_address_and_is_bound_to_the_certificate(self):
        letters = phone_sync.LETTERS
        value = 0
        for letter in new_code('192.168.7.20'):
            value = value << 5 | letters.index(letter)
        self.assertEqual(7 << 8 | 20, value >> 34)
        self.assertNotEqual(code_proof('A' * 10, 'a' * 64, 'phone'), code_proof('A' * 10, 'b' * 64, 'phone'))

    def test_guessing_the_code_stops_the_server(self):
        with tempfile.TemporaryDirectory() as tmp, PhoneSyncServer(('127.0.0.1', 0), Path(tmp)) as server:
            worker = threading.Thread(target=server.run)
            worker.start()
            for _ in range(phone_sync.CODE_TRIES):
                connection = http.client.HTTPSConnection(
                    *server.server_address, context=ssl._create_unverified_context(), timeout=4)
                connection.request('POST', '/pair', '', {'Authorization': 'Bearer wrong'})
                self.assertEqual(401, connection.getresponse().status)
                connection.close()
            worker.join(5)
            self.assertFalse(worker.is_alive())

    def test_locked_or_damaged_seen_file_is_not_silently_overwritten(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            seen = folder / 'phone_sync_seen.json'
            seen.write_text(json.dumps({'batch': 'b1', 'had': {'': ['C:\\Music\\a.flac']}}), encoding='utf-8')
            empty = dict(version=1, liked=[], playlists=[], plays=[], songs={})
            real_open = open

            def locked_open(target, *args, **kwargs):
                if isinstance(target, (str, os.PathLike)) and os.path.abspath(os.fspath(target)) == os.path.abspath(seen):
                    raise PermissionError('locked')
                return real_open(target, *args, **kwargs)

            with mock.patch('builtins.open', side_effect=locked_open):
                with self.assertRaises(PermissionError):
                    SyncData(folder).merge(empty)
            self.assertEqual(json.loads(seen.read_text(encoding='utf-8'))['batch'], 'b1')

            seen.write_text('{corrupt', encoding='utf-8')
            SyncData(folder).merge(empty)
            self.assertEqual((folder / 'phone_sync_seen.json.damaged').read_text(encoding='utf-8'), '{corrupt')

    def test_reserved_names_fallback_works_without_os_path_isreserved(self):
        had = hasattr(os.path, 'isreserved')
        saved = getattr(os.path, 'isreserved', None)
        if had:
            delattr(os.path, 'isreserved')
        try:
            with tempfile.TemporaryDirectory() as tmp:
                coded = os.path.join(tmp, 'abc-9.flac')
                for bad in ('CON.flac', 'prn.flac', 'AUX.flac', 'NUL.flac', 'COM1.flac', 'com9.flac',
                            'LPT1.flac', 'lpt9.flac', 'CON.extra.flac', 'con .flac', 'a?.flac'):
                    self.assertEqual(os.path.join(tmp, 'abc-9.flac'), SyncData.final_path(coded, bad), bad)
                for ok in ('A song.flac', 'COM0.flac', 'COM10.flac', 'LPT0.flac', 'CONSOLE.flac', 'NULL.flac'):
                    self.assertEqual(os.path.join(tmp, ok), SyncData.final_path(coded, ok), ok)
                for bare in ('CON', 'prn', 'AUX', 'nul', 'COM1', 'com9', 'LPT1', 'lpt9'):
                    self.assertTrue(phone_sync._is_reserved(bare), bare)
                for ok_bare in ('COM0', 'COM10', 'LPT0', 'LPT10', 'CONSOLE', 'track'):
                    self.assertFalse(phone_sync._is_reserved(ok_bare), ok_bare)
        finally:
            if had:
                setattr(os.path, 'isreserved', saved)

    def test_atomic_write_retries_replace_on_permission_error(self):
        real_replace = os.replace
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / 'state.json'
            attempts = {'n': 0}

            def flaky_replace(src, dst):
                attempts['n'] += 1
                if attempts['n'] <= 3:
                    raise PermissionError('reader holds file')
                return real_replace(src, dst)

            with mock.patch('os.replace', side_effect=flaky_replace), mock.patch('time.sleep') as sleep:
                phone_sync.atomic_write(target, b'{"ok":true}')
            self.assertEqual(target.read_bytes(), b'{"ok":true}')
            self.assertEqual(attempts['n'], 4)
            self.assertEqual(sleep.call_args_list, [mock.call(0.05)] * 3)

            with mock.patch('os.replace', side_effect=PermissionError('still locked')) as repl, \
                    mock.patch('time.sleep') as sleep:
                with self.assertRaises(PermissionError):
                    phone_sync.atomic_write(target, b'{"ok":false}')
            self.assertEqual(repl.call_count, 20)
            self.assertEqual(sleep.call_count, 19)
            self.assertEqual([p.name for p in Path(tmp).iterdir()], ['state.json'])
            self.assertEqual(target.read_bytes(), b'{"ok":true}')


if __name__ == '__main__':
    unittest.main()
