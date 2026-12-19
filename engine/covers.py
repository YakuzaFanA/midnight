"""Cover links for the Discord status: Discord can only show an image from the web, not a file on this computer.

A song's cover is its album's on the web: Apple's iTunes Search, then MusicBrainz / the Cover Art Archive; for songs
whose tags name no album, the release found by artist and exact title (only artist, album and title are sent). One
lookup per album or song, kept in covers.json; songs are listed in covers.tsv ("song path<TAB>image link") for the
plugin. A miss is tried again after RETRY_DAYS. An iTunes result is used only when artist and name both match.
(Covers ripped from the songs were uploaded to catbox.moe for a while, but Discord does not show catbox images.)
The same web covers also fill in Midnight's own art for songs with no embedded or folder cover (fill_art)."""
import http.client
import json
import os
import re
import time
import urllib.parse
import urllib.error
import urllib.request

import art
import musicfacts
from art import WEB_TRIED
from datafile import file_lock, online, read_json, write_json, write_text

CACHE = 'covers.json'      # {"artist|album": {"url": link or "", "at": when looked up}}
INDEX = 'covers.tsv'
INDEX_LOCK = 'covers.lock'
RETRY_DAYS = 30
MIN_SCORE = 95
CAA = 'https://coverartarchive.org/release-group/{}/front-250'
ITUNES = 'https://itunes.apple.com/search?'
FILL_LOCK = 'covers_filling.lock'
GAP = 3.0                      # seconds between lookups when filling the library (iTunes allows ~20 a minute)


def album_key(artist, album):
    return musicfacts.key(artist) + '|' + musicfacts.key(album)


def resolve(url, timeout=15):
    """The Cover Art Archive link itself when it leads to an image, else None. The link is kept, not the archive.org
    storage server it redirects to: those addresses change and Discord did not show them."""
    request = urllib.request.Request(url, method='HEAD', headers={'User-Agent': musicfacts.USER_AGENT})
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return url if response.status == 200 else None
    except urllib.error.HTTPError as error:
        error.close()
        if error.code == 404:
            return None
        raise musicfacts.FetchError(f'HTTP {error.code}') from error
    except (urllib.error.URLError, OSError, ValueError, http.client.HTTPException) as error:
        raise musicfacts.FetchError(error) from error


def plain_name(text):
    """An album or artist name for comparing: lower case, no brackets ("(Deluxe Version)") or " - Single"/" - EP",
    only letters and digits."""
    text = re.sub(r'\s*[(\[][^)\]]*[)\]]', '', musicfacts.key(text))
    text = re.sub(r'\s+-\s+(single|ep)$', '', text)
    return re.sub(r'[^\w]+', ' ', text).strip()


def _itunes_get(term, entity='album'):
    url = ITUNES + urllib.parse.urlencode({'term': term, 'entity': entity, 'limit': 10})
    request = urllib.request.Request(url, headers={'User-Agent': musicfacts.USER_AGENT})
    try:
        with urllib.request.urlopen(request, timeout=15) as response:
            return json.loads(response.read(1_000_000))
    except urllib.error.HTTPError as error:
        error.close()
        if error.code == 404:
            return None
        raise musicfacts.FetchError(f'HTTP {error.code}') from error
    except (urllib.error.URLError, OSError, ValueError, http.client.HTTPException) as error:
        raise musicfacts.FetchError(error) from error


def itunes(artist, album, get=_itunes_get):
    """A 512 px cover from iTunes Search when an album there has the same artist and name, else ''."""
    want_artist, want_album = plain_name(artist), plain_name(album)
    for result in (get(f'{artist} {album}') or {}).get('results') or []:
        art = result.get('artworkUrl100') or ''
        if (want_artist in plain_name(result.get('artistName')) and plain_name(result.get('collectionName')) == want_album
                and art.startswith('https://')):
            return art.replace('100x100bb', '512x512bb')
    return ''


def itunes_song(artist, title, get=_itunes_get):
    """The 512 px cover of the release a song is on, from iTunes, when a song there has the same artist and title;
    for songs whose tags name no album. '' otherwise."""
    want_artist, want_title = plain_name(artist), plain_name(title)
    if not want_artist or not want_title:
        return ''
    whole = lambda text: re.sub(r'[^\w]+', ' ', musicfacts.key(text)).strip()  # noqa: E731  (brackets kept)
    results = [r for r in (get(f'{artist} {title}', 'song') or {}).get('results') or []
               if want_artist in plain_name(r.get('artistName')) and (r.get('artworkUrl100') or '').startswith('https://')]
    # The exact title first, so "Megalovania" never takes the cover of "Megalovania (Pegboard Nerds Remix)"
    for same in (lambda r: whole(r.get('trackName')) == whole(title),
                 lambda r: plain_name(r.get('trackName')) == want_title):
        for result in results:
            if same(result):
                return result['artworkUrl100'].replace('100x100bb', '512x512bb')
    return ''


def musicbrainz(artist, album, get=musicfacts._mb, check=resolve):
    """A web link to the album's front cover from the Cover Art Archive, or '' when there is no close match or cover."""
    query = f'releasegroup:"{musicfacts._quote(album)}" AND artist:"{musicfacts._quote(artist)}"'
    found = (get('release-group', query=query, limit=3) or {}).get('release-groups') or []
    if not found or (found[0].get('score') or 0) < MIN_SCORE:
        return ''
    return check(CAA.format(found[0]['id'])) or ''


def lookup(artist, album):
    """The album's cover link: iTunes first (its image server is one Discord loads reliably; links to archive.org's
    storage servers did not show up), then the Cover Art Archive; '' when neither has it."""
    try:
        link = itunes(artist, album)
    except musicfacts.FetchError:
        link = musicbrainz(artist, album)
        if not link:
            raise   # iTunes may still have it: not a miss
    return link or musicbrainz(artist, album)


def read_index(data_dir):
    links = {}
    try:
        with open(os.path.join(data_dir, INDEX), encoding='utf-8', errors='replace') as f:
            for line in f:
                song, _, url = line.rstrip('\r\n').partition('\t')
                if song and url:
                    links[os.path.normcase(song)] = (song, url)
    except OSError:
        pass
    return links


def _album_cover(data_dir, track, look=lookup, now=None, cache=None):
    artist, album = (track.get('artist') or '').split(';')[0].strip(), track.get('album') or ''
    if not artist or not album:
        return ''
    now = time.time() if now is None else now
    key = album_key(artist, album)
    cache_path = os.path.join(data_dir, CACHE)
    entry = (read_json(cache_path) if cache is None else cache).get(key)
    if not entry or (not entry.get('url') and now - entry.get('at', 0) >= RETRY_DAYS * 86400):
        entry = {'url': look(artist, album), 'at': now}
        saved = read_json(cache_path)  # read again: another run may have added albums since prefill read the file
        saved[key] = entry
        write_json(cache_path, saved)
        if cache is not None:
            cache[key] = entry
    return entry['url']


def album_cover(data_dir, track, look=lookup, now=None):
    """A web cover for the song's album (iTunes, then the Cover Art Archive), looked up once per album; ''."""
    try:
        return _album_cover(data_dir, track, look, now)
    except musicfacts.FetchError:
        return ''


def _web_cover(data_dir, track, look=lookup, look_song=itunes_song, now=None, cache=None):
    if track.get('album'):
        link = _album_cover(data_dir, track, look, now, cache=cache)
        if link:
            return link
    # no album in the tags, or one that finds nothing (a compilation): the song itself
    artist, title = (track.get('artist') or '').split(';')[0].strip(), track.get('title') or ''
    if not artist or not title:
        return ''
    now = time.time() if now is None else now
    key = 'song:' + album_key(artist, title)
    cache_path = os.path.join(data_dir, CACHE)
    entry = (read_json(cache_path) if cache is None else cache).get(key)
    if not entry or (not entry.get('url') and now - entry.get('at', 0) >= RETRY_DAYS * 86400):
        entry = {'url': look_song(artist, title), 'at': now}
        saved = read_json(cache_path)
        saved[key] = entry
        write_json(cache_path, saved)
        if cache is not None:
            cache[key] = entry
    return entry['url']


def web_cover(data_dir, track, look=lookup, look_song=itunes_song, now=None, cache=None):
    """A web cover for a song without one of its own: its album's, else (no album in the tags, or nothing found for it) the release the song
    is on, found by artist and title. Looked up once per album or song (covers.json). '' when there is none."""
    try:
        return _web_cover(data_dir, track, look, look_song, now, cache=cache)
    except musicfacts.FetchError:
        return ''


def fill_art(store, data_dir, cover=web_cover, thumb=None, gap=GAP, limit=None, now=None):
    """Fills in folder or web art for songs already checked for embedded art. Web misses are retried after RETRY_DAYS.
    Returns how many songs got a cover."""
    if thumb is None:
        thumb = art.web_thumbnail
    now = time.time() if now is None else now
    found, looked = 0, False
    cache_dir, folders = os.path.join(data_dir, 'art'), {}

    def track_look(a, b):
        nonlocal looked
        looked = True
        return lookup(a, b)

    def track_song(a, t):
        nonlocal looked
        looked = True
        return itunes_song(a, t)

    for track in store.tracks():
        if limit is not None and found >= limit:
            break
        song = track['id']
        checked = store.get_meta(art.TRIED_PREFIX + song)
        if track.get('art') or not checked:
            continue  # has a cover, or the local scan has not checked it yet
        if os.path.isfile(song):
            try:
                if checked != art.cache_name(song):
                    continue
            except OSError:
                continue
            image = art.folder_thumbnail(store, song, cache_dir, folders)
            if image:
                found += store.set_art_if_missing(song, image)
                continue
        tried = store.get_meta(WEB_TRIED + song)
        if tried and now - float(tried) < RETRY_DAYS * 86400:
            continue
        if not online(data_dir):
            break
        looked = cover is not web_cover
        try:
            link = (_web_cover(data_dir, track, look=track_look, look_song=track_song, now=now)
                    if cover is web_cover else cover(data_dir, track))
        except musicfacts.FetchError:
            if looked and gap:
                time.sleep(gap)
            continue
        image = thumb(link, cache_dir) if link else None
        saved = image and store.set_art_if_missing(song, image)
        if saved:
            found += 1
        if saved or not link:   # a cover that could not be downloaded is tried again next time
            store.set_meta(WEB_TRIED + song, now)
        if looked and gap:
            time.sleep(gap)
    return found


def prefill(data_dir, tracks, look=lookup, look_song=itunes_song, gap=GAP):
    """Finds the Discord cover of every song ahead of time, so a song's cover is ready the moment it starts (looking
    it up at the start took a few seconds). Pauses only after a real lookup; albums and songs already looked up are
    instant. Returns how many songs have a cover."""
    found = 0
    cache = read_json(os.path.join(data_dir, CACHE))
    for track in tracks:
        if not online(data_dir):
            break
        artist = (track.get('artist') or '').split(';')[0].strip()
        name = track.get('album') or track.get('title') or ''
        key = album_key(artist, name) if track.get('album') else 'song:' + album_key(artist, name)
        fresh = bool(artist and name) and key not in cache
        if find(data_dir, track, look, look_song, cache=cache):
            found += 1
        if fresh and gap:
            time.sleep(gap)
    return found


def spawn_fill():
    """Starts a hidden, low-priority run of fill_art and returns at once."""
    import subprocess
    import sys
    flags = (getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'DETACHED_PROCESS', 0)
             | getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    try:
        subprocess.Popen([sys.executable, os.path.abspath(__file__), '--library'], cwd=os.path.dirname(os.path.abspath(__file__)),
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=flags)
    except OSError:
        pass


def main(argv):
    """covers.py --library: web covers for every song without one (the home screen is rewritten to show them), then
    every song's Discord cover found ahead of time."""
    if argv[:1] != ['--library']:
        print(__doc__)
        return 2
    if not online():
        return 0
    import export
    import sync
    from store import Store
    data_dir = sync.data_dir()
    lock = os.path.join(data_dir, FILL_LOCK)
    try:
        if time.time() - os.path.getmtime(lock) < 6 * 3600:
            return 0  # another fill is running
    except OSError:
        pass
    write_text(lock, str(os.getpid()))
    try:
        store = Store(os.path.join(data_dir, 'taste.db'))
        try:
            found = fill_art(store, data_dir)
            covered = prefill(data_dir, store.tracks())
        finally:
            store.close()
        if found:
            export.export_all(data_dir)
        print(found, 'songs got a cover in Midnight;', covered, 'songs have a Discord cover')
    finally:
        os.remove(lock)
    return 0


def find(data_dir, track, look=lookup, look_song=itunes_song, now=None, cache=None):
    """The cover link for a song (the store row: id is the path): its album's cover on the web, else (no album in the
    tags) the release found by artist and title. None when there is none."""
    path = track['id']
    known = read_index(data_dir).get(os.path.normcase(path))
    if known:
        return known[1]
    link = web_cover(data_dir, track, look, look_song, now, cache=cache)
    if not link:
        return None
    with file_lock(os.path.join(data_dir, INDEX_LOCK), wait=10.0) as acquired:
        if not acquired:
            raise TimeoutError('covers index lock timed out')
        links = read_index(data_dir)
        links[os.path.normcase(path)] = (path, link)
        write_text(os.path.join(data_dir, INDEX), ''.join(f'{s}\t{u}\n' for s, u in links.values()))
    return link


if __name__ == '__main__':
    import sys
    sys.exit(main(sys.argv[1:]))
