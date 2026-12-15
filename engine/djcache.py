"""Intros made ahead of time for the songs coming up in the DJ list, so the DJ never waits on its voice.

Each cached intro is a small JSON file plus its WAV in dj_cache/, keyed by the song's path. At most MAX_ENTRIES are
kept, and only one background prefetcher runs at a time (a lock file), so caching never piles up work."""
import hashlib
import json
import os
import tempfile
import time

CACHE_DIR = 'dj_cache'
MAX_ENTRIES = 10
LOCK_FILE = 'prefetch.lock'
LOCK_STALE_SECONDS = 600
SPENT_AUDIO_SECONDS = 3600


def folder(data_dir):
    return os.path.join(data_dir, CACHE_DIR)


def key(path):
    return hashlib.sha1(os.path.normcase(path).encode('utf-8')).hexdigest()[:16]


def entry_file(data_dir, path):
    return os.path.join(folder(data_dir), key(path) + '.json')


def audio_file(data_dir, path):
    return os.path.join(folder(data_dir), key(path) + '.wav')


def _entries(data_dir):
    try:
        names = os.listdir(folder(data_dir))
    except OSError:
        return []
    return [os.path.join(folder(data_dir), n) for n in names if n.endswith('.json')]


def count(data_dir):
    return len(_entries(data_dir))


def get(data_dir, path):
    """The cached intro for this song, or None. An entry whose audio is gone is not usable."""
    try:
        with open(entry_file(data_dir, path), encoding='utf-8') as f:
            entry = json.load(f)
    except (OSError, ValueError):
        return None
    if not isinstance(entry, dict) or not entry.get('text') or not entry.get('audio') or not os.path.exists(entry['audio']):
        return None
    if os.path.normcase(entry.get('path', '')) != os.path.normcase(path):
        return None
    return entry


INDEX_FILE = 'ready.tsv'


def write_index(data_dir):
    """dj_cache/ready.tsv: one line per ready intro, "path<TAB>audio<TAB>text", so the plugin can speak the intro of
    any song the moment it starts, however fast the listener skips."""
    rows = []
    for entry_path in _entries(data_dir):
        try:
            with open(entry_path, encoding='utf-8') as f:
                entry = json.load(f)
        except (OSError, ValueError):
            continue
        if isinstance(entry, dict) and entry.get('path') and entry.get('text') and entry.get('audio') \
                and os.path.exists(entry['audio']):
            rows.append('\t'.join(str(entry[k]).replace('\t', ' ').replace('\n', ' ') for k in ('path', 'audio', 'text')))
    os.makedirs(folder(data_dir), exist_ok=True)
    fd, temp = tempfile.mkstemp(dir=folder(data_dir), prefix='ready.', suffix='.tmp')
    with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as f:
        f.write(''.join(row + '\n' for row in rows))
    os.replace(temp, os.path.join(folder(data_dir), INDEX_FILE))


def put(data_dir, path, text, audio):
    os.makedirs(folder(data_dir), exist_ok=True)
    target = entry_file(data_dir, path)
    fd, temp = tempfile.mkstemp(dir=folder(data_dir), prefix='entry.', suffix='.tmp')
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            json.dump({'path': path, 'text': text, 'audio': audio, 'at': time.time()}, f, ensure_ascii=False)
        os.replace(temp, target)
    except BaseException:
        try:
            os.unlink(temp)
        except OSError:
            pass
        raise
    evict(data_dir)
    write_index(data_dir)


def take(data_dir, path):
    """Hands out the cached intro and forgets it, so the same words are never used twice. The WAV stays until pruned,
    because the plugin is about to play it."""
    entry = get(data_dir, path)
    if entry:
        try:
            os.unlink(entry_file(data_dir, path))
        except OSError:
            pass
        write_index(data_dir)
    return entry


def _remove_entry(entry_path):
    for name in (entry_path, entry_path[:-5] + '.wav'):
        try:
            os.unlink(name)
        except OSError:
            pass


def evict(data_dir, keep=MAX_ENTRIES):
    """Keeps the newest `keep` entries, removing older ones with their audio."""
    files = sorted(_entries(data_dir), key=lambda p: os.path.getmtime(p), reverse=True)
    for stale in files[keep:]:
        _remove_entry(stale)


def keep_only(data_dir, paths):
    """Removes cached intros not in `paths` so stale songs never block the cache."""
    wanted = {key(p) for p in paths if p}
    removed = 0
    for entry_path in _entries(data_dir):
        stem = os.path.splitext(os.path.basename(entry_path))[0]
        if stem not in wanted:
            _remove_entry(entry_path)
            removed += 1
    if removed:
        write_index(data_dir)
    return removed


def prune_spent_audio(data_dir, now=None, max_age=SPENT_AUDIO_SECONDS):
    """Removes WAVs whose intro was already used, once they are old enough to have finished playing."""
    now = time.time() if now is None else now
    try:
        names = os.listdir(folder(data_dir))
    except OSError:
        return
    for name in names:
        if not name.endswith('.wav') or os.path.exists(os.path.join(folder(data_dir), name[:-4] + '.json')):
            continue
        full = os.path.join(folder(data_dir), name)
        try:
            if now - os.path.getmtime(full) > max_age:
                os.unlink(full)
        except OSError:
            pass


def upcoming(order, after_path, limit=MAX_ENTRIES):
    """The songs that follow after_path in the DJ list order (wrapping), at most `limit`, never after_path itself."""
    if not order:
        return []
    norm = [os.path.normcase(p) for p in order]
    target = os.path.normcase(after_path or '')
    start = norm.index(target) + 1 if target in norm else 0
    out = []
    for i in range(len(order)):
        candidate = order[(start + i) % len(order)]
        if os.path.normcase(candidate) == target:
            continue
        out.append(candidate)
        if len(out) >= limit:
            break
    return out


def busy(data_dir):
    """True while a prefetcher is working (its lock is there and not abandoned)."""
    try:
        return time.time() - os.path.getmtime(os.path.join(folder(data_dir), LOCK_FILE)) < LOCK_STALE_SECONDS
    except OSError:
        return False


def wait_for(data_dir, path, seconds, interval=0.5):
    """take(), but while a prefetcher is still making intros, waits up to `seconds` for the one for path to appear."""
    waited = 0.0
    while True:
        entry = take(data_dir, path)
        if entry or waited >= seconds or not busy(data_dir):
            return entry
        time.sleep(interval)
        waited += interval


def acquire_lock(data_dir, now=None):
    """True when this process may prefetch. A lock older than LOCK_STALE_SECONDS is treated as abandoned."""
    now = time.time() if now is None else now
    os.makedirs(folder(data_dir), exist_ok=True)
    lock = os.path.join(folder(data_dir), LOCK_FILE)
    try:
        if now - os.path.getmtime(lock) < LOCK_STALE_SECONDS:
            return False
        os.unlink(lock)
    except OSError:
        pass
    try:
        fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
    except OSError:
        return False
    with os.fdopen(fd, 'w') as f:
        f.write(str(os.getpid()))
    return True


def release_lock(data_dir):
    try:
        os.unlink(os.path.join(folder(data_dir), LOCK_FILE))
    except OSError:
        pass
