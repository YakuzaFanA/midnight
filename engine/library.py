import json
import os
import shutil
import subprocess

import bpm

EXTENSIONS = {'.flac', '.mp3', '.m4a', '.aac', '.ogg', '.opus', '.wav', '.wma', '.ape', '.wv', '.alac', '.aiff'}
ROOTS_FILE = 'music_dirs.txt'
ADDED_FILE = 'added_songs.tsv'   # written by the plugin when songs are added one by one
SCAN_LIMIT = 400
STAMP_PREFIX = 'scanned:'   # meta key per song: the file's size and change time when its tags were read


def find_probe():
    found = shutil.which('ffprobe')
    if found:
        return found
    ffmpeg = bpm.find_ffmpeg()
    if ffmpeg:
        sibling = os.path.join(os.path.dirname(ffmpeg), 'ffprobe.exe')
        if os.path.isfile(sibling):
            return sibling
    return None


def path_key(path):
    return os.path.normcase(os.path.abspath(path))


def in_roots(path, roots):
    """True when the song is inside one of the music folders. With no folders set, every song counts."""
    if not roots:
        return True
    target = path_key(path)
    for root in roots:
        root = path_key(root)
        if target == root or target.startswith(root.rstrip('\\/') + os.sep):   # a single added song, or a folder
            return True
    return False


def read_roots(data_dir):
    """Where the songs are: the folders in music_dirs.txt (one per line; blank lines and # comments ignored), plus the
    songs added one by one in Midnight (added_songs.tsv), which may sit outside those folders. Empty only when there is
    no file yet."""
    path = os.path.join(data_dir, ROOTS_FILE)
    if not os.path.isfile(path):
        return []
    with open(path, encoding='utf-8-sig', errors='replace') as f:   # Notepad may add a BOM
        lines = [line.strip() for line in f]
    folders = [line for line in lines if line and not line.startswith('#') and os.path.isdir(line)]
    roots = folders + [p for p in read_added(data_dir) if not (folders and in_roots(p, folders))]
    # An empty list would mean every song counts, so with every folder removed the list file stands in: it holds no song
    return roots or [path]


def read_added(data_dir):
    """The songs added one by one in Midnight that still exist (the T rows of added_songs.tsv)."""
    try:
        with open(os.path.join(data_dir, ADDED_FILE), encoding='utf-8-sig', errors='replace') as f:
            rows = [line.rstrip('\r\n').split('\t') for line in f]
    except OSError:
        return []
    return [row[1] for row in rows if len(row) > 1 and row[0] == 'T' and os.path.isfile(row[1])]


def audio_files(roots):
    seen_roots = set()
    for root in roots:
        key = path_key(root)
        if key in seen_roots:
            continue
        seen_roots.add(key)
        if os.path.isfile(root):
            if os.path.splitext(root)[1].lower() in EXTENSIONS:
                yield root
            continue
        for folder, _, names in os.walk(root):
            for name in sorted(names):
                if os.path.splitext(name)[1].lower() in EXTENSIONS:
                    yield os.path.join(folder, name)


def probe_tags(path):
    """Title, artist, album, genre and length of a song as a dict, or None when it cannot be read."""
    probe = find_probe()
    if not probe:
        return None
    command = [probe, '-v', 'error', '-show_entries', 'format=duration:format_tags', '-of', 'json', path]
    try:
        done = subprocess.run(command, capture_output=True, timeout=30)
        if done.returncode != 0:
            return None
        data = json.loads(done.stdout.decode('utf-8', 'replace') or '{}')['format']
    except (OSError, subprocess.TimeoutExpired, ValueError, KeyError):
        return None
    tags = {k.lower(): v for k, v in (data.get('tags') or {}).items()}
    try:
        duration = float(data.get('duration') or 0)
    except ValueError:
        duration = 0
    if duration <= 0:
        return None
    result = {'duration': duration}
    for field in ('title', 'artist', 'album', 'genre'):
        if tags.get(field):
            result[field] = tags[field].strip()
    return result


def file_stamp(path):
    """Size and change time of a file, or None when it cannot be read."""
    try:
        info = os.stat(path)
    except OSError:
        return None
    return f'{info.st_size}:{info.st_mtime_ns}'


def scan(store, roots, probe=probe_tags, limit=SCAN_LIMIT):
    """Adds songs found in the folders that the engine does not know yet, reads the tags again of songs whose file
    changed since, and fills in songs known only by a like. Returns how many were read."""
    known = {path_key(t['id']): t for t in store.tracks()}
    added = 0
    stamps = {}
    for path in audio_files(roots):
        key = path_key(path)
        row = known.get(key)
        stamp = file_stamp(path)
        if row is not None:
            saved = store.get_meta(STAMP_PREFIX + row['id'])
            if row.get('title') and (saved is None or saved == stamp):
                if saved is None and stamp:
                    stamps[row['id']] = stamp   # known from before stamps were kept: its file counts as read
                continue
        if limit is not None and added >= limit:
            break
        tags = probe(path)
        if tags is None:
            continue
        if row is None:
            tags.setdefault('title', os.path.splitext(os.path.basename(path))[0])
            store.upsert_track(path, **tags)
            known[key] = {'id': path, 'title': tags['title']}
        elif not row.get('title'):   # a like came first: fill in only what is missing
            tags.setdefault('title', os.path.splitext(os.path.basename(path))[0])
            store.upsert_track(row['id'], **{k: v for k, v in tags.items() if not row.get(k)})
            row['title'] = tags['title']
        else:   # the file changed: its tags now
            tags.setdefault('title', os.path.splitext(os.path.basename(path))[0])
            store.upsert_track(row['id'], **tags)
        if stamp:
            stamps[known[key]['id']] = stamp
        added += 1
    if stamps:
        with store.all_or_nothing():
            for track_id, stamp in stamps.items():
                store.set_meta(STAMP_PREFIX + track_id, stamp)
    return added
