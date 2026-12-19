"""On-demand LAN sync for Midnight. Run with the desktop data directory in MIDNIGHT_DIR."""

from contextlib import closing
import hashlib
import hmac
import json
import math
import os
import re
import secrets
import shutil
import socket
import sqlite3
import ssl
import stat
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

import library
from datafile import data_dir, read_json_kept, replace_with_retry
from store import Store
from taste import song_key


PORT = 47829
ID = re.compile(r'[0-9a-f]{64}')
MAX_BODY = 64 * 1024 * 1024
MAX_SONG = 2 * 1024 ** 3
KEEP_FREE = 1024 ** 3
LETTERS = '23456789ABCDEFGHJKLMNPQRSTUVWXYZ'
CODE_TRIES = 5
_WINDOWS_RESERVED = frozenset({'CON', 'PRN', 'AUX', 'NUL'} | {f'{p}{n}' for p in ('COM', 'LPT') for n in range(1, 10)})
_WINDOWS_BAD_CHARS = re.compile(r'[<>:"/\\|?*\x00-\x1f]')


def _is_reserved(name):
    check = getattr(os.path, 'isreserved', None)
    if check is not None:
        return check(name)
    if not name or _WINDOWS_BAD_CHARS.search(name) or name.endswith((' ', '.')):
        return True
    base = name.split('.', 1)[0].rstrip(' ').upper()
    return base in _WINDOWS_RESERVED


def digest(value):
    return hashlib.sha256(value.encode('utf-8')).hexdigest()


def text(path):
    try:
        return path.read_text(encoding='utf-8-sig')
    except FileNotFoundError:
        return ''


def atomic_write(path, body):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as out:
        temporary = Path(out.name)
        try:
            with out:
                out.write(body)
                out.flush()
                os.fsync(out.fileno())
            replace_with_retry(temporary, path)
        finally:
            temporary.unlink(missing_ok=True)


def json_bytes(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':'), allow_nan=False).encode('utf-8')


# Windows makes the certificate itself (.NET's CertificateRequest), so phone sync needs nothing installed. The key
# is never stored in Windows' key store: it only travels back through the pipe. No double quotes in here.
NEW_CERTIFICATE = """
$ErrorActionPreference = 'Stop'
$c = 'System.Security.Cryptography.'
$how = New-Object ($c + 'CngKeyCreationParameters')
$how.ExportPolicy = 'AllowPlaintextExport'
$how.Parameters.Add((New-Object ($c + 'CngProperty')('Length', [BitConverter]::GetBytes(2048), 'None')))
$key = [System.Security.Cryptography.CngKey]::Create('RSA', [NullString]::Value, $how)
$rsa = New-Object ($c + 'RSACng')($key)
$request = New-Object ($c + 'X509Certificates.CertificateRequest')('CN=Midnight Phone Sync', $rsa,
    [System.Security.Cryptography.HashAlgorithmName]::SHA256, [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
$now = [DateTimeOffset]::UtcNow
$certificate = $request.CreateSelfSigned($now.AddDays(-1), $now.AddDays(3650))
'-----BEGIN CERTIFICATE-----'
[Convert]::ToBase64String($certificate.RawData, 'InsertLineBreaks')
'-----END CERTIFICATE-----'
'-----BEGIN PRIVATE KEY-----'
[Convert]::ToBase64String($key.Export([System.Security.Cryptography.CngKeyBlobFormat]::Pkcs8PrivateBlob), 'InsertLineBreaks')
'-----END PRIVATE KEY-----'
"""


def new_certificate():
    """A self-signed certificate and its key, as PEM."""
    powershell = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32' / 'WindowsPowerShell' / 'v1.0' / 'powershell.exe'
    done = subprocess.run([str(powershell), '-NoProfile', '-NonInteractive', '-Command', NEW_CERTIFICATE],
                          capture_output=True, timeout=60, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    if done.returncode or b'END PRIVATE KEY' not in done.stdout:
        raise RuntimeError('Windows could not create the phone sync certificate: '
                           + done.stderr.decode('utf-8', 'replace')[:500])
    return done.stdout.replace(b'\r\n', b'\n')


def tls(folder):
    pem = folder / 'phone_sync.pem'
    if not pem.exists():
        atomic_write(pem, new_certificate())
    certificate = text(pem).split('-----END CERTIFICATE-----', 1)[0] + '-----END CERTIFICATE-----'
    fingerprint = hashlib.sha256(ssl.PEM_cert_to_DER_cert(certificate)).hexdigest()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(pem)
    return context, fingerprint


def playlists_from(path):
    lists = []
    current = None
    for line in text(path).splitlines():
        row = line.split('\t')
        if row[0] == 'P':
            current = (row[1], row[2], []) if len(row) >= 3 else None
            if current is not None:
                lists.append(current)
        elif row[0] == 'T' and len(row) >= 7 and current is not None:
            try:
                duration = max(0, int(row[6]))
            except ValueError:
                duration = 0
            current[2].append(dict(id=row[1], title=row[2], artist=row[3], genre=row[4],
                                   duration=duration, album=row[8] if len(row) > 8 else ''))
    return lists


def file_stamp(info):
    return info.st_size, info.st_mtime_ns, info.st_dev, info.st_ino


def read_library(folder):
    tracks = {}
    library_paths, elsewhere = set(), set()   # elsewhere: known to Midnight, outside the music folders
    for source in ('home.tsv', 'added_songs.tsv', 'user_playlists.tsv'):
        for _, kind, rows in playlists_from(folder / source):
            tracks.update((row['id'], row) for row in rows)
            if (kind == 'library' and source != 'user_playlists.tsv') or (kind == 'user' and source == 'user_playlists.tsv'):
                library_paths.update(row['id'] for row in rows)
    library_paths.update(library.read_added(folder))
    db = folder / 'taste.db'
    if db.is_file():
        with closing(sqlite3.connect(db.as_uri() + '?mode=ro', uri=True)) as connection:
            connection.row_factory = sqlite3.Row
            roots = library.read_roots(folder)
            for row in connection.execute('select id, title, artist, album, genre, duration from tracks'):
                path = row['id']
                tracks.setdefault(path, {}).update({k: row[k] for k in row.keys() if row[k]})
                if roots:
                    (library_paths if library.in_roots(path, roots) else elsewhere).add(path)
    files = {}
    for name in sorted(library_paths | elsewhere):
        path = Path(name)
        if not path.is_absolute() or path.suffix.lower() not in library.EXTENSIONS:
            continue
        try:
            path = path.resolve(strict=True)
            info = path.stat()
        except OSError:
            continue
        if path.suffix.lower() in library.EXTENSIONS and stat.S_ISREG(info.st_mode) and info.st_size > 0:
            files[name] = (path, file_stamp(info))
        tracks.setdefault(name, {})
    return tracks, files, elsewhere - library_paths


def moved_to(paths):
    """Where songs that are gone from their place may be now: the nearest folder above each that is still there."""
    # shortcut: a folder moved somewhere else altogether is not found; remember sizes in taste.db if that happens
    found, home = set(), Path.home()
    for path in map(Path, paths):
        if path.is_absolute() and path.suffix.lower() in library.EXTENSIONS and not path.exists():
            above = next((p for p in path.parents if p.is_dir()), None)
            if above and above != above.parent and not home.is_relative_to(above):   # never a whole drive or user folder
                found.add(str(above))
    return sorted(found)


def music_folder(folder):
    """The first music folder the user chose: songs from the phone go into its "From phone" folder."""
    folders = (line.strip() for line in text(folder / library.ROOTS_FILE).splitlines())
    return next((f for f in folders if f and not f.startswith('#') and os.path.isdir(f)), None)


def lan_address():
    """This PC's address on the network it reaches others through. Connecting a UDP socket sends nothing."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.connect(('192.0.2.1', 9))
            return probe.getsockname()[0]
        except OSError:
            return None


def new_code(address):
    """The 10 letters typed on the phone: the last half of this PC's address (the phone has the first half) and a secret."""
    parts = [int(p) for p in address.split('.')]
    value = (parts[2] << 8 | parts[3]) << 34 | secrets.randbits(34)
    return ''.join(LETTERS[value >> shift & 31] for shift in range(45, -1, -5))


def code_proof(code, pin, message):
    """Shows that the sender knows the code, for this certificate only. Slow on purpose, so it can't be guessed in time."""
    key = hashlib.pbkdf2_hmac('sha256', code.encode(), bytes.fromhex(pin), 200_000)
    return hmac.new(key, message.encode(), hashlib.sha256).hexdigest()


def pending_merge(path):
    """What Midnight has been asked to add: (id, liked paths, {playlist name: paths})."""
    batch, likes, lists = '', [], {}
    for name, kind, rows in playlists_from(path):
        if kind == 'id':
            batch = name
        elif kind == 'likes':
            likes = [row['id'] for row in rows]
        else:
            lists[name] = [row['id'] for row in rows]
    return batch, likes, lists


def merge_text(batch, likes, lists, tracks):
    """The request to Midnight, in the format of its own playlist files."""
    lines = [f'P\t{batch}\tid']
    for name, kind, paths in [('Liked Songs', 'likes', likes), *((name, 'user', paths) for name, paths in lists.items())]:
        lines.append(f'P\t{name}\t{kind}')
        for path in paths:
            track = tracks.get(path, {})
            fields = [re.sub(r'[\t\r\n]', ' ', track.get(k) or '') for k in ('title', 'artist', 'genre', 'album')]
            title, artist, genre, album = fields
            lines.append('\t'.join(['T', path, title or Path(path).stem, artist, genre, '0',
                                    str(round(track.get('duration') or 0)), '', album]))
    return '\n'.join(lines) + '\n'


def fingerprint(track, path, size=0):
    return dict(title=track.get('title') or Path(path).stem, artist=track.get('artist') or '',
                album=track.get('album') or '', durationMs=round((track.get('duration') or 0) * 1000), size=size, name=Path(path).name)


def same_length(a, b):
    return not a['durationMs'] or not b['durationMs'] or abs(a['durationMs'] - b['durationMs']) <= 1500


def same_file(a, phone):
    """Equal size and length is as good as equal content, unless both are tagged with another title by another artist
    (two CBR songs of one length can share a size). In WAV the length alone sets the size, so the name must match too."""
    name = str(phone.get('name') or '').lower()
    key, other = song_key(a), song_key(phone)
    other_song = bool(key and other and key[1] and other[1] and key[0] != other[0] and key[1] != other[1])
    return (a['size'] == phone['size'] and not other_song
            and (phone.get('extension') != 'wav' or name and name == str(a.get('name') or '').lower())
            and (not a['durationMs'] or not phone['durationMs'] or abs(a['durationMs'] - phone['durationMs']) <= 500))


def same_title(a, b):
    """The same title and length where one artist name only adds words to the other, such as "Artist" and
    "Artist Band", or one has none. Two unrelated artists are two songs."""
    if not a['durationMs'] or not b['durationMs'] or abs(a['durationMs'] - b['durationMs']) > 100:
        return False
    key, other = song_key(a), song_key(b)
    if not key or not other or key[0] != other[0]:
        return False
    short, long = sorted((key[1], other[1]), key=len)
    return not short or f'{long} '.startswith(f'{short} ')


def scan_folders(folder, stopping):
    """Learns about songs put in the music folders since the last scan, so the phone does not send them again."""
    store = Store(str(folder / 'taste.db'))
    try:
        library.scan(store, library.read_roots(folder), limit=None,
                     probe=lambda path: None if stopping.is_set() else library.probe_tags(path))
    finally:
        store.close()


def play_rows(path):
    try:
        stream = path.open('rb')
    except FileNotFoundError:
        return
    with stream:
        offset = 0
        for line in stream:
            if not line.endswith(b'\n'):
                break
            legacy_id = hashlib.sha256(str(offset).encode() + b':' + line).hexdigest()
            offset += len(line)
            try:
                row = json.loads(line)
                identity = row.get('syncId', legacy_id)
                if ID.fullmatch(identity) and isinstance(row['path'], str):
                    at, listened, duration = float(row['at']), float(row['listened']), float(row['duration'])
                    if all(math.isfinite(n) and n >= 0 for n in (at, listened, duration)):
                        yield row, [int(at), listened, duration, identity]
            except (AttributeError, ValueError, OverflowError, KeyError, TypeError):
                continue


def append_plays(path, rows):
    if not rows:
        return
    try:
        with path.open('rb') as existing:
            if existing.seek(0, os.SEEK_END):
                existing.seek(-1, os.SEEK_END)
                if existing.read(1) != b'\n':
                    raise OSError('The play log has an unfinished line')
    except FileNotFoundError:
        pass
    if os.name == 'nt':
        import ctypes
        import msvcrt
        from ctypes import wintypes

        # FILE_APPEND_DATA makes the offset selection part of the write on Windows.
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        open_file = kernel.CreateFileW
        open_file.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                              wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        open_file.restype = wintypes.HANDLE
        handle = open_file(str(path), 4, 7, None, 4, 0x80, None)
        if handle == ctypes.c_void_p(-1).value:
            raise ctypes.WinError(ctypes.get_last_error())
        fd = msvcrt.open_osfhandle(handle, os.O_WRONLY | os.O_BINARY)
    else:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
    try:
        for row in rows:
            line = json_bytes(row) + b'\n'
            if os.write(fd, line) != len(line):
                raise OSError('Incomplete play log write')
        os.fsync(fd)
    finally:
        os.close(fd)


def phone_data(body):
    if body['version'] != 1:
        raise ValueError('Unsupported sync version')
    songs, liked, playlists, plays = (body[k] for k in ('songs', 'liked', 'playlists', 'plays'))
    if not isinstance(songs, dict) or not all(isinstance(v, list) for v in (liked, playlists, plays)):
        raise ValueError('Invalid sync data')
    for fp in songs.values():
        if not all(isinstance(fp[k], str) for k in ('title', 'artist', 'album')):
            raise ValueError('Invalid song metadata')
        if not all(type(fp[k]) is int and 0 <= fp[k] < 2**63 for k in ('durationMs', 'size')):
            raise ValueError('Invalid song metadata')
    for ids in [liked, *(p['tracks'] for p in playlists)]:
        if not isinstance(ids, list) or not all(isinstance(i, str) for i in ids):
            raise ValueError('Invalid song list')
    for p in playlists:
        if not isinstance(p['name'], str) or not p['name'].strip() or any(c in p['name'] for c in '\t\r\n\0'):
            raise ValueError('Invalid playlist name')
    for track, at, listened, duration, identity in plays:
        if not (isinstance(track, str) and ID.fullmatch(identity) and type(at) is int and 0 <= at < 2**63
                and all(type(v) in (float, int) and math.isfinite(v) and v >= 0 for v in (listened, duration))):
            raise ValueError('Invalid play')
    return songs, liked, playlists, plays


class SyncData:
    def __init__(self, folder):
        self.folder = folder
        self.served = {}
        self.wanted = {}

    def merge(self, body):
        phone_songs, phone_likes, phone_lists, phone_plays = phone_data(body)
        folder = self.folder
        tracks, files, outside = read_library(folder)
        # Songs on disk by name and size: a damaged one is in no library, and the PC still has it
        places = [*library.read_roots(folder), *moved_to(tracks)]
        on_disk = {(os.path.basename(p).lower(), os.path.getsize(p)) for p in library.audio_files(places)}
        log = folder / 'plays.jsonl'
        desktop_likes = list(dict.fromkeys(text(folder / 'likes.txt').splitlines()))
        desktop_lists = {}
        for name, kind, rows in playlists_from(folder / 'user_playlists.tsv'):
            if kind == 'user':
                desktop_lists.setdefault(name, []).extend(t['id'] for t in rows)
        pending_path = folder / 'sync_merge.tsv'
        batch, old_likes, old_lists = pending_merge(pending_path)
        seen_path = folder / 'phone_sync_seen.json'
        before = read_json_kept(seen_path)
        had = before.get('had', {})
        if batch == text(folder / 'sync_merge.applied').strip():
            if batch != before.get('batch'):   # Midnight has added these since the last sync
                had = {name: [*had.get(name, []), *{'': old_likes, **old_lists}.get(name, [])] for name in {**had, '': 0, **old_lists}}
            old_likes, old_lists = [], {}
        else:
            batch = before.get('batch')
        pending = old_likes, old_lists
        events = list(play_rows(log))
        for row, _ in events:
            tracks.setdefault(row['path'], row)
        for path in [*desktop_likes, *old_likes, *(p for ids in old_lists.values() for p in ids)]:
            if path:
                tracks.setdefault(path, {})

        fps = {path: fingerprint(track, path, files[path][1][0] if path in files else 0)
               for path, track in tracks.items()}
        by_key, by_size, by_title = {}, {}, {}
        for path, fp in fps.items():
            if path in files:
                key = song_key(fp)
                by_key.setdefault(key, []).append(path)
                by_title.setdefault(key and key[0], []).append(path)
                by_size.setdefault(fp['size'], []).append(path)
        matched = {}
        wanted, wanted_by_size, wanted_by_key, wanted_by_title = {}, {}, {}, {}
        root = music_folder(folder)
        arrived = self.arrived()
        for identity, fp in phone_songs.items():
            target = self.upload_path(root, identity, fp)
            kept = arrived.get(target)
            if kept in files:  # it came from this phone before, and may have new tags since
                matched[identity] = kept
                continue
            # Title, artist and length decide; failing that, the same file, or same_title, is the same song
            key = song_key(fp)
            same = [path for path in by_key.get(key, ()) if key and same_length(fps[path], fp)]
            same += [path for path in by_size.get(fp['size'], ()) if same_file(fps[path], fp)]
            same += [path for path in by_title.get(key and key[0], ()) if same_title(fps[path], fp)]
            if same:
                matched[identity] = min(same, key=lambda path: path in outside)   # the copy in the music folder first
            elif (str(fp.get('name') or '').lower(), fp['size']) in on_disk:
                continue
            elif (target and not (kept and os.path.exists(kept))
                  and not any(same_file(other, fp) for other in wanted_by_size.get(fp['size'], ()))
                  and not (key and any(same_length(other, fp) for other in wanted_by_key.get(key, ())))
                  and not any(same_title(other, fp) for other in wanted_by_title.get(key and key[0], ()))):
                wanted[identity] = target, fp
                wanted_by_size.setdefault(fp['size'], []).append(fp)
                wanted_by_key.setdefault(key, []).append(fp)
                wanted_by_title.setdefault(key and key[0], []).append(fp)
        self.wanted = wanted

        def paths(ids):
            return [matched[i] for i in ids if i in matched]

        # Likes are under '' here. What this PC had at an earlier sync and has no more was removed on it: it stays removed
        here, phone = {'': desktop_likes, **desktop_lists}, {'': paths(phone_likes)}
        for p in phone_lists:
            phone.setdefault(p['name'], []).extend(paths(p['tracks']))
        seen = {name: [p for p in dict.fromkeys([*had.get(name, []), *here.get(name, [])])
                       if p in here.get(name, []) or p in phone.get(name, []) or p not in files]
                for name in {**had, **here} if name in here or name in phone}
        if dict(batch=batch, had=seen) != before:
            atomic_write(seen_path, json_bytes(dict(batch=batch, had=seen)))

        def additions(name, old):
            return [p for p in dict.fromkeys([*old, *(p for p in phone.get(name, []) if p not in seen.get(name, []))])
                    if p not in here.get(name, [])]

        added_likes = additions('', old_likes)
        added_lists = {}
        for name in dict.fromkeys([*old_lists, *(p['name'] for p in phone_lists)]):
            added = additions(name, old_lists.get(name, []))
            if added if name in here else name not in seen:
                added_lists[name] = added
        if (added_likes, added_lists) != pending:
            atomic_write(pending_path, merge_text(secrets.token_hex(16), added_likes, added_lists, tracks).encode('utf-8'))

        known = {values[-1] for _, values in events}
        rows = []
        for identity, at, listened, duration, play_id in phone_plays:
            path = matched.get(identity)
            if path is None or play_id in known:
                continue
            row = {k: tracks[path].get(k) or '' for k in ('title', 'artist', 'album', 'genre')}
            row.update(path=path, at=at, listened=listened, duration=duration, syncId=play_id)
            rows.append(row)
            known.add(play_id)
            events.append((row, [at, listened, duration, play_id]))
        append_plays(log, rows)

        ids = {path: digest(path) for path in tracks}
        catalog = []
        served = {}
        for path, (resolved, stamp) in files.items():
            if path in outside:
                continue   # the phone is only offered what is in the library
            file_id = digest(ids[path] + repr(stamp))
            served[file_id] = (resolved, stamp)
            catalog.append(dict(id=file_id, song=ids[path], **fps[path],
                                extension=resolved.suffix.lower()[1:], genre=tracks[path].get('genre') or ''))
        self.served = served
        for name, entries in added_lists.items():
            desktop_lists.setdefault(name, []).extend(entries)
        return dict(version=1, songs={ids[p]: fp for p, fp in fps.items()}, catalog=catalog,
                    liked=[ids[p] for p in desktop_likes + added_likes if p in ids],
                    playlists=[dict(id=digest(name), name=name, tracks=[ids[p] for p in dict.fromkeys(entries) if p in ids])
                               for name, entries in desktop_lists.items()],
                    plays=[[ids[row['path']], *values] for row, values in events],
                    wanted=[dict(id=identity, offset=self.received(identity)) for identity in wanted])

    @staticmethod
    def upload_path(root, identity, fp):
        """Where a song from the phone is put together, or None when it can't be taken. Nothing the phone wrote is in the name."""
        extension = '.' + str(fp.get('extension') or '')
        if not root or not ID.fullmatch(identity) or not 0 < fp['size'] <= MAX_SONG or extension not in library.EXTENSIONS:
            return None
        return os.path.join(root, 'From phone', f'{identity[:24]}-{fp["size"]}{extension}')

    def arrived(self):
        """Where the songs sent earlier are, by their upload_path."""
        return json.loads(text(self.folder / 'phone_sync_files.json') or '{}')

    @staticmethod
    def final_path(target, name):
        """The song's own file name when Windows can take it, numbered when another file has it."""
        folder, coded = os.path.split(target)
        stem, extension = os.path.splitext(str(name or ''))
        if (os.path.basename(stem) != stem or _is_reserved(stem + extension) or len(target) - len(coded) + len(stem) > 230
                or extension.lower() != os.path.splitext(coded)[1]):
            stem, extension = os.path.splitext(coded)
        path, number = os.path.join(folder, stem + extension), 1
        while os.path.exists(path):
            number += 1
            path = os.path.join(folder, f'{stem} ({number}){extension}')
        return path

    def received(self, identity):
        target, fp = self.wanted[identity]
        try:
            size = os.path.getsize(target + '.part')
        except OSError:
            return 0
        return size if size < fp['size'] else 0  # whole, but never put in place: take it again

    def keep(self, identity):
        """A song has arrived whole: the phone's tags go into Midnight's library with it."""
        part, fp = self.wanted.pop(identity)
        target = self.final_path(part, fp.get('name'))
        os.replace(part + '.part', target)
        atomic_write(self.folder / 'phone_sync_files.json', json_bytes({**self.arrived(), part: target}))
        tags = library.probe_tags(target) or {}
        tags.update({k: fp[k] for k in ('title', 'artist', 'album') if fp[k]}, duration=fp['durationMs'] / 1000 or tags.get('duration'))
        store = Store(str(self.folder / 'taste.db'))
        try:
            store.upsert_track(target, **tags)
        finally:
            store.close()


class PhoneSyncHandler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def reply(self, status, data=None):
        body = json_bytes(data if data is not None else {})
        self.send_response(status)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def authorized(self, secret):
        provided = self.headers.get('Authorization', '').encode('latin-1')
        if secret and secrets.compare_digest(provided, ('Bearer ' + secret).encode()):
            self.server.last_use = time.monotonic()
            return True
        self.reply(401)
        return False

    def do_POST(self):
        server = self.server
        if self.path == '/pair':
            if not self.authorized(server.pair_proof):
                server.wrong_codes += 1
                if server.pair_proof and server.wrong_codes >= CODE_TRIES:
                    server.stopping.set()
                return
            secret = secrets.token_urlsafe(32)
            atomic_write(server.folder / 'phone_sync.secret', secret.encode())
            server.secret, server.pair_proof = secret, ''
            self.reply(200, {'secret': secret, 'proof': code_proof(server.code, server.fingerprint, 'pc ' + secret)})
        elif self.authorized(server.secret):
            if self.path == '/done':
                server.finished = True
                server.stopping.set()
                self.reply(200)
            elif self.path == '/sync':
                try:
                    length = int(self.headers.get('Content-Length', '0'))
                    if not 0 < length <= MAX_BODY:
                        raise ValueError('Invalid request length')
                    scan_folders(server.folder, server.stopping)
                    response = server.data.merge(json.loads(self.rfile.read(length)))
                except (ValueError, TypeError, KeyError, AttributeError, OverflowError):
                    self.reply(400)
                    return
                except (OSError, sqlite3.Error):
                    self.reply(503)
                    return
                self.reply(200, response)
            else:
                self.reply(404)

    def do_PUT(self):
        if not self.authorized(self.server.secret):
            return
        data, identity = self.server.data, self.path.removeprefix('/song/')
        if identity not in data.wanted:
            self.reply(404)
            return
        target, fp = data.wanted[identity]
        size, offset = fp['size'], data.received(identity)
        part = re.fullmatch(r'bytes ([0-9]{1,19})-([0-9]{1,19})/([0-9]{1,19})', self.headers.get('Content-Range', ''))
        if not part or (int(part[2]) + 1, int(part[3])) != (size, size) or \
                self.headers.get('Content-Length') != str(size - int(part[1])):
            self.reply(400)
            return
        if int(part[1]) != offset:
            self.reply(409, {'offset': offset})
            return
        try:
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if shutil.disk_usage(os.path.dirname(target)).free - (size - offset) < KEEP_FREE:
                # The phone reads the answer only after sending: hang up with its bytes unread and it never gets it
                self.reply(507)
                left = size - offset
                while left and not self.server.stopping.is_set():
                    block = self.rfile.read1(min(left, 256 * 1024))
                    if not block:
                        break
                    left -= len(block)
                    self.server.last_use = time.monotonic()
                return
            with open(target + '.part', 'ab' if offset else 'wb') as out:
                while offset < size and not self.server.stopping.is_set():
                    block = self.rfile.read1(min(size - offset, 256 * 1024))
                    if not block:
                        return  # the phone went away: it carries on from here next time
                    out.write(block)
                    offset += len(block)
                    self.server.last_use = time.monotonic()
                out.flush()
                os.fsync(out.fileno())
            if offset == size:
                data.keep(identity)
        except ConnectionError:
            raise
        except (OSError, sqlite3.Error):
            self.reply(503)
            return
        self.reply(200 if offset == size else 503)

    def do_GET(self):
        if not self.authorized(self.server.secret):
            return
        item = self.server.data.served.get(self.path.removeprefix('/song/')) if self.path.startswith('/song/') else None
        if item is None:
            self.reply(404)
            return
        path, stamp = item
        try:
            if path.resolve(strict=True) != path:
                raise OSError('Song path has changed')
            stream = path.open('rb')
        except OSError:
            self.reply(404)
            return
        with stream:
            if file_stamp(os.fstat(stream.fileno())) != stamp:
                self.reply(409)
                return
            size = stamp[0]
            requested = self.headers.get('Range')
            match = re.fullmatch(r'bytes=([0-9]{1,19})-', requested or '')
            offset = int(match[1]) if match else 0
            if requested and (not match or offset >= size):
                self.reply(416)
                return
            self.send_response(206 if requested else 200)
            if requested:
                self.send_header('Content-Range', f'bytes {offset}-{size - 1}/{size}')
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(size - offset))
            self.end_headers()
            stream.seek(offset)
            remaining = size - offset
            while remaining and not self.server.stopping.is_set():
                block = stream.read(min(remaining, 256 * 1024))
                if not block:
                    break
                remaining -= len(block)
                if not remaining and file_stamp(os.fstat(stream.fileno())) != stamp:
                    break
                self.wfile.write(block)
                self.server.last_use = time.monotonic()


class PhoneSyncServer(HTTPServer):
    timeout = 0.5

    def __init__(self, address, folder):
        super().__init__(address, PhoneSyncHandler)
        try:
            folder.mkdir(parents=True, exist_ok=True)
            self.context, self.fingerprint = tls(folder)
            self.folder = folder
            self.code = new_code(lan_address() or '127.0.0.1')
            self.pair_proof = code_proof(self.code, self.fingerprint, 'phone')
            self.wrong_codes = 0
            self.secret = text(folder / 'phone_sync.secret').strip()
            self.data = SyncData(folder)
            self.stopping = threading.Event()
            self.finished = False
            self.last_use = time.monotonic()
        except BaseException:
            self.server_close()
            raise

    def server_bind(self):
        if os.name == 'nt':
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            self.allow_reuse_address = False
        super().server_bind()

    def get_request(self):
        connection, address = super().get_request()
        connection.settimeout(8)
        try:
            return self.context.wrap_socket(connection, server_side=True), address
        except OSError:
            connection.close()
            raise

    def handle_error(self, request, client_address):
        if not isinstance(sys.exception(), OSError):
            super().handle_error(request, client_address)

    def run(self):
        while not self.stopping.is_set() and time.monotonic() - self.last_use < 300:
            self.handle_request()


def main():
    """Prints "ready<TAB>code" when a phone can connect, and "done" when one has finished."""
    with PhoneSyncServer(('0.0.0.0', PORT), Path(data_dir()).resolve()) as server:
        def listen_for_stop():
            sys.stdin.read()  # ends when Midnight closes, or closes the pipe to stop syncing
            server.stopping.set()

        threading.Thread(target=listen_for_stop, daemon=True).start()
        scan_folders(server.folder, server.stopping)
        server.last_use = time.monotonic()
        print('ready', server.code, sep='\t', flush=True)
        server.run()
        if server.finished:
            print('done', flush=True)


if __name__ == '__main__':
    main()
