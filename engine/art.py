import hashlib
import os
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

import bpm
import library
from datafile import moved

SIZE = 256
TRIED_PREFIX = 'art_tried:'
FOLDER_PREFIX = 'folder_'
WEB_PREFIX = 'web_'
WEB_TRIED = 'web_art_tried:'
FOLDER_NAMES = ('cover.jpg', 'cover.png', 'folder.jpg', 'folder.png')
MAX_COVER_BYTES = 32 * 1024 * 1024
MAX_COVER_PIXELS = 32 * 1024 * 1024
WORKERS = min(8, os.cpu_count() or 2)   # songs whose picture is read at the same time: one ffmpeg each, so a first scan is not one after another


def cache_name(path):
    """The cover is cached under the file's path, size and date, so replacing the file refreshes it."""
    info = os.stat(path)
    key = f'{os.path.abspath(path)}|{info.st_size}|{int(info.st_mtime)}'
    return hashlib.sha1(key.encode('utf-8')).hexdigest() + '.jpg'


def _thumbnail(source, out, embedded, input_options=()):
    """Writes a SIZE x SIZE square JPEG of the picture in source (a song's embedded picture, or an image file or link)
    to out. Returns out, or None when ffmpeg is missing or could not read a picture."""
    ffmpeg = bpm.find_ffmpeg()
    if not ffmpeg:
        return None
    os.makedirs(os.path.dirname(out), exist_ok=True)
    if os.path.isfile(out) and os.path.getsize(out) > 0:
        return out
    scale = f'scale={SIZE}:{SIZE}:force_original_aspect_ratio=increase,crop={SIZE}:{SIZE}'
    pick = ['-map', '0:v:0'] if embedded else []
    command = [ffmpeg, '-v', 'error', '-y', *input_options, '-i', source,
               *pick, '-frames:v', '1', '-vf', scale, '-q:v', '3', out]
    try:
        done = subprocess.run(command, capture_output=True, timeout=60,
                              creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    except (OSError, subprocess.TimeoutExpired):
        done = None
    if done is None or done.returncode != 0 or not os.path.isfile(out) or os.path.getsize(out) == 0:
        if os.path.isfile(out):
            os.remove(out)
        return None
    return out


def extract_art(path, cache_dir):
    """Square thumbnail of the picture embedded in the song, or None."""
    if not os.path.isfile(path):
        return None
    return _thumbnail(path, os.path.join(cache_dir, cache_name(path)), embedded=True)


def _single_album(store, folder, songs):
    # Recheck the tags when files change or appear, even if the library hasn't indexed them yet.
    versions = []
    for song in sorted(songs, key=lambda entry: entry.name):
        info = song.stat()
        versions.append((song.name, info.st_size, info.st_mtime_ns))
    key = 'folder_album:' + library.path_key(folder)
    version = hashlib.sha1(repr(versions).encode('utf-8')).hexdigest()
    if store.get_meta(key) == version:
        return True
    album = None
    for song in songs:
        tags = library.probe_tags(song.path)
        name = (tags or {}).get('album')
        if not name or (album is not None and name != album):
            return False
        album = name
    store.set_meta(key, version)
    return True


def _folder_art(store, folder, cache_dir):
    candidates, songs = [], []
    try:
        with os.scandir(folder) as entries:
            for entry in entries:
                name = entry.name.lower()
                if name in FOLDER_NAMES and entry.is_file():
                    candidates.append((FOLDER_NAMES.index(name), entry.path))
                elif os.path.splitext(name)[1] in library.EXTENSIONS and entry.is_file():
                    songs.append(entry)
        if not candidates or not songs or not _single_album(store, folder, songs):
            return None
    except OSError:
        return None
    for _, source in sorted(candidates):
        try:
            with open(source, 'rb') as image:
                info = os.fstat(image.fileno())
            if not 0 < info.st_size <= MAX_COVER_BYTES:
                continue
            version = f'{library.path_key(source)}|{info.st_size}|{info.st_mtime_ns}'
            name = FOLDER_PREFIX + hashlib.sha1(version.encode('utf-8')).hexdigest() + '.jpg'
            out = os.path.join(cache_dir, name)
            if os.path.isfile(out) and os.path.getsize(out) > 0:
                return out
            decoder = 'png_pipe' if source.lower().endswith('.png') else 'jpeg_pipe'
            options = ['-xerror', '-protocol_whitelist', 'file', '-max_pixels', str(MAX_COVER_PIXELS), '-f', decoder]
            os.makedirs(cache_dir, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=cache_dir) as work:
                image = _thumbnail(source, os.path.join(work, name), embedded=False, input_options=options)
                if image:
                    os.replace(image, out)
                    return out
        except OSError:
            continue
    return None


def folder_thumbnail(store, song, cache_dir, folders):
    """A shared thumbnail for eligible songs, with one folder check per scan."""
    if os.path.splitext(song)[1].lower() not in library.EXTENSIONS:
        return None
    folder = os.path.abspath(os.path.dirname(song))
    key = library.path_key(folder)
    if key not in folders:
        folders[key] = _folder_art(store, folder, cache_dir)
    return folders[key]


def web_thumbnail(url, cache_dir):
    """Square thumbnail of a cover on the web (for songs with no embedded picture), shared by every song that uses
    the same link. None when it cannot be fetched."""
    name = WEB_PREFIX + hashlib.sha1(url.encode('utf-8')).hexdigest() + '.jpg'
    return _thumbnail(url, os.path.join(cache_dir, name), embedded=False)


def _wants_embedded(store, track, can_extract):
    """(version, check) for a song: whether its embedded picture should be read this run."""
    song = track['id']
    try:
        version = cache_name(song) if os.path.isfile(song) else None
    except OSError:
        version = None
    old = track.get('art')
    name = os.path.basename(old or '')
    tried = store.get_meta(TRIED_PREFIX + song)
    fallback = not old or name.startswith(FOLDER_PREFIX) or name.startswith(WEB_PREFIX)
    return version, bool(can_extract and version is not None and tried != version and (bool(tried) or fallback))


def _prefetch(store, cache_dir, limit):
    """Reads the pictures of the songs the scan is about to check, several at once. The thumbnails land in the cache folder,
    so the one-by-one pass that follows finds each one ready. A few more than the batch limit are read, for songs that
    have no picture."""
    if limit == 0:
        return
    wanted = []
    for track in store.tracks():
        if _wants_embedded(store, track, True)[1]:
            wanted.append(track['id'])
        if limit is not None and len(wanted) >= limit + WORKERS:
            break
    if len(wanted) > 1:
        with ThreadPoolExecutor(WORKERS) as pool:
            list(pool.map(lambda song: extract_art(song, cache_dir), wanted))


def scan(store, cache_dir, extract=extract_art, limit=None):
    """Checks embedded art once per song version and uses folder covers for single-album folders.
    Returns {track_id: art path} for the covers that changed."""
    healed = {}
    for track in store.tracks():   # after the data folder moved, saved cover paths still name the old place
        path = moved(track.get('art'), cache_dir)
        if path != track.get('art'):
            store.upsert_track(track['id'], art=path)
            healed[track['id']] = path
    can_extract = extract is not extract_art or bpm.find_ffmpeg()
    if extract is extract_art and can_extract:
        _prefetch(store, cache_dir, limit)
    found, folders, checked = {}, {}, 0
    for track in store.tracks():
        song, old = track['id'], track.get('art')
        name = os.path.basename(old or '')
        from_folder = name.startswith(FOLDER_PREFIX)
        # Existing folder covers can become wrong even when this run's discovery batch is full.
        if not from_folder and (not can_extract or (limit is not None and checked >= limit)):   # songs with no picture count too
            continue
        try:
            version = cache_name(song) if os.path.isfile(song) else None
        except OSError:
            version = None
        if not version and not from_folder:
            continue
        key = TRIED_PREFIX + song
        tried = store.get_meta(key)
        fallback = not old or from_folder or name.startswith(WEB_PREFIX)
        check_embedded = can_extract and version is not None and tried != version and (bool(tried) or fallback)
        checked += check_embedded
        image = extract(song, cache_dir) if check_embedded else None
        if not image and fallback and version:
            image = folder_thumbnail(store, song, cache_dir, folders)
        if image != old and (image or from_folder):
            if not image:
                store.set_meta(WEB_TRIED + song, '')
            store.upsert_track(song, art=image)
            found[song] = image
        if check_embedded:
            store.set_meta(key, version)
    return {**healed, **found}
