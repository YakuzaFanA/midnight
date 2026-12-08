"""The DJ's own lines, written in the style of Spotify's DJ: short, casual and specific, about the listener and the
music rather than poetry. Lines are picked from the situation (the start of a set, the listener's history, the same
artist again, a change of genre, the hour) and then the song is announced. No model is needed, so every line is ready
at once and nothing leaves the PC."""
import hashlib
import json
import os
import re

import ai
import spoken

LINES = {
    'start': (
        "Hey, it's your DJ. Let's get into it.",
        "Alright, let's get things started.",
        "Hey, good to have you back. I've got a fresh set lined up.",
        "Let's start with something I know you'll like.",
        "Okay, new set. Let's ease into it.",
    ),
    'repeat': (
        "You've had this one on repeat lately, so let's run it back.",
        "This one's been in heavy rotation for you this week.",
        "I know you can't get enough of this one.",
        "You keep coming back to this one, and honestly, I get it.",
    ),
    'forgotten': (
        "It's been a minute since you played this one.",
        "Here's one you used to play all the time.",
        "Digging back into your library for this one.",
        "You haven't heard this one in a while. Let's fix that.",
    ),
    'top': (
        "One of your all-time most played.",
        "A favorite of yours. Classic for a reason.",
        "You know this one. One of your most played.",
    ),
    'new': (
        "Something you haven't heard yet. I think it's your speed.",
        "Here's something new for you.",
        "Trying something a little different. Stick with me on this one.",
    ),
    'same_artist': (
        "Staying with {artist} for one more.",
        "More {artist}, because why not.",
        "Let's keep it with {artist}.",
    ),
    'switch_genre': (
        "Switching it up with some {genre_music}.",
        "Let's head over to some {genre_music}.",
        "Changing lanes a little. Here's some {genre_music}.",
        "Time for a little {genre_music}.",
    ),
    'same_genre': (
        "Keeping it in that {genre} lane.",
        "More {genre} coming your way.",
        "Staying with the {genre_music} for a bit.",
    ),
    'late night': (
        "It's late, so let's keep it easy.",
        "For the late-night crowd.",
        "Keeping it low-key for the late hours.",
    ),
    'morning': (
        "Easing into the morning with this one.",
        "Something to get your morning going.",
    ),
    'afternoon': (
        "Something to get you through the afternoon.",
        "Keeping your afternoon moving.",
    ),
    'evening': (
        "Settling into the evening with this one.",
        "Something for your evening.",
    ),
    'any': (
        "Here's one I think you'll like.",
        "Let's keep it moving.",
        "Got a good one for you.",
        "Keeping the flow going.",
    ),
}
CUES = ('Up next', 'Coming up next', 'Playing next', 'Next up')
GENRE_SPLIT = re.compile(r'\s*[/;,|]\s*')


# Genre tags as a host says them. Tags that are not a style of music (game soundtrack sections like "dungeons" or
# "bosses", "other") are not listed, so the DJ never names them. French and Finnish tags map to the English name.
SPOKEN_GENRES = {
    'pop': 'pop', 'bedroom pop': 'bedroom pop', 'alternative pop': 'alternative pop', 'world pop': 'world pop',
    'electropop': 'electro-pop', 'synthpop': 'synth-pop', 'synth-pop': 'synth-pop', 'indie pop': 'indie pop',
    'pop indé': 'indie pop', 'dream pop': 'dream pop', 'city pop': 'city pop',
    'j-pop': 'J-pop', 'jpop': 'J-pop', 'k-pop': 'K-pop', 'kpop': 'K-pop',
    'r&b': 'R and B', 'rnb': 'R and B', 'r and b': 'R and B', 'soul': 'soul', 'soul funk': 'soul and funk',
    'funk': 'funk', 'disco': 'disco', 'boogie': 'boogie', 'dance': 'dance', 'reggae': 'reggae',
    'rock': 'rock', 'alternative rock': 'alternative rock', 'album rock': 'rock', 'classic rock': 'classic rock',
    'indie rock': 'indie rock', 'progressive rock': 'progressive rock', 'grunge': 'grunge', 'metal': 'metal',
    'punk': 'punk', 'alternative': 'alternative', 'alternative indie': 'indie', 'alternatif et indé': 'indie',
    'vaihtoehtoinen': 'alternative', 'indie': 'indie', 'indie folk': 'indie folk', 'folk': 'folk',
    'rap': 'rap', 'hip-hop': 'hip-hop', 'hip hop': 'hip-hop',
    'electronic': 'electronic', 'électronique': 'electronic', 'electro': 'electronic', 'edm': 'E D M',
    'house': 'house', 'techno': 'techno', 'ambient': 'ambient', 'lo-fi': 'lo-fi', 'lofi': 'lo-fi',
    'jazz': 'jazz', 'vocal jazz': 'jazz', 'blues': 'blues', 'country': 'country', 'contemporary country': 'country',
    'classical': 'classical', 'latin music': 'Latin', 'latin': 'Latin',
    'video game music': 'video game', 'anime': 'anime', 'film soundtracks': 'movie soundtrack',
    'bandes originales de films': 'movie soundtrack', 'bandes originales': 'soundtrack', 'films': 'movie soundtrack',
    'soundtrack': 'soundtrack',
}


def genre_name(track):
    """The first genre tag as a host says it: 'Hip-Hop/Rap' -> 'hip-hop', 'R&B' -> 'R and B'. Empty for tags that
    are missing or not a style of music."""
    raw = ((track or {}).get('genre') or '').strip()
    first = GENRE_SPLIT.split(raw)[0].strip().lower() if raw else ''
    return SPOKEN_GENRES.get(first, '')


def genre_music(track):
    """The genre as a full phrase for the end of a sentence, where a lone short word like "pop" gets swallowed:
    'pop' -> 'pop music', 'video game' -> 'video game music'."""
    name = genre_name(track)
    return name if not name or name.endswith(('music', 'soundtrack')) else name + ' music'


# The session opening differs each time: a greeting, the AI line, one longer sentence, then the lead-in to the first
# song (4 x 8 x 4 combinations). The commas and dashes in the greetings slow the voice down naturally; stretching the
# recording instead made it sound doubled. voice_base.AI_LINE must match AI_LINE (a test checks).
DJ_NAME = 'Midnight'
AI_LINE = "Yes, I'm AI — but I still have those grooves."
GREETINGS = (f"Hey — I'm {DJ_NAME}, your personal DJ.", f"Hey there, welcome in. I'm {DJ_NAME}, your personal DJ.",
             f"Hey, it's {DJ_NAME} — your personal DJ.", f"Welcome back. It's {DJ_NAME}, your personal DJ.")
OPENING_MIDDLES = (
    "I've been digging through what you've been playing lately, and I've got a few ideas.",
    "We've got your favorites, a few you might've forgotten, and something new along the way.",
    "I know your music pretty well by now, so get comfortable and let me handle the rest.",
    "I've lined up the songs you love, plus a couple you haven't heard in a while.",
    "Think of this as your own little radio station, built around what you actually listen to.",
    "I've got a good feeling about this set, so settle in and leave the picking to me.",
    "Your listening history tells me a lot, so I put something together just for you.",
    "No ads, no small talk you didn't ask for — just your music, with a little help from me.",
)
OPENING_LEADS = ("Let's start off with {name}", "First up — {name}", "We'll open with {name}",
                 "To get things started, here's {name}")


def opening(seed):
    """The DJ's longer introduction at the start of a session, ending in a lead-in with {name} for the first song."""
    return ' '.join((_pick(GREETINGS, 'greet|' + seed), AI_LINE, _pick(OPENING_MIDDLES, 'middle|' + seed),
                     _pick(OPENING_LEADS, 'lead|' + seed)))


def _pick(options, seed):
    return options[int(hashlib.sha1(seed.encode('utf-8')).hexdigest()[:8], 16) % len(options)]


BANNED = ('perfect', 'vibe', 'energy', 'track', 'banger', 'tune', 'groove', 'kick', 'keep it going', 'buckle up',
          "let's go", 'fire', 'lit', 'drop', 'hit different', 'mood', 'curated', 'journey', 'sonic', 'bop', 'jam',
          'playlist', 'algorithm')
MAX_WORDS = 15


def _words(text):
    """The words of a line (and its placeholders), without punctuation: what must stay identical when it is punctuated."""
    return tuple(re.findall(r"[a-z0-9']+|\{[a-z_]+\}", text.lower().replace('\u2019', "'")))


def usable(text):
    """A line the DJ may say: short enough for one breath, not a question, none of the cheesy words."""
    words = _words(text)
    if not text.strip() or len(words) > MAX_WORDS or '?' in text:
        return False
    padded = ' ' + ' '.join(words) + ' '
    return not any(' ' + bad + ' ' in padded for bad in BANNED) and text.count('{') == text.count('}')


def _read_lines(name):
    try:
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), name), encoding='utf-8') as f:
            data = json.load(f)
    except (OSError, ValueError):
        return {}
    if not isinstance(data, dict):
        return {}
    # A template that ends on the genre gets the full phrase ("pop music"), so a short word is not swallowed
    return {k: [t.replace('{genre}.', '{genre_music}.') for t in v if isinstance(t, str)]
            for k, v in data.items() if isinstance(v, list)}


def _load_bank():
    """Adds the lines from djlines_bank.json (more radio-host wording and personalities) to the built-in ones, then
    swaps in the punctuated version of each line from djlines_punct.json (commas, periods and em dashes for natural
    pacing). A punctuated line is accepted only when it has exactly the same words as the line it replaces."""
    bank, punctuated = _read_lines('djlines_bank.json'), _read_lines('djlines_punct.json')
    said = {}
    for options in punctuated.values():
        for text in options:
            said.setdefault(_words(text), text)
    for kind in set(LINES) | set(bank):
        merged = []
        for text in list(LINES.get(kind, ())) + bank.get(kind, []):
            better = said.get(_words(text), text)
            if usable(better) and better not in merged:
                merged.append(better)
        LINES[kind] = tuple(merged)


_load_bank()
LONG_SECONDS = 360
SHORT_SECONDS = 150
SLOW_BPM = 85


def _roll(seed, salt='situation'):
    return int(hashlib.sha1((salt + '|' + seed).encode('utf-8')).hexdigest()[:8], 16) % 10


def situation(previous, upcoming, history_kind, time_of_day, seed, weekday=None):
    """Which kind of line fits: the set's start, then the listener's history (including a couple of quick skips), the
    same artist, a long or short song, a genre change, a slow song, the weekend or the hour, otherwise a plain link.
    weekday is 0 = Monday ... 6 = Sunday."""
    if previous is None:
        return 'start'
    if history_kind:
        return history_kind
    artist = spoken.first_artist(upcoming.get('artist'))
    if artist and artist == spoken.first_artist(previous.get('artist')):
        return 'same_artist'
    roll = _roll(seed)
    duration = upcoming.get('duration') or 0
    if duration >= LONG_SECONDS and roll < 5:
        return 'long_song'
    if 0 < duration <= SHORT_SECONDS and roll < 4:
        return 'short_song'
    genre, previous_genre = genre_name(upcoming), genre_name(previous)
    if genre and previous_genre and genre != previous_genre and roll < 6:
        return 'switch_genre'
    bpm = upcoming.get('bpm') or 0
    if (0 < bpm <= SLOW_BPM or (upcoming.get('mood') or '') == 'calm') and _roll(seed, 'slow') < 4:
        return 'rainy_or_slow'
    if genre and genre == previous_genre and roll < 3:
        return 'same_genre'
    if weekday is not None and (weekday in (5, 6) or (weekday == 4 and time_of_day in ('evening', 'late night'))) \
            and _roll(seed, 'weekend') < 3:
        return 'weekend'
    if time_of_day in LINES and roll >= 6:
        return time_of_day
    return 'any'


TEASE_SKIPS = ('start', 'after_skip', 'same_artist')   # these always keep their own line


def line(previous, upcoming, time_of_day, history_kind=None, seed='', weekday=None, tease=None):
    """The full DJ line: one short opener for the situation, then the song announced. Empty without a title.
    tease: (line, names the artist) from djfacts, said instead of the opener; when it already names the artist, the
    announcement gives only the title."""
    raw_title = (upcoming or {}).get('title') or ''
    if not raw_title:
        return ''
    title = spoken.title(raw_title)
    artist = spoken.artist(upcoming.get('artist'))
    if not title and not artist:
        return ''
    seed = seed + '|' + raw_title + '|' + (upcoming.get('artist') or '')
    kind = situation(previous, upcoming, history_kind, time_of_day, seed, weekday)
    if tease and (kind in TEASE_SKIPS or not usable(tease[0])):
        tease = None
    if not title:
        name = f'something from {artist}'
    elif kind == 'same_artist' or not artist or (tease and tease[1]):
        name = title
    else:
        # No comma after the title: a comma invites a rising "more is coming" tone, which sounds like a question
        name = f'{title} by {artist}'
    end = '' if name.endswith(('.', '!', '?')) else '.'
    if kind == 'start':
        return opening(seed).format(name=name) + end
    opener = tease[0] if tease else _pick(LINES[kind], 'opener|' + seed).format(
        artist=artist, genre=genre_name(upcoming), genre_music=genre_music(upcoming))
    return f'{opener} {_pick(CUES, "cue|" + seed)}, {name}{end}'


def ready_line(previous, upcoming, time_of_day, history_kind=None, seed='', weekday=None, tease=None):
    """`line` with the host's spoken spelling (gonna, kinda)."""
    return ai.radio_speak(line(previous, upcoming, time_of_day, history_kind, seed, weekday, tease))
