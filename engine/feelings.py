"""What a song is about (heartbreak, love or neither) for songs whose lyrics cannot tell: none found yet, or written in
a language the lyric cues are not. Looks the song up on Wikipedia (only its title and artist are sent) and asks Claude Haiku
(Anthropic's API, only when ANTHROPIC_API_KEY is set and MIDNIGHT_AI_PROVIDER is anthropic) to decide from the title, artist and that article. Lyrics are never sent.

Answers go to feelings.json ({song path: 'heartbreak' | 'love' | 'neutral' | 'unknown'}); each song is looked up once.
Run with --library (started hidden by sync.py)."""
import json
import os
import re
import subprocess
import sys
import time
import urllib.parse

import ai
import musicfacts
import taste
from datafile import online, read_json, read_json_kept, write_json

FILE = 'feelings.json'
BATCH = 150            # songs per run: a big library fills in over a few syncs
WIKI_GAP = 1.0         # seconds between Wikipedia requests
ARTICLE_CHARS = 1500
MODEL, EFFORT = 'claude-haiku-5-5', 'medium'   # the user's choice: Claude Haiku at medium effort
LOCK_STALE = 3600   # a lock older than this was left by a lookup that died
ANSWERS = ('heartbreak', 'love', 'neutral', 'unknown')
SYSTEM = ("You sort songs for a music player's mood mixes. Answer with exactly one word: heartbreak (the song is about "
          "a breakup, losing someone, loneliness or longing for a lost love), love (it is about being in love or "
          "wanting someone), neutral (it is about something else, such as dancing, a place, a party or life), or unknown "
          "(you are not sure). Use the article given; if there is none, answer from what you know of the "
          "song only when you are sure, otherwise unknown.")


def read(data_dir):
    data = read_json(os.path.join(data_dir, FILE))
    return data if isinstance(data, dict) else {}


def wiki_article(title, artist, get=musicfacts._get):
    """The opening of the song's English Wikipedia article, or ''. Only an article whose name holds the song's title
    counts (a search can return the artist's or another song's page)."""
    clean = re.sub(r'\s*[(\[].*?[)\]]', '', title or '').strip()
    if not clean:
        return ''
    query = urllib.parse.urlencode({'action': 'query', 'list': 'search', 'srlimit': 3, 'format': 'json',
                                    'srsearch': f'"{clean}" {artist or ""} song'.strip()})
    hits = ((get('https://en.wikipedia.org/w/api.php?' + query) or {}).get('query') or {}).get('search') or []
    wanted = musicfacts.key(clean)
    page = next((h['title'] for h in hits if wanted and wanted in musicfacts.key(h.get('title'))), None)
    if not page:
        return ''
    time.sleep(WIKI_GAP)
    query = urllib.parse.urlencode({'action': 'query', 'prop': 'extracts', 'explaintext': 1, 'exintro': 1,
                                    'redirects': 1, 'format': 'json', 'titles': page})
    pages = ((get('https://en.wikipedia.org/w/api.php?' + query) or {}).get('query') or {}).get('pages') or {}
    text = next((p.get('extract') for p in pages.values() if p.get('extract')), '')
    return re.sub(r'\s+', ' ', text).strip()[:ARTICLE_CHARS]


def ask(client, track, article):
    """Claude's answer, one of ANSWERS ('unknown' when its reply is anything else)."""
    parts = [f"Song: {track.get('title') or ''}", f"Artist: {track.get('artist') or ''}"]
    if article:
        parts.append('Wikipedia: ' + article)
    try:
        reply = client.complete(SYSTEM, '\n'.join(parts), max_tokens=1024, effort=EFFORT)
    except ai.AiError:
        return None
    found = re.search(r'[a-z]+', reply.lower())
    return found.group(0) if found and found.group(0) in ANSWERS else 'unknown'


def needs_lookup(track):
    """A song with words whose lyrics could not tell (instrumentals have nothing to be sad or in love with)."""
    return not track.get('feeling') and not taste.genre_matches(track.get('genre'), {'genres': taste.INSTRUMENTAL_GENRES})


def fill(data_dir, tracks, client, wiki=wiki_article, limit=BATCH):
    """Looks up up to limit songs not looked up before. Returns how many were answered."""
    known = read_json_kept(os.path.join(data_dir, FILE))
    taste.attach_feelings(tracks, data_dir, known={})   # lyrics alone first: no lookup when they already tell
    done = failed = 0
    for track in tracks:
        key = os.path.normcase(track['id'])
        if done >= limit or key in known or not needs_lookup(track):
            continue
        if not online(data_dir):
            break
        try:
            article = wiki(track.get('title'), track.get('artist'))
        except musicfacts.FetchError:
            failed += 1
            if failed == 5:
                break   # Wikipedia is down: try the rest another time
            continue
        answer = ask(client, track, article)
        if answer is None:
            break   # Claude stopped answering (no network, out of credit): try the rest another time
        known[key] = answer
        done += 1
        if done % 10 == 0:
            write_json(os.path.join(data_dir, FILE), known)
        time.sleep(WIKI_GAP)
    write_json(os.path.join(data_dir, FILE), known)
    return done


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
    import export
    import sync
    from store import Store
    key = os.environ.get('ANTHROPIC_API_KEY')
    # A key kept on the PC for other programs is not a yes: this asks for MIDNIGHT_AI_PROVIDER=anthropic as well
    if not key or ai.chosen_provider() != 'anthropic' or not online():
        return 0   # songs keep their lyric and genre moods
    client = ai.Client('anthropic', key, MODEL)
    folder = sync.data_dir()
    lock = os.path.join(folder, 'feelings.lock')
    try:
        if time.time() - os.path.getmtime(lock) < LOCK_STALE:
            return 0   # another lookup is running (sync starts one each time)
    except OSError:
        pass
    with open(lock, 'w') as f:
        f.write(str(os.getpid()))
    store = Store(os.path.join(folder, 'taste.db'))
    try:
        done = fill(folder, store.tracks(), client)
    finally:
        store.close()
        try:
            os.unlink(lock)
        except OSError:
            pass
    if done:
        export.export_all(folder)   # the mood mixes with the new answers
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
