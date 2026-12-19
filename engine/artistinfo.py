"""The "About the artist" text: a few facts from MusicBrainz, and an introduction from English Wikipedia, else the
artist's own website, else Discogs.

Only the artist's name (and the links MusicBrainz has for them) is used, and only with Online lookups on. Kept in artists.json; the screen reads artists.tsv
("artist tag<TAB>facts line<TAB>intro")."""
import html.parser
import ipaddress
import os
import re
import socket
import subprocess
import sys
import time
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor

import musicfacts
import spoken
from datafile import online, read_json_kept, write_json, write_text

FILE = 'artists.json'
TABLE = 'artists.tsv'
LOCK = 'artists.lock'
LOCK_STALE = 15 * 60
BIO_CHARS = 420
BUDGET = 1800
TEXT_THREADS = 2   # introductions read at once; more gets refused by Wikipedia
BATCH = 20         # articles Wikipedia gives in one request
# stricter than musicfacts.MAKES_MUSIC: a title asked for directly may be about anything called that
MUSICIAN = re.compile(r'\b(band|singer|musician|rapper|songwriter|record producer|composer|duo|DJ)\b', re.I)


def intro(text, limit=BIO_CHARS):
    """The first sentences of an article, up to limit characters."""
    text = ' '.join((text or '').split())
    if len(text) <= limit:
        return text
    cut = text[:limit]
    end = cut.rfind('. ')
    return cut[:end + 1] if end > 80 else cut.rsplit(' ', 1)[0] + '…'


def wikipedia(info, name, get):
    """The article MusicBrainz links to through Wikidata (right even for a name in another script), else one found by
    name."""
    item = re.search(r'/(Q\d+)$', info.get('wikidata') or '')
    if item:
        query = urllib.parse.urlencode({'action': 'wbgetentities', 'ids': item[1], 'props': 'sitelinks',
                                        'sitefilter': 'enwiki', 'format': 'json'})
        entity = ((get('https://www.wikidata.org/w/api.php?' + query) or {}).get('entities') or {}).get(item[1]) or {}
        title = ((entity.get('sitelinks') or {}).get('enwiki') or {}).get('title')
        if title:
            query = urllib.parse.urlencode({'action': 'query', 'prop': 'extracts', 'exintro': 1, 'explaintext': 1,
                                            'format': 'json', 'titles': title})
            pages = ((get('https://en.wikipedia.org/w/api.php?' + query) or {}).get('query') or {}).get('pages') or {}
            text = next((p.get('extract') for p in pages.values() if p.get('extract')), '')
            if text:
                return text
    return next(iter(musicfacts.sources(name, get)), '')


def intros(names, get):
    """{name: first part of the article with exactly that title} for up to BATCH names, in one request. Only articles
    about someone who makes music."""
    names = [n for n in names if '|' not in n]
    query = urllib.parse.urlencode({'action': 'query', 'prop': 'extracts', 'exintro': 1, 'explaintext': 1,
                                    'exlimit': BATCH, 'redirects': 1, 'format': 'json', 'titles': '|'.join(names)})
    answer = (get('https://en.wikipedia.org/w/api.php?' + query) or {}).get('query') or {}
    moved = {m['from']: m['to'] for kind in ('normalized', 'redirects') for m in answer.get(kind) or ()}
    pages = {p.get('title'): p.get('extract') or '' for p in (answer.get('pages') or {}).values()}
    found = {}
    for name in names:
        title = moved.get(name, name)
        text = pages.get(moved.get(title, title)) or ''
        if MUSICIAN.search(text[:200]) and 'may refer to' not in text[:200]:
            found[name] = text
    return found


def public(url):
    """True for a web address on the public internet. Anyone can edit the links in MusicBrainz, so one must never
    reach this PC or the home network."""
    parts = urllib.parse.urlsplit(url or '')
    if parts.scheme != 'https' or not parts.hostname:
        return False
    try:
        found = socket.getaddrinfo(parts.hostname, None)
    except (OSError, UnicodeError):
        return False
    # shortcut: the name is resolved again when fetched; pin the address if this ever reads more than a description
    return all(ipaddress.ip_address(a[4][0].split('%')[0]).is_global for a in found)


class _PublicRedirects(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return super().redirect_request(req, fp, code, msg, headers, newurl) if public(newurl) else None


class _Description(html.parser.HTMLParser):
    found = ''

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == 'meta' and (attrs.get('property') or attrs.get('name') or '').lower() in ('og:description', 'description'):
            if len(attrs.get('content') or '') > len(self.found):
                self.found = attrs['content']


def description(page):
    """A page's own description of itself, or '' when it is too short to say anything."""
    parser = _Description()
    parser.feed(page)
    text = ' '.join(parser.found.split())
    return text if len(text) >= 60 else ''


def secure(url):
    """The same address over HTTPS: MusicBrainz still lists many sites as http."""
    return re.sub(r'^http://', 'https://', url or '', flags=re.I)


def read_page(response, seconds=15, limit=300_000):
    """Up to limit bytes, giving up after seconds in all: the socket's own timeout restarts with every byte."""
    raw, end = b'', time.monotonic() + seconds
    while len(raw) < limit and time.monotonic() < end:
        chunk = response.read1(16384)
        if not chunk:
            break
        raw += chunk
    return raw


def website(url):
    """The artist's website's description, or ''. A dead or odd site is just no answer."""
    url = secure(url)
    if not public(url):
        return ''
    try:
        request = urllib.request.Request(url, headers={'User-Agent': musicfacts.USER_AGENT})
        with urllib.request.build_opener(_PublicRedirects).open(request, timeout=15) as response:
            if 'html' not in (response.headers.get('content-type') or ''):
                return ''
            raw = read_page(response)
            return description(raw.decode(response.headers.get_content_charset() or 'utf-8', 'replace'))
    except Exception:  # anything a stranger's server can throw
        return ''


def discogs(url, get):
    item = re.search(r'discogs\.com/artist/(\d+)', url or '')
    if not item:
        return ''
    text = (get('https://api.discogs.com/artists/' + item[1]) or {}).get('profile') or ''
    text = re.sub(r'\[[alrm]=([^\]]*)\]', r'\1', text)   # [a=Name]
    text = re.sub(r'\[/?[^\]]*\]', '', text)              # the rest of their markup
    return ' '.join(text.split())


def about(info, name, get=musicfacts._get, site=website):
    """(introduction, where it is from)."""
    for source, read in (('Wikipedia', lambda: wikipedia(info, name, get)),
                         ("the artist's website", lambda: site(info.get('homepage'))),
                         ('Discogs', lambda: discogs(info.get('discogs'), get))):
        text = intro(read())
        if text:
            return text, source
    return '', ''


def facts_line(info):
    """'Group • Paris, France • 1993 to split' from what MusicBrainz knows."""
    kind, begin = info.get('type'), info.get('begin')
    place = ', '.join(dict.fromkeys(p for p in (info.get('begin_area'), info.get('area')) if p))
    when = ''
    if begin:
        when = ('Born ' if kind == 'Person' else 'Formed ') + begin
    # 'Person' or 'Group' on its own tells nothing
    return ' • '.join(p for p in (kind, place, when) if p) if place or when else ''


def _name(track):
    return (spoken.artists(track.get('artist')) or [''])[0]


def table(tracks, data):
    rows = {}
    for track in tracks:
        tag = track.get('artist') or ''
        info = data.get(musicfacts.key(_name(track))) or {}
        line, bio = facts_line(info), info.get('bio') or ''
        if (line or bio) and not set('\t\r\n') & set(tag):
            rows[tag] = f"{tag}\t{' '.join(line.split())}\t{bio}\t{info.get('source') or ''}\n"
    return ''.join(rows.values())


def fill(data_dir, tracks, mb=musicfacts._mb, web=musicfacts._get, site=website, now=None, budget_seconds=BUDGET,
         recent=None):
    """Looks up the artists not known yet: the ones played last first (recent: track id -> time), then the ones with
    most songs. Returns how many were saved."""
    now = time.time() if now is None else now
    started = time.time()
    data = read_json_kept(os.path.join(data_dir, FILE))
    names, count, last = {}, {}, {}
    for track in tracks:
        name = _name(track)
        if name:
            key = musicfacts.key(name)
            names.setdefault(key, name)
            count[key] = count.get(key, 0) + 1
            last[key] = max(last.get(key, 0), (recent or {}).get(track.get('id'), 0))
    write_text(os.path.join(data_dir, TABLE), table(tracks, data))
    saved, failed, waiting = 0, 0, []

    def keep(wait):
        nonlocal saved, failed
        for item in [w for w in waiting if wait or w[2].done()]:
            waiting.remove(item)
            key, info, future = item
            try:
                if future is not None:
                    info['bio'], info['source'] = future.result()
            except musicfacts.FetchError:
                failed += 1
                continue
            failed = 0   # only failures in a row mean a service is down
            if not info.get('bio') and (data.get(key) or {}).get('bio'):   # keep what the quick pass found
                info['bio'], info['source'] = data[key]['bio'], data[key]['source']
            data[key] = dict(info, checked=now)
            saved += 1
            write_json(os.path.join(data_dir, FILE), data)
            write_text(os.path.join(data_dir, TABLE), table(tracks, data))
            with open(os.path.join(data_dir, LOCK), 'w') as f:
                f.write(str(os.getpid()))   # still alive

    order = sorted(names, key=lambda k: (-last[k], -count[k]))

    # First the Wikipedia intros by name, twenty to a request, so there is something to read at once. The facts, and
    # the article MusicBrainz links to, follow below at the pace MusicBrainz allows.
    new = [k for k in order if k not in data]
    for i in range(0, len(new), BATCH):
        if time.time() - started > budget_seconds or not online(data_dir):
            break
        group = new[i:i + BATCH]
        try:
            texts = intros([spoken.artist(names[k]) for k in group], web)
        except musicfacts.FetchError:
            break
        for key in group:
            text = intro(texts.get(spoken.artist(names[key])))
            if text:
                data[key] = {'bio': text, 'source': 'Wikipedia', 'quick': True, 'checked': now}
        write_json(os.path.join(data_dir, FILE), data)
        write_text(os.path.join(data_dir, TABLE), table(tracks, data))

    with ThreadPoolExecutor(TEXT_THREADS) as pool:
        for key in order:
            entry = data.get(key)
            # a found artist is kept; one with nothing is asked again after a while
            if entry is not None and not entry.get('quick') and (entry.get('bio') or musicfacts._fresh(entry, now)):
                continue
            keep(False)
            if time.time() - started > budget_seconds or not online(data_dir) or failed >= 5:
                break
            titles = [t['title'] for t in tracks if t.get('title') and musicfacts.key(_name(t)) == key]
            try:
                info = musicfacts.lookup_artist(names[key], mb, titles)
            except musicfacts.FetchError:
                failed += 1
                continue
            waiting.append((key, info, pool.submit(about, info, spoken.artist(names[key]), web, site)))
        while waiting:
            waiting[0][2].exception()   # wait for the oldest, then save all that are done
            keep(False)
    return saved


def spawn_fill():
    """Starts a hidden, low-priority lookup and returns at once."""
    flags = (getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'DETACHED_PROCESS', 0)
             | getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    try:
        subprocess.Popen([sys.executable, os.path.abspath(__file__), '--library'], cwd=os.path.dirname(os.path.abspath(__file__)),
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=flags)
    except OSError:
        pass


def main(argv):
    if '--library' not in argv:
        print(__doc__)
        return 2
    import sync
    from store import Store
    if not online():
        return 0
    folder = sync.data_dir()
    lock = os.path.join(folder, LOCK)
    try:
        if time.time() - os.path.getmtime(lock) < LOCK_STALE:
            return 0   # another lookup is running (sync starts one each time)
    except OSError:
        pass
    with open(lock, 'w') as f:
        f.write(str(os.getpid()))
    store = Store(os.path.join(folder, 'taste.db'))
    try:
        fill(folder, store.tracks(), recent={p['track_id']: p['at'] for p in sorted(store.plays(), key=lambda p: p['at'])})
    finally:
        store.close()
        try:
            os.unlink(lock)
        except OSError:
            pass
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
