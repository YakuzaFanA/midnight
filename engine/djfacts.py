"""Fun teases from true facts about the upcoming song: your own play counts, when you last heard it, how many songs by
the artist you keep, its tempo and length, plus what musicfacts learned (first release year, where the artist started,
checked fun facts). Nothing is made up: a tease is only offered when its fact is in the data. (The year never comes
from the file's tags: they often carry a reissue date.)"""
import datetime
import hashlib
import os
import re

import spoken

DAY = 86400
ORDINAL = {2: 'Second', 3: 'Third', 4: 'Fourth', 5: 'Fifth'}
MANY_PLAYS = 8
FAN_SONGS = 10
FAST_BPM, CALM_BPM = 150, 70
LONG_MINUTES, SHORT_SECONDS = 8, 120
AWAY_DAYS = 30
ALBUM_NOISE = ('box', 'collection', 'greatest', 'best of', 'hits', 'vol', 'disc', 'edition', 'remaster', 'deluxe',
               'anthology', 'complete', 'unknown', 'single')


def _pick(options, seed):
    return options[int(hashlib.sha1(seed.encode('utf-8')).hexdigest()[:8], 16) % len(options)]


def _ago(seconds, now):
    days = seconds / DAY
    if days >= 365:
        return 'over a year ago'
    if days >= 60:
        return 'back in ' + datetime.date.fromtimestamp(now - seconds).strftime('%B')
    return 'about a month ago'


def facts(upcoming, history, tracks=()):
    """What is true about the upcoming song, from the play history and the library. Missing facts are left out."""
    key = os.path.normcase(upcoming.get('id') or '')
    out = {}
    total = history.total.get(key, 0)
    if total:
        out['plays'] = total
    if history.today.get(key):
        out['today'] = history.today[key]
    if key in history.last and total:
        out['away'] = history.now - history.last[key]
    artist = spoken.first_artist(upcoming.get('artist'))
    if artist:
        out['artist_songs'] = sum(1 for t in tracks if spoken.first_artist(t.get('artist')) == artist)
        plays_by_artist = {}
        for t in tracks:
            name = spoken.first_artist(t.get('artist'))
            if name:
                plays_by_artist[name] = plays_by_artist.get(name, 0) + history.total.get(os.path.normcase(t['id']), 0)
        best = max(plays_by_artist.items(), key=lambda kv: kv[1], default=(None, 0))
        if best[0] == artist and best[1] >= 5:
            out['top_artist'] = True
    if upcoming.get('bpm'):
        out['bpm'] = int(round(upcoming['bpm']))
    if upcoming.get('duration'):
        out['seconds'] = upcoming['duration']
    album = (upcoming.get('album') or '').strip()
    if album and album.lower() != (upcoming.get('title') or '').strip().lower() and len(album.split()) <= 5 \
            and not any(word in album.lower() for word in ALBUM_NOISE) and album.isascii() \
            and re.fullmatch(r"[A-Za-z][A-Za-z0-9' .,&-]*", album) and sum(c.isdigit() for c in album) <= 2:
        out['album'] = album
    return out


def teases(f, upcoming, now):
    """[(line, names the artist)] for every fact worth a tease. The artist's name is said the way the DJ says it."""
    artist = spoken.artist(upcoming.get('artist')).split(' and ')[0].split(', ')[0]
    out = []
    if f.get('today') and f['today'] + 1 in ORDINAL:
        nth = ORDINAL[f['today'] + 1]
        out += [(f"{nth} time today. I'm not judging.", False),
                (f"{nth} time today. At this point it's a lifestyle.", False)]
    if f.get('plays', 0) >= MANY_PLAYS:
        out += [(f"You've played this one {f['plays']} times. Yes, I've been counting.", False),
                (f"{f['plays']} plays and counting. This one practically lives here.", False)]
    if f.get('away', 0) >= AWAY_DAYS * DAY and f.get('plays'):
        when = _ago(f['away'], now)
        out += [(f"Last time you played this was {when}. Welcome back.", False)]
        if when.startswith('back in '):
            out += [(f"You haven't touched this one since {when[len('back in '):]}. Let's fix that.", False)]
    if f.get('top_artist') and artist:
        out += [(f"{artist} is your most played artist. Shocking, I know.", True),
                (f"Nobody gets more plays from you than {artist}. Here's why.", True)]
    if f.get('artist_songs', 0) >= FAN_SONGS and artist:
        out += [(f"You've got {f['artist_songs']} {artist} songs in here. Clearly a fan.", True),
                (f"Out of the {f['artist_songs']} {artist} songs you keep, here's one.", True)]
    if f.get('bpm', 0) >= FAST_BPM:
        out += [(f"{f['bpm']} beats per minute on this one. Hold on.", False)]
    if 0 < f.get('bpm', 0) <= CALM_BPM:
        out += [(f"Just {f['bpm']} beats a minute. Let your heart rate catch up.", False)]
    if f.get('seconds', 0) >= LONG_MINUTES * 60:
        out += [(f"This one runs {int(f['seconds'] // 60)} minutes. Cancel your plans.", False)]
    if 0 < f.get('seconds', 0) <= SHORT_SECONDS:
        out += [("Under two minutes long. Don't blink.", False)]
    if f.get('album'):
        out += [(f"Pulling this one off {f['album']}.", False),
                (f"Straight off the album {f['album']}.", False)]
    return out


SHARE = 3   # about one link in this many is a tease, so they stay a surprise


def chance(seed):
    return int(hashlib.sha1(('tease-roll|' + seed).encode('utf-8')).hexdigest()[:8], 16) % SHARE == 0


DECADES = {1950: 'fifties', 1960: 'sixties', 1970: 'seventies', 1980: 'eighties', 1990: 'nineties'}
THE_AREAS = ('United States', 'United Kingdom', 'Netherlands', 'Philippines', 'Czech Republic')


def world_teases(known, upcoming, now):
    """Teases from what musicfacts learned (release year, where and when the artist started, fun facts from
    Wikipedia or the official site). Fun facts are listed twice: they are the best ones."""
    artist = spoken.artist(upcoming.get('artist')).split(' and ')[0].split(', ')[0]
    out = []
    year = int(known['year']) if str(known.get('year', '')).isdigit() else None
    if year:
        age = datetime.date.fromtimestamp(now).year - year
        out += [(f'This one first came out in {year}.', False)]
        if age >= 25:
            out += [(f'Released in {year}, and it still holds up.', False)]
        if year // 10 * 10 in DECADES:
            out += [(f'Straight out of the {DECADES[year // 10 * 10]}.', False)]
    if artist:
        place, since = known.get('begin_area'), known.get('begin')
        if known.get('type') == 'Person' and place and since:
            out += [(f'{artist} was born in {place}, back in {since}.', True)]
        elif known.get('type') == 'Group' and place and since:
            out += [(f'{artist} got their start in {place}, back in {since}.', True)]
        elif known.get('type') == 'Group' and since and not known.get('ended'):
            out += [(f'{artist} have been at it since {since}.', True)]
        elif known.get('area'):
            area = ('the ' if known['area'] in THE_AREAS else '') + known['area']
            out += [(f'{artist}, all the way from {area}.', True)]
    for fun in known.get('fun') or ():
        out += [(fun, bool(artist) and artist.lower() in fun.lower())] * 2
    return out


def tease(upcoming, history, tracks, seed, known=None):
    """One fun tease for the upcoming song, or None: (line, names the artist).
    known: musicfacts.known(...) for this song, when looked up."""
    options = teases(facts(upcoming, history, tracks), upcoming, history.now)
    options += world_teases(known or {}, upcoming, history.now)
    return _pick(options, 'tease|' + seed) if options else None
