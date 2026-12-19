"""Facts about artists and songs from outside the library, learned once and kept in music_facts.json.

Sources (only the artist and song names are sent, as the user agreed):
- MusicBrainz: the song's first release year (not a reissue's), the artist's type, home area and start year;
- English Wikipedia: the artist's article, from which the local model picks fun facts. A fun fact is kept only when it
  quotes a sentence that is really in the text and its numbers and names appear in that sentence, so the DJ never says
  something the source does not.
The local model runs on the processor (not the graphics card, which the voice needs)."""
import http.client
import json
import os
import re
import time
import urllib.error
import urllib.parse
import urllib.request

import ai
from datafile import online, read_json, write_json

FILE = 'music_facts.json'
LOCK = 'music_facts.lock'
USER_AGENT = 'MidnightDJ/0.1 (local music player)'
MB = 'https://musicbrainz.org/ws/2/'
MB_GAP = 1.5                      # MusicBrainz allows about one request a second
RETRY_DAYS = 30                   # a failed or empty lookup is tried again after this long
SOURCE_CHARS = 6000
MAKES_MUSIC = re.compile(r'\b(band|singer|musician|rapper|songwriter|producer|composer|duo|DJ|group|orchestra)\b', re.I)
FUNNY_WORDS = {'I', 'I\'m', 'I\'ve', 'Fun', 'Yes', 'This', 'That', 'The', 'A', 'An', 'And', 'But', 'So', 'Here', 'He',
               'She', 'They', 'It', 'Back', 'Before', 'After', 'Once', 'Okay', 'Funny', 'Little', 'True', 'Story', 'In'}


def key(text):
    text = (text or '').replace('’', "'").replace('‘', "'").replace('`', "'")
    return re.sub(r'\s+', ' ', text.strip().lower())


class FetchError(Exception):
    pass


def _get(url, timeout=20):
    """GET with a polite pause and a retry when the service is busy. Returns None on 404, raises FetchError on failure."""
    last_error = None
    asked = 0   # how long the service said to wait
    for wait in (0, 4, 10):
        if wait:
            time.sleep(max(wait, asked))
        try:
            request = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
            with urllib.request.urlopen(request, timeout=timeout) as response:
                raw = response.read(400_000)
            return json.loads(raw)
        except urllib.error.HTTPError as error:
            error.close()
            if error.code == 404:
                return None
            if error.code not in (429, 503):
                raise FetchError(f'HTTP {error.code}') from error
            last_error = error
            after = (error.headers or {}).get('Retry-After') or ''
            asked = min(int(after), 60) if after.isdigit() else 0
        except (OSError, ValueError, http.client.HTTPException) as error:
            raise FetchError(error) from error
    raise FetchError(last_error) from last_error


def _mb(path, **query):
    time.sleep(MB_GAP)
    return _get(MB + path + '?' + urllib.parse.urlencode(dict(query, fmt='json')))


def _quote(text):
    return text.replace('\\', ' ').replace('"', ' ')


def lookup_artist(name, get=_mb, titles=()):
    """MusicBrainz facts about an artist (matched by name or alias), or {} when not found. When several artists share
    the name, the one that recorded one of these titles is taken, and none when that can't be told."""
    found = (get('artist', query=f'artist:"{_quote(name)}" OR alias:"{_quote(name)}"', limit=5) or {}).get('artists')
    same = [a for a in found or () if key(a.get('name')) == key(name) and (a.get('score') or 0) >= 70]
    if titles and len(same) > 1:
        best = next((a for a in same for title in titles[:2] if lookup_year(a['id'], title, get)), None)
    else:
        best = found[0] if found and (found[0].get('score') or 0) >= 95 else None
    if not best:
        return {}
    data = get('artist/' + best['id'], inc='url-rels') or {}
    links = {}
    for link in data.get('relations') or ():
        if not link.get('ended'):
            links.setdefault(link.get('type'), (link.get('url') or {}).get('resource'))
    span = data.get('life-span') or {}
    return {k: v for k, v in {
        'mbid': best['id'], 'type': data.get('type'), 'area': (data.get('area') or {}).get('name'),
        'begin_area': (data.get('begin-area') or {}).get('name'), 'begin': (span.get('begin') or '')[:4],
        'ended': bool(span.get('ended')), 'homepage': links.get('official homepage'),
        'wikidata': links.get('wikidata'), 'discogs': links.get('discogs'),
    }.items() if v}


def lookup_year(mbid, title, get=_mb):
    """The first release year of a song by this artist, or None."""
    found = (get('recording', query=f'recording:"{_quote(title)}" AND arid:{mbid}', limit=25) or {}).get('recordings')
    wanted = key(re.sub(r'\s*[(\[].*?[)\]]', '', title))
    years = [r['first-release-date'][:4] for r in found or ()
             if r.get('first-release-date') and key(re.sub(r'\s*[(\[].*?[)\]]', '', r.get('title', ''))) == wanted]
    return min(years) if years else None


def sources(name, get=_get):
    """The artist's English Wikipedia article as a list of one text, or []. Only an article named exactly like the artist
    ("Toto (band)" counts) and about someone who makes music is used."""
    url = 'https://en.wikipedia.org/w/api.php?'
    query = urllib.parse.urlencode({'action': 'query', 'list': 'search', 'srlimit': 5, 'format': 'json',
                                    'srsearch': f'{_quote(name)} music artist'})
    hits = ((get(url + query) or {}).get('query') or {}).get('search') or []
    for title in [h['title'] for h in hits if key(re.sub(r'\s*\(.*?\)', '', h.get('title') or '')) == key(name)]:
        query = urllib.parse.urlencode({'action': 'query', 'prop': 'extracts', 'explaintext': 1, 'format': 'json',
                                        'redirects': 1, 'titles': title})
        pages = ((get(url + query) or {}).get('query') or {}).get('pages') or {}
        article = next((p.get('extract') for p in pages.values() if p.get('extract')), '')
        if MAKES_MUSIC.search(article[:400]):
            return [_norm(re.sub(r'\n=+ .*? =+\n', '\n', article))[:SOURCE_CHARS]]   # without section headings
    return []


PROMPT = ('You write short, fun radio-DJ lines from a text about the music artist {artist}. Pick up to 3 surprising '
          'facts stated in the text: how they started, records or sales, awards, famous collaborations, firsts, odd '
          'stories, famous songs. Skip: tour dates, concerts, tickets, news, anything upcoming or in the future, what '
          'genre or style they play, and where they are from. For each fact, reply with the exact sentence from the '
          'text that states it ("quote", copied word for word) and one spoken English DJ line about it ("line", at '
          'most 14 words, no question marks, no exclamation marks, warm and a little playful, naming the specific '
          'detail, never adding anything the quote does not say). Reply with only JSON: '
          '{{"facts": [{{"quote": "...", "line": "..."}}]}}. If nothing qualifies, reply {{"facts": []}}.\n\n'
          'TEXT:\n{text}')
NEWS_WORDS = ('tour', 'concert', 'ticket', 'upcoming', 'announce', 'presale', 'festival', 'will ', 'next year',
              'this year', 'coming soon', 'pre-order', 'preorder')


FACT_THREADS = 4


def ask_local(prompt):
    """The local model on the processor (num_gpu 0), or None when it is not available. Ollama runs at normal priority,
    so it gets only a few threads and the player stays responsive while facts are learned."""
    body = {'model': ai.local_model_name(), 'stream': False, 'keep_alive': '1m', 'format': 'json',
            'options': {'num_gpu': 0, 'num_thread': FACT_THREADS, 'num_ctx': 4096, 'num_predict': 400, 'temperature': 0.3},
            'messages': [{'role': 'user', 'content': prompt}]}
    try:
        request = urllib.request.Request(ai.OLLAMA_URL + '/api/chat', json.dumps(body).encode(),
                                         {'content-type': 'application/json'})
        with urllib.request.urlopen(request, timeout=600) as response:
            return json.loads(response.read())['message']['content']
    except (OSError, ValueError, KeyError):
        return None


def _norm(text):
    return re.sub(r'\s+', ' ', text).strip()


def grounded(line, quote, source, artist_names):
    """True when the quote really is in the source and every number and name in the line is in the quote."""
    import djlines
    quote = _norm(quote)
    if len(quote) < 12 or quote not in _norm(source) or not djlines.usable(line) or '!' in line:
        return False
    if any(word in (line + ' ' + quote).lower() for word in NEWS_WORDS):
        return False                                     # news and dates go stale and are not fun facts
    allowed = quote.lower() + ' ' + ' '.join(n.lower() for n in artist_names)
    numbers = re.findall(r'\d+', line)
    if any(n not in quote for n in numbers) or any(len(n) == 4 and int(n) > time.localtime().tm_year for n in numbers):
        return False
    # Capitalized words count as names, except at the start of a sentence (or after a dash)
    names = [m.group(0) for m in re.finditer(r"\b[A-Z][\w'’-]+", line)
             if m.group(0) not in FUNNY_WORDS and not re.search(r'(^|[.:—–-])\s*$', line[:m.start()])]
    if any(w.lower().strip("'’s") not in allowed for w in names):
        return False
    specific = numbers or [w for w in names if not any(w.lower().strip("'’s") in n.lower() for n in artist_names)]
    return bool(specific)                                # a fact names something: a number, a song, a person, a place


def fun_facts(name, texts, ask=ask_local, names=()):
    """Checked DJ lines from the source texts (see grounded)."""
    out = []
    for text in texts:
        reply = ask(PROMPT.format(artist=name, text=text))
        try:
            facts = json.loads(reply or '{}').get('facts') or []
        except (ValueError, AttributeError):
            continue
        for fact in facts:
            if not isinstance(fact, dict):
                continue
            line = _norm(str(fact.get('line') or '')).rstrip()
            line = line if line.endswith('.') else line + '.'
            if grounded(line, str(fact.get('quote') or ''), text, (name,) + tuple(names)) and line not in out:
                out.append(line)
    return out[:4]


def load(data_dir):
    data = read_json(os.path.join(data_dir, FILE))
    return {'artists': data.get('artists') or {}, 'songs': data.get('songs') or {}}


def _fresh(entry, now):
    return entry is not None and now - entry.get('checked', 0) < RETRY_DAYS * 86400


def learn(data_dir, songs, now=None, mb=_mb, web=_get, ask=ask_local, budget_seconds=300):
    """Looks up the artists and songs not known yet (at most budget_seconds) and saves what was found.
    songs: track dicts with 'title' and 'artist'. Returns how many new entries were saved."""
    import spoken
    now = time.time() if now is None else now
    started, saved = time.time(), 0
    data = load(data_dir)
    for song in songs:
        if time.time() - started > budget_seconds or not online(data_dir):
            break
        name = (spoken.artists(song.get('artist')) or [''])[0]
        if not name or not song.get('title'):
            continue
        a_key, s_key = key(name), key(name) + '|' + key(song['title'])
        artist = data['artists'].get(a_key)
        wrote = False
        if not _fresh(artist, now):
            try:
                found = lookup_artist(name, mb)
            except FetchError:
                pass
            else:
                checked = now
                if found:
                    try:
                        found['fun'] = fun_facts(spoken.artist(name), sources(name, web), ask)
                    except FetchError:   # keep the rest, and ask for these again next time
                        found['fun'], checked = (artist or {}).get('fun') or [], now - RETRY_DAYS * 86400
                found['checked'] = checked
                data['artists'][a_key] = found
                artist = found
                saved += 1
                wrote = True
        if (artist or {}).get('mbid') and not _fresh(data['songs'].get(s_key), now):
            try:
                year = lookup_year(artist['mbid'], song['title'], mb)
            except FetchError:
                pass
            else:
                data['songs'][s_key] = {'year': year, 'checked': now} if year else {'checked': now}
                saved += 1
                wrote = True
        if wrote:
            write_json(os.path.join(data_dir, FILE), data)
    return saved


def known(data_dir, song, data=None):
    """What is known about a song and its artist: {'year', 'type', 'area', 'begin_area', 'begin', 'ended', 'fun'}."""
    import spoken
    data = data or load(data_dir)
    name = (spoken.artists(song.get('artist')) or [''])[0]
    artist = data['artists'].get(key(name)) or {}
    facts = {k: artist[k] for k in ('type', 'area', 'begin_area', 'begin', 'ended', 'fun') if artist.get(k)}
    year = (data['songs'].get(key(name) + '|' + key(song.get('title') or '')) or {}).get('year')
    if year:
        facts['year'] = year
    return facts
