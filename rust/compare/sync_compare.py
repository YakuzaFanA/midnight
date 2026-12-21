"""sync_all and fill on a made-up folder: the same database and home.tsv as the Python, and fill writes home.tsv again
when the moods changed.

    python sync_compare.py
"""
import json
import os
import shutil
import tempfile
import time

from compare_common import call    # first: it puts the Python engine on the path
import export
import scan_compare as scan

work = tempfile.mkdtemp()
music, one, two = (os.path.join(work, n) for n in ('music', 'one', 'two'))
os.makedirs(music)
songs = []
for i in range(12):
    songs.append(os.path.join(music, f'{i}.mp3'))
    scan.song(songs[-1], 12, 90 + i * 7, artist=f'Band {i % 3}', title=f'Song {i}', genre='Pop', album=f'Record {i % 3}')
now = time.time()
plays = ''.join(json.dumps({'path': songs[i % 7], 'listened': 12, 'duration': 12, 'at': now - 3600 * i}) + '\n' for i in range(40))
for folder in (one, two):
    os.makedirs(folder)
    open(os.path.join(folder, 'no_online'), 'w').close()
    with open(os.path.join(folder, 'music_dirs.txt'), 'w', encoding='utf-8') as f:
        f.write(music + '\n')
    with open(os.path.join(folder, 'plays.jsonl'), 'w', encoding='utf-8') as f:
        f.write(plays)


def read(folder, name):
    with open(os.path.join(folder, name), encoding='utf-8') as f:
        return f.read().replace(folder, '<here>')


scan.python_sync(one)
export.export_all(one)
answer = call({'call': 'sync_all', 'data_dir': two})
assert answer.get('online') is False and answer['sync']['songs'] == 12, answer
assert scan.dump(one) == scan.dump(two), 'the databases differ'


def lists(text):
    """home.tsv list by list. The browse mixes are picked anew on every export, so only their sizes are compared."""
    out = []
    for block in text.split('\nP\t'):
        head, *rows = block.splitlines()
        out.append((head, len(rows) if head.endswith('\tbrowse') else rows))
    return out


assert lists(read(one, 'home.tsv')) == lists(read(two, 'home.tsv')), 'home.tsv differs'
assert read(one, 'artist_merge.tsv') == read(two, 'artist_merge.tsv'), 'artist_merge.tsv differs'
assert call({'call': 'fill', 'data_dir': two}) == {'offline': True}

os.remove(os.path.join(two, 'no_online'))
home = os.path.join(two, 'home.tsv')
fill = {'call': 'fill', 'data_dir': two, 'canned': {}, 'provider': 'anthropic', 'api_key': 'test-key'}
for name in ('covers_filling.lock', 'lyrics/filling.lock', 'feelings.lock', 'artists.lock'):
    assert not os.path.exists(os.path.join(two, name))    # nothing is found below: home.tsv is left alone
os.remove(home)
quiet = call(dict(fill, provider='none'))
assert all('error' not in quiet[k] for k in ('lyrics', 'covers', 'feelings', 'artists')), quiet
assert quiet['feelings'] == {'done': 0} and quiet['covers']['art'] == 0 and not os.path.exists(home), quiet
import urllib.parse    # noqa: E402

cover = os.path.join(work, 'cover.png')
scan.picture(cover, 'red')
looks = {'https://img.test/1/512x512bb.jpg': {'status': 200, 'file': cover}}
for k in range(3):
    url = 'https://itunes.apple.com/search?' + urllib.parse.urlencode({'term': f'Band {k} Record {k}', 'entity': 'album', 'limit': 10})
    found = {'results': [{'artistName': f'Band {k}', 'collectionName': f'Record {k}', 'artworkUrl100': 'https://img.test/1/100x100bb.jpg'}]}
    looks[url] = {'status': 200, 'body': json.dumps(found), 'content_type': 'application/json'}
for name in ('covers.json', 'artists.json'):
    if os.path.exists(os.path.join(two, name)):
        os.remove(os.path.join(two, name))
import sqlite3    # noqa: E402
db = sqlite3.connect(os.path.join(two, 'taste.db'))
db.execute("delete from meta where key like 'web_art_tried:%'")    # the lookup above found nothing for them
db.commit()
db.close()
covered = call(dict(fill, provider='none', canned=looks))
assert covered['covers'].get('art', 0) > 0 and os.path.exists(home), ('fill did not write home.tsv again after new covers', covered)
os.remove(home)
reply = {'stop_reason': 'end_turn', 'content': [{'type': 'text', 'text': 'heartbreak'}]}
for name in ('artists.json', 'covers.json'):
    if os.path.exists(os.path.join(two, name)):
        os.remove(os.path.join(two, name))
wiki = {'status': 200, 'body': '{"query": {"search": []}}', 'content_type': 'application/json'}


class Anything(dict):
    """Wikipedia finds no article for any song; the AI calls each one heartbreak."""


canned = {'https://api.anthropic.com/v1/messages': {'status': 200, 'body': json.dumps(reply), 'content_type': 'application/json'}}
import feelings    # noqa: E402
import urllib.request    # noqa: E402

seen = []
real = urllib.request.urlopen
urllib.request.urlopen = lambda request, timeout=None: (seen.append(request.full_url), (_ for _ in ()).throw(OSError()))
for i in range(12):
    try:
        feelings.wiki_article(f'Song {i}', f'Band {i % 3}')
    except Exception:
        pass
urllib.request.urlopen = real
canned.update({url: wiki for url in seen})
assert len(canned) > 1, 'no Wikipedia address was asked'
done = call(dict(fill, canned=canned))
assert done['feelings'].get('done') == 12, done
assert os.path.exists(home), 'fill did not write home.tsv again after the moods came in'
assert not any(n.endswith(('.lock', '.tmp')) for _, _, names in os.walk(two) for n in names), 'a lock or temp file was left'
shutil.rmtree(work)
print('OK: sync_all gives the Python database and home.tsv; fill writes home.tsv again after new moods')
