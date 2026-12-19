import os
import time
from collections import Counter, defaultdict

import autolists
import djset
import library
import names
import taste
from datafile import write_text
from library import in_roots
from store import Store

KINDS_FOR_BROWSE = 'browse'
TRACK_FIELDS = ('id', 'title', 'artist', 'album', 'genre', 'bpm', 'duration', 'art')
FREQUENT = 8
FREQUENT_DAYS = 7
RECENT = 12
MOOD_SIZE = 40


def on_disk(path):
    """True while the song file is still there (deleted or moved songs leave Your songs)."""
    return taste.on_disk(path)


def view(track):
    return {k: track.get(k) for k in TRACK_FIELDS}


def playlist(name, kind, ids, by_id, subtitle=''):
    item = {'name': name, 'kind': kind, 'tracks': [view(by_id[i]) for i in ids if i in by_id]}
    if subtitle:
        item['subtitle'] = subtitle
    return item


def home(store, plays_path, today=None, hour=None, data_dir=None, roots=()):
    real = getattr(store, 'path', ':memory:') not in (None, '', ':memory:')
    # deleted or moved songs leave the saved mixes and Recently played too
    by_id = {t['id']: t for t in store.tracks() if not real or taste.on_disk(t['id'])}
    in_mixes = {tid: t for tid, t in by_id.items() if in_roots(tid, roots)}   # today's saved mixes lose a removed folder too
    cache_dir = (os.path.dirname(plays_path) or None) if data_dir is None else data_dir
    lists = [playlist(p['name'], p['kind'], p['tracks'], in_mixes, p.get('subtitle', ''))
             for p in autolists.refresh(store, today, hour=hour, data_dir=cache_dir)]
    recent, seen, seen_songs = [], set(), set()
    for p in sorted(store.plays(), key=lambda p: -p['at']):
        tid = p['track_id']
        if tid not in seen and tid in by_id:
            key = taste.song_key(by_id[tid])
            if key and key in seen_songs:
                continue
            seen.add(tid)
            if key:
                seen_songs.add(key)
            recent.append(by_id[tid])
    return {'playlists': lists, 'recent': [view(t) for t in recent[:RECENT]], 'moods': list(taste.MOODS)}


def mood(store, name, songs=None, by_id=None):
    if name not in taste.MOODS:
        return None
    if songs is None:
        songs = taste.Taste(store)
    if by_id is None:
        by_id = {t['id']: t for t in songs.tracks}
    return playlist(name.replace('_', ' ').title() + ' Mix', 'mood', songs.generate(name, MOOD_SIZE), by_id)


def clean(value):
    return str(value if value is not None else '').replace('\t', ' ').replace('\r', ' ').replace('\n', ' ')


def lines(lists):
    for playlist in lists:
        sub = clean(playlist.get('subtitle') or '')
        header = f"P\t{clean(playlist['name'])}\t{clean(playlist['kind'])}"
        yield f"{header}\t{sub}" if sub else header
        for t in playlist['tracks']:
            bpm = int(t['bpm']) if t.get('bpm') else 0
            duration = int(t['duration']) if t.get('duration') else 0
            yield '\t'.join(('T', clean(t['id']), clean(t.get('title')), clean(t.get('artist')), clean(t.get('genre')),
                             str(bpm), str(duration), clean(t.get('art')), clean(t.get('album'))))


def _dj_block(home_path):
    """The lines of the DJ block already in home.tsv, or []."""
    try:
        with open(home_path, encoding='utf-8', errors='replace') as f:
            rows = [line.rstrip('\r\n') for line in f]
    except OSError:
        return []
    inside, out = False, []
    for line in rows:
        row = line.split('\t')
        if row and row[0] == 'P':
            if inside:
                break
            inside = len(row) >= 3 and row[1] == 'DJ' and row[2] == 'dj'
        if inside:
            out.append(line)
    return out


def _dj_paths(dj_lines):
    out = []
    for line in dj_lines:
        row = line.split('\t')
        if row[0] == 'T' and len(row) >= 2 and row[1]:
            out.append(row[1])
    return out


def current_dj_set(home_path):
    """The song paths of the DJ block already in home.tsv, or []."""
    return _dj_paths(_dj_block(home_path))


def without_doubles(tracks, liked):
    """One file per song: same title (versions in brackets are other songs), same first artist, same length within 2 s.
    A liked file is always shown; otherwise the best copy (rated, then FLAC)."""
    kept, seen, kept_paths = [], {}, set()
    for t in sorted(tracks, key=lambda t: (os.path.normcase(t['id']) in liked, taste.track_preference(t)), reverse=True):
        path = library.path_key(t['id'])
        if path in kept_paths:
            continue
        key, length = taste.song_key(t), t.get('duration')
        if key and key[1] and length:
            lengths = seen.setdefault((taste._normalize_text(t['title']), key[1]), [])
            if os.path.normcase(t['id']) not in liked and any(abs(length - other) <= 2 for other in lengths):
                continue
            lengths.append(length)
        kept.append(t)
        kept_paths.add(path)
    return kept


def frequent_tracks(store, by_id, roots=(), now=None, days=FREQUENT_DAYS, limit=FREQUENT):
    """Up to limit songs with the most positive plays in the last days, one per song_key, ties broken by recency."""
    now = time.time() if now is None else now
    eligible = {tid: t for tid, t in by_id.items() if in_roots(tid, roots)}
    totals = defaultdict(float)
    latest = {}
    latest_tid = {}
    counts = Counter()
    copies = defaultdict(set)
    for p in store.plays():
        tid = p['track_id']
        if tid not in eligible or (now - p['at']) / 86400 > days:
            continue
        weight = taste.play_weight(p['listened'], p['duration'])
        if weight <= 0:
            continue
        group = taste.song_key(eligible[tid]) or tid
        totals[group] += weight
        if p['at'] > latest.get(group, -1):
            latest[group] = p['at']
        if p['at'] > latest_tid.get(tid, -1):
            latest_tid[tid] = p['at']
        counts[tid] += 1
        copies[group].add(tid)
    ranked = sorted(totals, key=lambda g: (-totals[g], -latest[g]))[:limit]
    return [
        view(max((eligible[tid] for tid in copies[g]),
                 key=lambda t: (taste.track_preference(t, counts), latest_tid[t['id']])))
        for g in ranked
    ]


def home_lists(store, plays_path, roots=(), today=None, hour=None, dj_set=None):
    """DJ set, frequent 7-day songs, auto playlists, recently played, and one browse playlist per mood, in order.

    Your songs holds only what is inside the music folders. dj_set: the session's DJ songs to keep (picked by the DJ
    together with its recorded opening); a new set is built only when there is none."""
    data = home(store, plays_path, today=today, hour=hour, roots=roots)
    by_id = {t['id']: t for t in store.tracks() if on_disk(t['id'])}   # a deleted song leaves the kept DJ set too
    picked = []
    seen_songs = set()
    for tid in [i for i in dj_set or () if i in by_id and in_roots(i, roots)] or djset.build(store, today=today, hour=hour, roots=roots):
        key = taste.song_key(by_id[tid])
        if key and key in seen_songs:
            continue
        if key:
            seen_songs.add(key)
        picked.append(tid)
    dj_tracks = [view(by_id[i]) for i in picked if i in by_id]
    frequent = frequent_tracks(store, by_id, roots)
    lists = [{'name': 'DJ', 'kind': 'dj', 'tracks': dj_tracks}] if dj_tracks else []
    if frequent:
        lists.append({'name': 'Played lately', 'kind': 'frequent', 'tracks': frequent})
    lists += list(data['playlists'])
    if data['recent']:
        lists.append({'name': 'Recently played', 'kind': 'recent', 'tracks': data['recent']})
    mine = [t for t in store.tracks() if in_roots(t['id'], roots) and on_disk(t['id'])]   # not deleted or moved
    try:
        with open(os.path.join(os.path.dirname(plays_path), 'likes.txt'), encoding='utf-8-sig', errors='replace') as f:
            liked = {os.path.normcase(line) for line in f.read().splitlines()}
    except OSError:
        liked = set()
    everything = sorted(without_doubles(mine, liked), key=lambda t: ((t.get('artist') or '~').lower(), (t.get('title') or '').lower()))
    lists.append({'name': 'Your songs', 'kind': 'library', 'tracks': [view(t) for t in everything]})
    if data['moods']:
        mood_taste = taste.Taste(store)
        mood_by_id = {t['id']: t for t in mood_taste.tracks if in_roots(t['id'], roots)}
        for name in data['moods']:
            picked_mood = mood(store, name, songs=mood_taste, by_id=mood_by_id)
            lists.append({'name': picked_mood['name'], 'kind': KINDS_FOR_BROWSE, 'tracks': picked_mood['tracks']})
    return lists


def _replace_dj_in_lines(out_lines, dj_block):
    if out_lines and out_lines[0].split('\t')[:3] == ['P', 'DJ', 'dj']:
        end = next((i for i in range(1, len(out_lines)) if out_lines[i].startswith('P\t')), len(out_lines))
        return dj_block + out_lines[end:]
    return dj_block + out_lines


def write_home(store, plays_path, out_path, roots=(), today=None, hour=None):
    """Writes home.tsv for the plugin window, keeping its current DJ set (so a recorded opening still matches the
    first song). The file is replaced in one step so the plugin never reads half of it."""
    before_block = _dj_block(out_path)
    lists = home_lists(store, plays_path, roots, today=today, hour=hour, dj_set=_dj_paths(before_block))
    out_lines = list(lines(lists))
    tracks = {t['id']: t for playlist in lists for t in playlist['tracks']}
    folder = os.path.dirname(out_path)
    aliases = names.artist_aliases(tracks.values(), folder or '.')
    keys = {taste.artist_key(t) for t in tracks.values()}
    write_text(os.path.join(folder, 'artist_merge.tsv'),
               ''.join(f'{key}\t{aliases[key]}\n' for key in sorted(keys & aliases.keys()) if key != aliases[key]))
    after_block = _dj_block(out_path)   # the DJ can have written a new set while the lists were built
    if _dj_paths(after_block) and after_block != before_block:
        out_lines = _replace_dj_in_lines(out_lines, after_block)
    write_text(out_path, '\n'.join(out_lines) + '\n')


def export_all(data_dir):
    store = Store(os.path.join(data_dir, 'taste.db'))
    try:
        write_home(store, os.path.join(data_dir, 'plays.jsonl'), os.path.join(data_dir, 'home.tsv'), library.read_roots(data_dir))
    finally:
        store.close()
