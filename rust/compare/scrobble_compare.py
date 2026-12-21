"""Scrobbling: both engines get the same settings, the same plays and the same canned ListenBrainz answers, and must
send the same things and keep the same queue. Nothing is sent out.

    python scrobble_compare.py [rounds]
"""
import email.message
import io
import json
import os
import random
import shutil
import sys
import tempfile
import time
import urllib.error
import urllib.request

from compare_common import call
import scrobble

BASE = 'https://api.listenbrainz.org'
TOKEN = 'secret-token-123'
ANSWERS, SEEN, COUNT = {}, [], {}


class Reply(io.BytesIO):
    def __init__(self, answer):
        super().__init__(answer.get('body', '').encode())
        self.status = answer['status']
        self.headers = answer.get('headers', {})


class Opener:
    def open(self, request, timeout=None):
        url = request.full_url
        body = (request.data or b'').decode()
        SEEN.append((request.get_method(), url, json.loads(body) if body else None, request.headers.get('Authorization')))
        n = COUNT[url] = COUNT.get(url, -1) + 1
        answer = ANSWERS.get(url, {'status': 404})
        first = answer.get('first', [])
        answer = first[n] if n < len(first) else answer
        if answer['status'] == 0:
            raise urllib.error.URLError('no answer')
        if answer['status'] >= 300:
            raise urllib.error.HTTPError(url, answer['status'], 'x', answer.get('headers', {}),
                                         io.BytesIO(answer.get('body', '').encode()))
        return Reply(answer)


scrobble._build_opener = lambda url: Opener()
time.sleep = lambda seconds: None


def one_answer(rng):
    status = rng.choice([200] * 8 + [400, 401, 429, 500, 204, 0, 302])
    body = rng.choice(['{"valid": true, "user_name": " Ana "}', '{"valid": false}', '{"status": "ok"}', '', '[]',
                       '{"error": "bad   thing\\n happened secret-token-123"}', json.dumps({'error': 'x' * 300}), 'not json'])
    if status == 204:
        body = ''
    headers = rng.choice([{}, {'X-RateLimit-Remaining': '0', 'X-RateLimit-Reset-In': rng.choice(['3', '60', 'soon'])},
                          {'X-RateLimit-Remaining': '5'}])
    return {'status': status, 'body': body, 'headers': headers}


def answers(rng):
    out = {}
    for path in ('/1/submit-listens', '/1/validate-token'):
        out[BASE + path] = dict(one_answer(rng), first=[one_answer(rng) for _ in range(rng.randint(0, 4))])
    return out


def settings(rng):
    pick = rng.choice
    out = {}
    for key, values in (('service', [None, 'listenbrainz', ' ListenBrainz ', 'lastfm', 5]), ('enabled', [True, True, True, False, 'yes']),
                        ('token', [TOKEN, TOKEN, f'  {TOKEN} ', '', 7]), ('user', ['Ana', '', None]), ('playing_now', [True, False]),
                        ('auth_error', [False, False, False, True]), ('last_error', [None, '', 'old  error', f'had {TOKEN} in it', 3])):
        if rng.random() < .85:
            out[key] = pick(values)
    return out


NAMES = ['Ana', 'ANA', 'Straße', 'STRASSE', '  Bo ', '', 'Ünal']


def queue_doc(rng):
    def item():
        meta = {'artist_name': rng.choice(NAMES), 'track_name': rng.choice(NAMES), 'release_name': rng.choice(NAMES),
                'additional_info': {'duration_ms': rng.choice([1000, 0, -1, 1.5, True])}, 'extra': 'x'}
        return {'service': rng.choice(['listenbrainz', None, 'lastfm']), 'listened_at': rng.choice([100, 100.7, 200, -1, True, 'x', 4e10]),
                'track_metadata': meta}

    def recent():
        key = [rng.choice([100, 200]), rng.choice(['ana', 'strasse', 'bo']), rng.choice(['ana', 'strasse', 'bo'])]
        return rng.choice([key, ['listenbrainz'] + key, ['lastfm'] + key, [1.5, 'a', 'b'], 'junk'])

    return rng.choice([
        {'version': 1, 'items': [item() for _ in range(rng.randint(0, 5))], 'recent': [recent() for _ in range(rng.randint(0, 4))]},
        {'items': 'no', 'recent': None}])


def request(rng):
    mode = rng.choice(['listen', 'listen', 'listen', 'playing_now', 'flush', 'status', 'set_enabled', 'disconnect', 'login', 'check_token'])
    r = {'mode': mode}
    if mode in ('listen', 'playing_now'):
        r.update(artist=rng.choice(NAMES), title=rng.choice(NAMES) or 'T', album=rng.choice(NAMES),
                 duration=rng.choice([None, 0, 50.0, 200.0005, 1000.0]), played=rng.choice([None, 10.0, 30.0, 100.0, 500.0]),
                 at=rng.choice([100.0, 100.0, 200.0, 300.9, -5.0, 5e10]), skipped=rng.random() < .1)
    if mode == 'set_enabled':
        r['on'] = rng.random() < .5
    if mode == 'login':
        r['token'] = rng.choice([TOKEN, f' {TOKEN} ', ''])
    return r


def python_run(folder, r):
    mode = r['mode']
    if mode == 'status':
        return scrobble.get_status(folder)
    if mode == 'set_enabled':
        scrobble.save_settings(folder, enabled=r['on'])
        return scrobble.get_status(folder)
    if mode == 'disconnect':
        return scrobble.disconnect(folder)
    if mode == 'login':
        return scrobble.listenbrainz_login(folder, r['token'])
    if mode == 'check_token':
        return scrobble.check_token(scrobble.load_settings(folder)['token'], data_dir=folder)
    if mode == 'flush':
        return scrobble.flush_queue(folder)
    if not scrobble.enabled(folder):
        label = 'offline' if not scrobble.online(folder) else 'disabled'
        out = {'ok': False, 'status': label, 'auth_error': False, 'error': 'online lookups are off' if label == 'offline' else None}
        if mode == 'listen':
            out.update(sent=0, queued=len(scrobble.load_queue(folder)))
        return out
    track = scrobble._resolve_track(folder, None, r['artist'], r['title'], r['album'], r['duration'])
    if mode == 'playing_now':
        return scrobble.submit_playing_now(folder, track)
    return scrobble.submit_listen(folder, track, r['at'], played=r['played'], skipped=r['skipped'])


def files(folder):
    out = {}
    for name in sorted(os.listdir(folder)):
        with open(os.path.join(folder, name), encoding='utf-8') as f:
            text = f.read()
        try:
            out[name] = json.loads(text)
        except ValueError:
            out[name] = text
    return out


def alike(value):
    """Words for a failed connection come from each language's own library."""
    text = json.dumps(value, sort_keys=True)
    for own in ('<urlopen error no answer>', 'Expecting value: line 1 column 1 (char 0)', 'the answer was not JSON', 'no answer'):
        text = text.replace(own, '<failed>')
    return text


def main(rounds):
    total = 0
    for n in range(rounds):
        rng = random.Random(n)
        work = tempfile.mkdtemp()
        one, two = os.path.join(work, 'one'), os.path.join(work, 'two')
        os.makedirs(one)
        with open(os.path.join(one, 'scrobble.json'), 'w', encoding='utf-8') as f:
            f.write(rng.choice([json.dumps(settings(rng))] * 9 + ['{broken']))
        if rng.random() < .7:
            with open(os.path.join(one, 'scrobble_queue.json'), 'w', encoding='utf-8') as f:
                json.dump(queue_doc(rng), f)
        if rng.random() < .05:
            open(os.path.join(one, 'no_online'), 'w').close()
        shutil.copytree(one, two)
        for step in range(6):
            r = request(rng)
            ANSWERS.clear()
            ANSWERS.update(answers(rng))
            SEEN.clear()
            COUNT.clear()
            a = python_run(one, r)
            b = call(dict(r, call='scrobble', data_dir=two, canned=ANSWERS))
            assert 'asked' in b, (n, step, b)
            asked = [(m, u, json.loads(x) if x else None) for m, u, x in ((s.split(' ', 2) + [None])[:3] for s in b.pop('asked'))]
            label = f'round {n} step {step} {r}\n answers {ANSWERS}'
            assert TOKEN not in json.dumps(asked), label
            if asked != [s[:3] for s in SEEN]:
                sys.exit(f'{label}\n requests differ\n python {[s[:3] for s in SEEN]}\n rust   {asked}')
            if alike(a) != alike(b):
                sys.exit(f'{label}\n answers differ\n python {a}\n rust   {b}')
            if alike(files(one)) != alike(files(two)):
                sys.exit(f'{label}\n files differ\n python {files(one)}\n rust   {files(two)}')
            total += len(asked)
        shutil.rmtree(work)
    print(f'OK: {rounds} made-up set-ups, 6 steps each, {total} requests the same')


if __name__ == '__main__':
    main(int(sys.argv[1]) if len(sys.argv) > 1 else 600)
