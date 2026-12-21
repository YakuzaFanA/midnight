"""Lyrics and covers: both engines get the same library and the same canned web answers, and must ask for the same
addresses and leave the same files behind. Nothing is sent out.

    python web_compare.py [rounds]
"""
import email.message
import io
import json
import os
import pathlib
import random
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

from compare_common import call, engine  # noqa: F401
import bpm
import covers
import lyrics
from store import Store

SEEN = []
CANNED = {}
NOW = time.time()


class Reply(io.BytesIO):
    def __init__(self, answer, url):
        super().__init__(answer.get('body', '').encode('utf-8'))
        self.status, self.url = answer['status'], url
        self.headers = email.message.Message()
        self.headers['content-type'] = answer.get('content_type', '')


def fake_urlopen(request, timeout=None):
    url = request.full_url
    SEEN.append(f'{request.get_method()} {url}')
    answer = CANNED.get(url, {'status': 404})
    if answer['status'] == 0:
        raise urllib.error.URLError('no answer')
    if answer['status'] >= 300:
        raise urllib.error.HTTPError(url, answer['status'], 'x', email.message.Message(), io.BytesIO(b''))
    return Reply(answer, url)


urllib.request.urlopen = fake_urlopen
time.sleep = lambda seconds: None
time.time = lambda: NOW


def ffmpeg(*args):
    subprocess.run([bpm.find_ffmpeg(), '-v', 'error', '-y', *args], check=True)


ARTISTS = ['Neon Lake', 'Katy Gray;Snoop Cat', 'AC & Friends', "Guns N' Teapots", '山下 テスト', 'Röyksopp Jr', '']
TITLES = ['Forget You', 'Night Drive (Remix)', 'Blue - 2012 Remastered', 'FIRST LUCK -初めての幸運-', 'Megalovania', 'Rain & Sun', '']
ALBUMS = ['Harbor', 'Harbor (Deluxe Version)', 'Single Days - Single', '']


def make_templates(folder):
    """A few real song files: with no lyrics, with timed ones, with plain ones that miss the title."""
    timed = '[00:00.50]forget you\n[00:01.00]night drive\n[00:01.50]blue rain and sun'
    for name, meta in (('bare', []), ('timed', ['-metadata', f'lyrics={timed}']),
                       ('other', ['-metadata', 'lyrics=these words do not say the name at all, not once'])):
        ffmpeg('-f', 'lavfi', '-i', 'sine=d=2', *meta, os.path.join(folder, name + '.mp3'))
    picture = os.path.join(folder, 'cover.png')
    ffmpeg('-f', 'lavfi', '-i', 'color=c=red:s=300x200', '-frames:v', '1', picture)
    return picture


def words(rng, title):
    said = rng.choice([title, 'something else entirely'])
    plain = f'la la {said} la\nsecond line here'
    stamp = rng.choice([1, 500])
    timed = ''.join(f'[00:0{i}.00]{said} {i}\n' for i in range(3)) + f'[{stamp // 60:02}:{stamp % 60:02}.00]end'
    return {'duration': rng.choice([2, 3.5, 200, 4.5, 201.5, 202.5]), 'instrumental': rng.random() < .1,
            'syncedLyrics': rng.choice([timed, None, '']), 'plainLyrics': rng.choice([plain, None])}


def answers(rng, tracks, picture):
    """Canned answers for every address either engine may ask: a mix of hits, near misses, errors and nothing."""
    out = {}

    def put(url, body, chance=.8):
        roll = rng.random()
        if roll < .06:
            out[url] = {'status': rng.choice([0, 500, 503, 429, 400])}
        elif roll < chance:
            out[url] = {'status': 200, 'body': body if isinstance(body, str) else json.dumps(body), 'content_type': 'application/json'}

    q = lambda **kw: urllib.parse.urlencode({k: v for k, v in kw.items() if v})  # noqa: E731
    for t in tracks:
        artist, title, album, duration = t['artist'], t['title'], t['album'], t['duration']
        loose = lyrics.SUBTITLE.sub('', lyrics.EXTRAS.sub('', title)).strip()
        first = lyrics.ARTISTS.split(artist)[0].strip()
        put('https://lrclib.net/api/get?' + q(artist_name=artist, track_name=title, album_name=album,
                                              duration=int(round(duration)) if duration else None), words(rng, title), .5)
        for who, name in ((artist, title), (artist, loose), (first, loose)):
            put('https://lrclib.net/api/search?' + q(artist_name=who, track_name=name),
                [words(rng, title) for _ in range(rng.randint(0, 4))], .7)
        lead = artist.split(';')[0].strip()
        for term, entity in ((f'{lead} {album}', 'album'), (f'{lead} {title}', 'song')):
            url = 'https://itunes.apple.com/search?' + urllib.parse.urlencode({'term': term, 'entity': entity, 'limit': 10})
            results = [{'artistName': rng.choice([lead, lead + ' & Co', 'Nobody']),
                        'collectionName': rng.choice([album, album + ' (Deluxe)', album + ' - EP', 'Else']),
                        'trackName': rng.choice([title, title + ' (Live)', 'Else']),
                        'artworkUrl100': f'https://img.test/{rng.randint(0, 9)}/100x100bb.jpg'} for _ in range(rng.randint(0, 3))]
            put(url, {'results': results})
        query = f'releasegroup:"{album.replace(chr(34), " ")}" AND artist:"{lead.replace(chr(34), " ")}"'
        group = f'id{rng.randint(0, 9)}'
        put('https://musicbrainz.org/ws/2/release-group?' + urllib.parse.urlencode({'query': query, 'limit': 3, 'fmt': 'json'}),
            {'release-groups': rng.choice([[], [{'score': rng.choice([100, 95, 94, 92, 80]), 'id': group}]])})
        put(f'https://coverartarchive.org/release-group/{group}/front-250', '')
    # the pictures: the Python side hands ffmpeg the link, the Rust side reads this file instead
    for i in range(10):
        if rng.random() < .8:
            for url in (f'https://img.test/{i}/512x512bb.jpg', f'https://coverartarchive.org/release-group/id{i}/front-250'):
                out.setdefault(url, {'status': 200})['file'] = picture
    return out


def make_library(rng, folder, templates):
    os.makedirs(os.path.join(folder, 'songs'))
    tracks, store = [], Store(os.path.join(folder, 'taste.db'))
    for i in range(rng.randint(1, 8)):
        path = os.path.join(folder, 'songs', f'{rng.choice(["A", "b", "é"])}{i}.mp3')
        if rng.random() < .9:
            shutil.copyfile(os.path.join(templates, rng.choice(['bare', 'bare', 'timed', 'other']) + '.mp3'), path)
        t = {'id': path, 'artist': rng.choice(ARTISTS), 'title': rng.choice(TITLES), 'album': rng.choice(ALBUMS),
             'duration': rng.choice([2.0, 3.5, 200.0, 0.0])}
        store.upsert_track(path, artist=t['artist'], title=t['title'], album=t['album'], duration=t['duration'])
        if os.path.isfile(path) and rng.random() < .8:
            import art
            store.set_meta(art.TRIED_PREFIX + path, art.cache_name(path))
        tracks.append(t)
    store.close()
    return tracks


def snapshot(folder):
    """Everything the run left, with the folder's own name taken out."""
    def here(text):
        return text.replace(json.dumps(folder)[1:-1], '<here>').replace(folder, '<here>')

    out = {}
    for root, _, files in os.walk(folder):
        for name in files:
            path = os.path.join(root, name)
            key = os.path.relpath(path, folder)
            if key.startswith('songs') or key == 'taste.db':
                continue
            if key.startswith('art'):
                out[key] = 'picture'
                continue
            with open(path, encoding='utf-8') as f:
                text = f.read()
            if name.endswith('.json'):
                text = json.dumps(json.loads(text), sort_keys=True, ensure_ascii=False)
            out[key] = here(text)
            if name.endswith(('.lrc', '.txt')):
                # the name is a hash of the song's full path, which differs; its ending must not
                out[f'lyrics {os.path.splitext(name)[1]} {text}'] = out.pop(key)
            if name == 'index.tsv':
                out[key] = sorted((line.split('\t')[0], os.path.splitext(line)[1]) for line in here(text).splitlines())
    db = sqlite3.connect(os.path.join(folder, 'taste.db'))
    out['tracks'] = sorted((here(i), here(a or '')) for i, a in db.execute('select id, art from tracks'))
    out['meta'] = sorted((here(k), here(str(v))) for k, v in db.execute('select key, value from meta') if not k.startswith('art_tried'))
    db.close()
    return out


def python_run(folder, what):
    SEEN.clear()
    store = Store(os.path.join(folder, 'taste.db'))
    try:
        if what == 'lyrics library':
            lyrics.fill_library(folder, store.tracks(), gap=0)
        elif what == 'recheck':
            lyrics.recheck(folder, store.tracks(), gap=0)
        elif what == 'covers':
            covers.fill_art(store, folder, now=NOW, gap=0)
            covers.prefill(folder, store.tracks(), gap=0)
        else:
            for track in store.tracks():
                row = lyrics.track_for(store, track['id'])
                if row:
                    covers.find(folder, row, now=NOW)
                    lyrics.find(folder, row, now=NOW)
    finally:
        store.close()
    return list(SEEN)


def rust_run(folder, what):
    base = {'data_dir': folder, 'now': NOW, 'canned': CANNED}
    if what == 'covers':
        answer = call(dict(base, call='covers'))
        assert 'error' not in answer, answer
        return answer['asked']
    if what != 'song':
        answer = call(dict(base, call='lyrics', mode=what.split()[-1]))
        assert 'error' not in answer, answer
        return answer['asked']
    seen = []
    db = sqlite3.connect(os.path.join(folder, 'taste.db'))
    ids = [row[0] for row in db.execute('select * from tracks')]
    db.close()
    for song in ids:
        answer = call(dict(base, call='lyrics', mode='song', song=song))
        assert 'error' not in answer, answer
        seen += answer['asked']
    return seen


def main(rounds):
    templates = tempfile.mkdtemp()
    picture = make_templates(templates)
    counts = {'requests': 0, 'files': 0, 'covers in the library': 0}
    for n in range(rounds):
        work = tempfile.mkdtemp()
        one, two = os.path.join(work, 'one'), os.path.join(work, 'two')
        tracks = make_library(random.Random(n), one, templates)
        shutil.copytree(one, two)
        db = sqlite3.connect(os.path.join(two, 'taste.db'))
        db.execute('update tracks set id = replace(id, ?, ?)', (one, two))
        db.execute('update meta set key = replace(key, ?, ?)', (one, two))
        for key, path in [(k, k.split(':', 1)[1]) for k, in db.execute("select key from meta where key like 'art_tried:%'")]:
            import art
            db.execute('update meta set value = ? where key = ?', (art.cache_name(path), key))
        db.commit()
        db.close()
        CANNED.clear()
        CANNED.update(answers(random.Random(n + 1000), tracks, picture))
        # the pictures reach Python's ffmpeg as links: give it the same file
        real = covers.art._thumbnail
        covers.art._thumbnail = lambda source, out, embedded, options=(): (
            (real(CANNED[source]['file'], out, embedded, options) if 'file' in CANNED.get(source, {}) else None)
            if source.startswith('http') else real(source, out, embedded, options))
        try:
            # whichever of 'song' and 'lyrics library' goes first does the looking up, so take turns
            first, then = ('song', 'lyrics library') if n % 2 else ('lyrics library', 'song')
            for what in ('covers', first, then, 'recheck', 'covers', 'lyrics library'):
                asked_one = python_run(one, what)
                asked_two = rust_run(two, what)
                counts['requests'] += len(asked_one)
                if asked_one != asked_two:
                    i = next((i for i, (a, b) in enumerate(zip(asked_one, asked_two)) if a != b), min(len(asked_one), len(asked_two)))
                    sys.exit(f'round {n} {what}: requests differ at {i} of {len(asked_one)}/{len(asked_two)}\n'
                             f' python {asked_one[i:i + 3]}\n rust   {asked_two[i:i + 3]}\n {tracks}')
                a, b = snapshot(one), snapshot(two)
                if a != b:
                    keys = [k for k in set(a) | set(b) if a.get(k) != b.get(k)][:3]
                    sys.exit(f'round {n} {what}: files differ\n' + '\n'.join(f' {k!r}: {a.get(k)!r}\n   rust: {b.get(k)!r}' for k in keys))
        finally:
            covers.art._thumbnail = real
        counts['files'] += len(snapshot(one))
        counts['covers in the library'] += sum(1 for _, a in snapshot(one)['tracks'] if a)
        shutil.rmtree(work)
    shutil.rmtree(templates)
    print(f'OK: {rounds} made-up libraries', counts)


if __name__ == '__main__':
    main(int(sys.argv[1]) if len(sys.argv) > 1 else 40)
