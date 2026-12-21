"""Artist info and mood lookups: both engines get the same library and the same canned web answers, and must ask for
the same things and leave the same files. The answers are made up as the Python asks; Rust gets them afterwards,
so anything it asks that Python did not is seen. Nothing is sent out.

    python artists_compare.py [rounds]
"""
import json
import os
import random
import shutil
import sys
import tempfile
import urllib.parse
import urllib.request

import web_compare as base
from web_compare import CANNED, NOW, SEEN
from compare_common import call
import ai
import artistinfo
import feelings
import spoken
from store import Store

spoken._KAKASI = None           # the Rust side has no romaji (the converter is GPL)
artistinfo.public = lambda url: (url or '').startswith('https://') and not urllib.parse.urlsplit(url).hostname.startswith('private')

ARTISTS = ['Neon Lake', 'The Teapots', 'Katy Gray;Snoop Cat', 'AC, DC & Friends', 'Röyksopp', 'MISTY MAUVE',
           'Earth, Wind & Fire', 'Ana feat. Bo', '山下達郎', '강남 Style', 'APT. Band', '']
TITLES = ['Forget You', 'Night Drive (Remix)', 'Rain', 'Goodbye', 'Harbor [Demo]', '']
LONG = 'They are a band from a small town. ' * 8 + 'The singer wrote every song. ' * 9
ROUND = 0
DOWN = False


class Opener:
    def open(self, request, timeout=None):
        return base.fake_urlopen(request, timeout)


urllib.request.build_opener = lambda *handlers: Opener()


def many(rng, sentences):
    """Sentences of many lengths, so that the cuts fall in different places."""
    return ' '.join('They ' + 'really ' * rng.randint(0, 5) + 'play.' for _ in range(sentences))


def make(url, body):
    """A made-up answer for an address: the same address in the same round always gets the same one."""
    rng = random.Random(f'{ROUND} {url} {body}')
    roll = rng.random()
    # "5 failures in a row" stops at a point that depends on thread timing, so random errors are kept rare here
    # and breaker() checks that rule on its own
    if DOWN and 'musicbrainz.org' in url:
        return {'status': 403}
    if roll < .02:
        return {'status': rng.choice([400, 403])}
    if roll < .05:
        return {'status': 404}
    if roll < .06:
        return {'status': rng.choice([429, 500, 503])}
    parts = urllib.parse.urlsplit(url)
    q = dict(urllib.parse.parse_qsl(parts.query, keep_blank_values=True))
    name = lambda: rng.choice(['Neon Lake', 'The Teapots', 'Katy Gray', 'AC', 'Royksopp', 'Misty Mauve', 'Ana', 'Nobody'])  # noqa: E731
    text = lambda: rng.choice([LONG, many(rng, rng.randint(8, 20)), many(rng, rng.randint(60, 90)), 'X is a singer and songwriter.', 'A town in the north.', 'It may refer to: a band', '',  # noqa: E731
                               '== Life ==\nThe  group\n== Work ==\nformed early. ' * 3])
    out, kind = {}, 'application/json'
    if parts.hostname == 'musicbrainz.org' and parts.path.endswith('/artist'):
        asked = q['query'].split('"')[1]
        out = {'artists': [{'id': f'a{rng.randint(0, 5)}', 'name': rng.choice([asked, asked.upper(), name()]),
                            'score': rng.choice([100, 96, 80, 60])} for _ in range(rng.randint(0, 3))]}
    elif parts.hostname == 'musicbrainz.org' and parts.path.endswith('/recording'):
        asked = q['query'].split('"')[1]
        out = {'recordings': [{'title': rng.choice([asked, 'Else']), 'first-release-date': rng.choice(['1999-01-02', '1985', ''])}
                              for _ in range(rng.randint(0, 3))]}
    elif parts.hostname == 'musicbrainz.org':
        links = [{'type': t, 'ended': rng.random() < .2, 'url': {'resource': u}} for t, u in
                 (('official homepage', rng.choice(['http://site.test/a', 'https://private.test/', 'https://site.test/b'])),
                  ('wikidata', f'https://www.wikidata.org/wiki/Q{rng.randint(1, 9)}'),
                  ('discogs', f'https://www.discogs.com/artist/{rng.randint(1, 9)}-X')) if rng.random() < .7]
        out = {'type': rng.choice(['Person', 'Group', None]), 'area': rng.choice([{'name': 'France'}, None]),
               'begin-area': rng.choice([{'name': 'Paris'}, {'name': 'France'}, None]),
               'life-span': {'begin': rng.choice(['1993-04-01', '1970', None]), 'ended': rng.random() < .3},
               'relations': links}
    elif parts.hostname == 'www.wikidata.org':
        out = {'entities': {q['ids']: {'sitelinks': rng.choice([{}, {'enwiki': {'title': name()}}])}}}
    elif parts.hostname == 'en.wikipedia.org' and q.get('list') == 'search':
        about = q['srsearch'].split('"')[1] if q['srsearch'].startswith('"') else q['srsearch'].removesuffix(' music artist')
        out = {'query': {'search': [{'title': rng.choice([about, about + ' (band)', about + ' (song)', name()])}
                                    for _ in range(rng.randint(0, 3))]}}
    elif parts.hostname == 'en.wikipedia.org' and 'exlimit' in q:
        titles = q['titles'].split('|')
        moved = [{'from': t, 'to': t + ' (band)'} for t in titles if rng.random() < .2]
        renamed = {m['from']: m['to'] for m in moved}
        out = {'query': {'redirects': moved,
                         'pages': {str(i): {'title': renamed.get(t, t), 'extract': text()} for i, t in enumerate(titles)}}}
    elif parts.hostname == 'en.wikipedia.org':
        out = {'query': {'pages': {'1': {'title': q.get('titles'), 'extract': text()}}}}
    elif parts.hostname == 'site.test':
        meta = rng.choice(['<meta property="og:description" content="We are a band &amp; we have made records for a very long time indeed.">',
                           '<META NAME=Description CONTENT="short">', '<title>x</title>',
                           '<!-- <meta name="description" content="a hidden line that is long enough to count if it were read at all"> -->'])
        return {'status': 200, 'body': f'<html><head>{meta}</head></html>', 'content_type': rng.choice(['text/html', 'text/plain'])}
    elif parts.hostname == 'api.discogs.com':
        out = {'profile': rng.choice(['[a=Some Name] is a [b]producer[/b] from [l=Lyon].', '', LONG])}
    elif parts.hostname == 'api.anthropic.com':
        out = {'stop_reason': 'refusal' if rng.random() < .03 else 'end_turn', 'content': [
            {'type': 'thinking', 'thinking': ''},
            {'type': 'text', 'text': rng.choice(['heartbreak', ' Love.', 'neutral', 'unknown', 'maybe love', ''])}]}
    return {'status': 200, 'body': json.dumps(out), 'content_type': kind}


def fake_urlopen(request, timeout=None):
    url, body = request.full_url, (request.data or b'').decode()
    CANNED.setdefault(url, make(url, ''))
    try:
        return plain_urlopen(request, timeout)
    finally:
        if body:
            SEEN[-1] += ' ' + body


plain_urlopen, base.fake_urlopen = base.fake_urlopen, fake_urlopen
urllib.request.urlopen = fake_urlopen


def asked(requests):
    """Sorted, since Python reads two introductions at once; POST bodies compared as data, not as text."""
    out = []
    for r in requests:
        parts = r.split(' ', 2)
        out.append(' '.join(parts[:2]) + (' ' + json.dumps(json.loads(parts[2]), sort_keys=True) if len(parts) > 2 else ''))
    return sorted(out)


def make_library(rng, folder):
    os.makedirs(os.path.join(folder, 'songs'))
    store = Store(os.path.join(folder, 'taste.db'))
    for i in range(rng.randint(1, 30)):
        path = os.path.join(folder, 'songs', f'{i}.mp3')
        store.upsert_track(path, artist=rng.choice(ARTISTS), title=rng.choice(TITLES),
                           genre=rng.choice(['Pop', 'Jazz', None]), duration=200.0)
        if rng.random() < .4:
            store.record_play(path, 100, 200, at=rng.randint(1, 1000))
    store.close()


def compare(one, two, label, python, rust):
    SEEN.clear()
    CANNED.clear()
    store = Store(os.path.join(one, 'taste.db'))
    try:
        python(store)
    finally:
        store.close()
    answer = call(dict(rust, data_dir=two, canned=CANNED))
    assert 'error' not in answer, (label, answer)
    a, b = asked(SEEN), asked(answer['asked'])
    if a != b:
        sys.exit(f'{label}: requests differ\n python only {sorted(set(a) - set(b))[:4]}\n rust only   {sorted(set(b) - set(a))[:4]}'
                 f'\n counts {len(a)}/{len(b)}')
    for name in ('artists.json', 'artists.tsv', 'feelings.json'):
        files = []
        for folder in (one, two):
            path = os.path.join(folder, name)
            content = open(path, encoding='utf-8').read() if os.path.exists(path) else None
            if content is not None:
                content = content.replace(json.dumps(folder)[1:-1].lower(), '<here>').replace(folder.lower(), '<here>')
                content = json.loads(content) if name.endswith('json') else content
            files.append(content)
        if files[0] != files[1]:
            x, y = files
            if isinstance(x, dict):
                keys = [k for k in set(x) | set(y or {}) if x.get(k) != (y or {}).get(k)][:3]
                sys.exit(f'{label}: {name} differs\n' + '\n'.join(f' {k!r}: {x.get(k)}\n   rust: {(y or {}).get(k)}' for k in keys))
            sys.exit(f'{label}: {name} differs\n python {x!r}\n rust   {y!r}')
    return len(a)


def breaker():
    """A service that is down: both stop after the same five tries."""
    global DOWN
    DOWN = True
    work = tempfile.mkdtemp()
    one, two = os.path.join(work, 'one'), os.path.join(work, 'two')
    os.makedirs(one)
    store = Store(os.path.join(one, 'taste.db'))
    for i in range(12):
        store.upsert_track(os.path.join(one, f'{i}.mp3'), artist=f'Band {i}', title='Rain')
    store.close()
    shutil.copytree(one, two)
    n = compare(one, two, 'breaker', lambda s: artistinfo.fill(one, s.tracks(), now=NOW), {'call': 'artists', 'now': NOW})
    assert n == 6, n     # one request for the introductions, then five artists
    DOWN = False
    shutil.rmtree(work)


def main(rounds):
    global ROUND
    total = 0
    client = ai.Client('anthropic', 'test-key', feelings.MODEL)
    breaker()
    for ROUND in range(rounds):
        work = tempfile.mkdtemp()
        one, two = os.path.join(work, 'one'), os.path.join(work, 'two')
        make_library(random.Random(ROUND), one)
        shutil.copytree(one, two)
        import sqlite3
        db = sqlite3.connect(os.path.join(two, 'taste.db'))
        db.execute('update tracks set id = replace(id, ?, ?)', (one, two))
        db.execute('update plays set track_id = replace(track_id, ?, ?)', (one, two))
        db.commit()
        db.close()

        def artists(store):
            recent = {p['track_id']: p['at'] for p in sorted(store.plays(), key=lambda p: p['at'])}
            artistinfo.fill(one, store.tracks(), now=NOW, recent=recent)

        for again in range(2):
            total += compare(one, two, f'round {ROUND} artists {again}', artists, {'call': 'artists', 'now': NOW})
        total += compare(one, two, f'round {ROUND} feelings', lambda s: feelings.fill(one, s.tracks(), client),
                         {'call': 'feelings', 'api_key': 'test-key', 'provider': 'anthropic'})
        shutil.rmtree(work)
    print(f'OK: {rounds} made-up libraries, {total} requests the same')


if __name__ == '__main__':
    main(int(sys.argv[1]) if len(sys.argv) > 1 else 100)
