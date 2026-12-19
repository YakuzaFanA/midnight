"""Song lyrics for the plugin's lyrics view, kept in the lyrics folder with an index the plugin reads.

Sources, in order: lyrics embedded in the song's tags, then LRCLIB (lrclib.net; only the artist, title, album and
length are sent, as the user agreed). Timed lyrics are saved as .lrc, plain ones as .txt. The plugin itself looks for
a .lrc or .txt next to the song first, so those are not copied here.

    python lyrics.py --song "C:\\Music\\song.flac"   lyrics for one song (the plugin runs this when a song starts)
    python lyrics.py --library                       slowly fills in the whole library (after a sync)
    python lyrics.py --recheck                       swaps saved lyrics that never sing the title for ones that do"""
import hashlib
import http.client
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

from datafile import file_lock, moved, online, read_json, write_json, write_text

FOLDER = 'lyrics'
INDEX = 'index.tsv'          # "song path<TAB>lyrics file" per line, read by the plugin
INDEX_LOCK = 'index.lock'
FILL_LOCK = 'filling.lock'   # a library fill is running (ignored once older than LOCK_HOURS)
LOCK_HOURS = 6
MISSES = 'misses.json'       # songs with no lyrics anywhere: {path: when}, tried again after RETRY_DAYS
RETRY_DAYS = 30
API = 'https://lrclib.net/api/'
USER_AGENT = 'MidnightDJ/0.1 (local music player)'
GAP = 1.0                    # seconds between LRCLIB requests when filling the library
DURATION_SLACK = 2.0         # a search result must be this close in length to be the same recording (a radio edit or live take is further off)
LRC_TIME = re.compile(r'\[([0-9]{1,3}):([0-9]{2})(?:[.:]([0-9]{1,3}))?\][ \t]*')
TIMED = re.compile(r'^\s*' + LRC_TIME.pattern, re.M)
LRC_OFFSET = re.compile(r'\[offset:[ \t]*([+-]?[0-9]+)[ \t]*\]', re.I)
# "(Remix)", "- 2012 Remastered", "[Demo]", "(feat. X)": dropped for a second, looser search
SUBTITLE = re.compile(r'\s+-[^-]+-\s*$')            # "FIRST LUCK -初めての幸運-"
ARTISTS = re.compile(r'\s*(?:;|,|&|\bfeat\.?|\bft\.)\s*', re.I)   # "Katy Perry;Snoop Dogg": the first one alone
EXTRAS = re.compile(r'\s*(?:[(\[][^)\]]*[)\]]|-\s*\d{4}\s*remaster(?:ed)?.*|-\s*remaster(?:ed)?.*)\s*$', re.I)


def folder_of(data_dir):
    return os.path.join(data_dir, FOLDER)


def is_timed(text):
    """True for LRC lyrics (lines starting with [mm:ss.xx])."""
    return len(TIMED.findall(text or '')) >= 3


def fits_duration(text, duration):
    if not (duration and duration > 0 and is_timed(text)):
        return True
    last_ms = -1
    offset_ms = 0
    for line in text.lstrip('\ufeff').splitlines():
        line = line.lstrip(' \t')
        offset = LRC_OFFSET.match(line)
        if offset:
            try:
                value = int(offset[1])
            except ValueError:
                continue
            if -2147483648 <= value <= 2147483647:
                offset_ms = value
            continue
        pos = 0
        while (stamp := LRC_TIME.match(line, pos)) and int(stamp[2]) < 60:
            minutes, seconds, fraction = stamp.groups()
            ms = (int(minutes) * 60 + int(seconds)) * 1000 + int((fraction or '').ljust(3, '0'))
            last_ms = max(last_ms, ms)
            pos = stamp.end()
    return last_ms < 0 or last_ms + offset_ms <= (duration + 5) * 1000


def read_index(data_dir):
    found = {}
    try:
        with open(os.path.join(folder_of(data_dir), INDEX), encoding='utf-8', errors='replace') as f:
            for line in f:
                song, _, file = line.rstrip('\r\n').partition('\t')
                if song and file:
                    found[os.path.normcase(song)] = (song, file)
    except OSError:
        pass
    return found


def known(data_dir, path):
    """The lyrics file already saved for a song, or None."""
    entry = read_index(data_dir).get(os.path.normcase(path))
    file = moved(entry[1], folder_of(data_dir)) if entry else None   # looked at for this one song only: an index can hold tens of thousands
    return file if file and os.path.isfile(file) else None


def save(data_dir, path, text):
    """Writes the lyrics and adds them to the index (re-read just before writing, since several runs may add songs)."""
    ext = '.lrc' if is_timed(text) else '.txt'
    name = hashlib.sha1(os.path.normcase(os.path.abspath(path)).encode('utf-8')).hexdigest()[:16] + ext
    file = os.path.join(folder_of(data_dir), name)
    write_text(file, text.strip() + '\n')
    with file_lock(os.path.join(folder_of(data_dir), INDEX_LOCK), wait=10.0) as acquired:
        if not acquired:
            raise TimeoutError('lyrics index lock timed out')
        index = read_index(data_dir)
        index[os.path.normcase(path)] = (path, file)
        write_text(os.path.join(folder_of(data_dir), INDEX), ''.join(f'{s}\t{f}\n' for s, f in index.values()))
    return file


def embedded(path):
    """Lyrics in the song's own tags (LYRICS, UNSYNCEDLYRICS, USLT, ©lyr), or None."""
    import library
    probe = library.find_probe()
    if not probe or not os.path.isfile(path):
        return None
    command = [probe, '-v', 'error', '-show_entries', 'format_tags:stream_tags', '-of', 'json', path]
    try:
        done = subprocess.run(command, capture_output=True, timeout=30,
                              creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        data = json.loads(done.stdout.decode('utf-8', 'replace') or '{}')
    except (OSError, subprocess.TimeoutExpired, ValueError):
        return None
    tag_sets = [data.get('format', {}).get('tags') or {}] + [s.get('tags') or {} for s in data.get('streams', [])]
    for tags in tag_sets:
        for name, value in tags.items():
            if 'lyric' in name.lower() and isinstance(value, str) and len(value.strip()) > 20:
                return value.replace('\r\n', '\n').strip()
    return None


class FetchError(Exception):
    pass


def _get(endpoint, **query):
    url = API + endpoint + '?' + urllib.parse.urlencode({k: v for k, v in query.items() if v})
    last_error = None
    for wait in (0, 4, 10):
        if wait:
            time.sleep(wait)
        try:
            request = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
            with urllib.request.urlopen(request, timeout=20) as response:
                return json.loads(response.read(2_000_000))
        except urllib.error.HTTPError as error:
            error.close()
            if error.code == 404:
                return None
            if error.code not in (429, 500, 502, 503):
                raise FetchError(f'HTTP {error.code}') from error
            last_error = error
        except (OSError, ValueError, http.client.HTTPException) as error:
            raise FetchError(error) from error
    raise FetchError(last_error) from last_error


def pick(record):
    """Timed lyrics when there are some, else plain ones, else a note for an instrumental; None when empty."""
    if not isinstance(record, dict):
        return None
    if record.get('instrumental'):
        return 'Instrumental'
    return (record.get('syncedLyrics') or record.get('plainLyrics') or '').strip() or None


def _words(text):
    return re.sub(r"[^a-z0-9' ]+", ' ', (text or '').lower().replace('’', "'")).split()


def sings_title(lyrics, title):
    """True when the lyrics contain the song's title (without brackets), e.g. a clean "Forget You" mentions forget
    you, while the explicit version filed under the same name does not."""
    wanted = _words(EXTRAS.sub('', SUBTITLE.sub('', title or '')))
    if not wanted:
        return True
    said = _words(re.sub(r'\[[^\]]*\]', ' ', lyrics or ''))
    return any(said[i:i + len(wanted)] == wanted for i in range(len(said) - len(wanted) + 1))


def best_match(results, duration, title=None):
    """The search result closest in length (within DURATION_SLACK): ones that sing the title first, then timed ones."""
    fitting = [r for r in results or [] if isinstance(r, dict) and pick(r)
               and (not duration or abs((r.get('duration') or 0) - duration) <= DURATION_SLACK)]
    fitting.sort(key=lambda r: (bool(title) and not sings_title(pick(r), title), not r.get('syncedLyrics'),
                                abs((r.get('duration') or 0) - (duration or 0))))
    return fitting[0] if fitting else None


def lrclib(artist, title, album=None, duration=None, get=_get):
    """Lyrics from LRCLIB: the exact recording first, then a search, then a search without "(Remix)"-style extras.
    Exact lyrics that never sing the title (an explicit version filed under the clean title) give way to a search
    result that does."""
    if not artist or not title:
        return None
    exact = pick(get('get', artist_name=artist, track_name=title, album_name=album,
                     duration=int(round(duration)) if duration else None))
    if exact and (exact == 'Instrumental' or sings_title(exact, title)):
        return exact
    loose = SUBTITLE.sub('', EXTRAS.sub('', title)).strip()
    first_artist = ARTISTS.split(artist)[0].strip()
    fallback = exact
    for who, name in dict.fromkeys([(artist, title), (artist, loose), (first_artist, loose)]):
        if who and name:
            found = pick(best_match(get('search', artist_name=who, track_name=name), duration, title))
            if found and sings_title(found, title):
                return found
            fallback = fallback or found
    return fallback


def find(data_dir, track, fetch=lrclib, probe=embedded, now=None):
    """Lyrics file for a song (track: the store row: id is the path), fetching them when needed. None when there are
    none, or when the song was looked up in the last RETRY_DAYS without luck."""
    path = track['id']
    saved = known(data_dir, path)
    if saved:
        return saved
    now = time.time() if now is None else now
    misses_path = os.path.join(folder_of(data_dir), MISSES)
    misses = read_json(misses_path)
    missed = misses.get(path)
    if isinstance(missed, (int, float)) and not isinstance(missed, bool) and now - missed < RETRY_DAYS * 86400:
        try:
            changed = os.path.getmtime(path) > missed   # words may have been put in the file since: read them, ask no one
        except OSError:
            changed = False
        text = probe(path) if changed else None
        return save(data_dir, path, text) if text and fits_duration(text, track.get('duration')) else None
    duration = track.get('duration')
    text = probe(path)
    if not fits_duration(text, duration):
        text = None
    failed = False
    if not text or not sings_title(text, track.get('title')):
        # Tags can hold another version's words (the explicit lyrics in a clean "Forget You"): one that sings the title wins
        try:
            web = fetch and fetch(track.get('artist'), track.get('title'), track.get('album'), duration)
        except FetchError:
            web = None
            failed = True
        if web and fits_duration(web, duration) and (not text or sings_title(web, track.get('title'))):
            text = web
    if text:
        return save(data_dir, path, text)
    if not fetch or failed:
        return None   # online lookups are off or the service failed: retry next time
    misses[path] = now
    write_json(misses_path, misses)
    return None


def track_for(store, path):
    """The store row for a song, else its tags read from the file, else None."""
    for row in store.tracks():
        if os.path.normcase(row['id']) == os.path.normcase(path):
            if row.get('title') and row.get('artist'):
                return row
            break
    import library
    tags = library.probe_tags(path)
    return dict(tags, id=path) if tags else None


def fill_library(data_dir, tracks, fetch=lrclib, probe=embedded, gap=GAP, limit=None):
    """Looks up lyrics for every song that has none yet, pausing between online lookups. Returns how many were found."""
    found = 0
    index = read_index(data_dir)
    for count, track in enumerate(t for t in tracks if os.path.normcase(t['id']) not in index):
        if limit is not None and count >= limit:
            break
        if not online(data_dir):
            break
        looked = False

        def tracked_fetch(artist, title, *rest):
            nonlocal looked
            looked = bool(artist and title) if fetch is lrclib else True
            return fetch(artist, title, *rest)

        if find(data_dir, track, tracked_fetch if fetch else None, probe):
            found += 1
        if looked and gap:
            time.sleep(gap)
    return found


def recheck(data_dir, tracks, fetch=lrclib, gap=GAP):
    """Looks again at saved lyrics that never sing the song's title (possibly another version's words) and swaps in
    LRCLIB's that do. Returns (looked at, replaced)."""
    by_path = {os.path.normcase(t['id']): t for t in tracks}
    looked = replaced = 0
    for key, (song, file) in read_index(data_dir).items():
        track = by_path.get(key)
        file = moved(file, folder_of(data_dir))
        try:
            with open(file, encoding='utf-8', errors='replace') as f:
                text = f.read()
        except OSError:
            continue
        if not track or not track.get('title') or text.strip() == 'Instrumental' or sings_title(text, track['title']):
            continue
        if not online(data_dir):
            break
        looked += 1
        try:
            fetched = fetch(track.get('artist'), track.get('title'), track.get('album'), track.get('duration'))
        except FetchError:
            fetched = None
        if (fetched and fits_duration(fetched, track.get('duration'))
                and sings_title(fetched, track['title']) and fetched.strip() != text.strip()):
            new_file = save(data_dir, song, fetched)
            if os.path.normcase(new_file) != os.path.normcase(file):
                os.remove(file)
            replaced += 1
        if gap:
            time.sleep(gap)
    return looked, replaced


def spawn_fill():
    """Starts a hidden, low-priority library fill and returns at once."""
    flags = (getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'DETACHED_PROCESS', 0)
             | getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    try:
        subprocess.Popen([sys.executable, os.path.abspath(__file__), '--library'], cwd=os.path.dirname(os.path.abspath(__file__)),
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=flags)
    except OSError:
        pass


def main(argv):
    import sync
    from store import Store
    data_dir = sync.data_dir()
    store = Store(os.path.join(data_dir, 'taste.db'))
    try:
        if len(argv) >= 2 and argv[0] == '--song':
            track = track_for(store, argv[1])
            if track and online():
                import covers
                covers.find(data_dir, track)  # first: the Discord status shows it as soon as it is there
            print(find(data_dir, track, lrclib if online() else None) if track else None)
        elif argv[:1] in (['--recheck'], ['--library']) and not online():
            print('online lookups are off')
        elif argv[:1] == ['--recheck']:
            print(*recheck(data_dir, store.tracks()), 'looked at, replaced')
        elif argv[:1] == ['--library']:
            lock = os.path.join(folder_of(data_dir), FILL_LOCK)
            try:
                if time.time() - os.path.getmtime(lock) < LOCK_HOURS * 3600:
                    return 0
            except OSError:
                pass
            write_text(lock, str(os.getpid()))
            try:
                print(fill_library(data_dir, store.tracks()), 'songs got lyrics')
            finally:
                os.remove(lock)
        else:
            print(__doc__)
            return 2
    finally:
        store.close()
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
