import datetime
import functools
import os
import math
import random
import re
import time
from collections import Counter, defaultdict

HALF_LIFE_DAYS = 15            # Long-term affinity decay half-life in days.
SHORT_TERM_HOURS = 24          # Recent window in hours boosted so today's taste stands out.
SHORT_TERM_BOOST = 0.5         # Extra recency multiplier at age 0, decaying linearly over 24 hours.
PLAY_CAP = 5.0                 # Symmetric cap on decayed play sum so likes outrank play counts.
RATING_WEIGHT = 4.0            # Weight per star above/below 3 so 5-star likes weigh most.
LIKE_BONUS = 0.25              # Direct score bonus for 5-star likes not in skip cooldown.
STREAM_SECONDS = 30            # Minimum listened seconds before a play stops counting as a skip.
STRICT_CAP_ARTISTS = 5        # Artists a mood needs before its mix keeps the artist cap strictly.
BROWSE_GAP = 40               # Short plays starting this close together are browsing, not judging each song.
BROWSE_SKIP_FACTOR = 0.25     # A skip made while browsing counts this much of a deliberate skip.
EARLY_SKIP_SECONDS = 10        # Threshold below which a skip counts as an early skip.
EARLY_SKIP_WEIGHT = -1.0       # Weight for early skips under EARLY_SKIP_SECONDS.
LATE_SKIP_WEIGHT = -0.5        # Weight for late skips between 10 and 30 seconds.
FINISH_RATIO = 0.8             # Minimum listened/duration ratio counted as a full listen.
PARTIAL_WEIGHT = 0.4           # Weight for partial plays of at least 30 seconds.
SKIP_STREAK_COUNT = 3          # Consecutive skips required to trigger temporary down-weighting.
SKIP_STREAK_DAYS = 14          # Days after the 3rd consecutive skip that cooldown remains active.
SKIP_STREAK_FACTOR = 0.2       # Multiplier reducing positive affinity during a skip cooldown.
REPLAY_DAYS = 7                # A full play this soon after the last full play of the same song is a replay.
REPLAY_BONUS = 0.5             # A replay counts this much extra: you chose to hear it again.
CAUGHT_BONUS = 0.5             # A song that holds you after a run of browsing skips counts this much extra.
ARTIST_DEPTH_K = 12.0          # Listening to an artist across many songs: this much recent play fills the depth bonus.
ARTIST_DEPTH_WEIGHT = 0.5      # How much of an artist's score the depth bonus can add.
LISTEN_DAYS = 7                # Time spent listening to an artist counts over this many days.
LISTEN_BOOST_MINUTES = 90.0    # Minutes listened to one artist in those days that fill most of the boost.
LISTEN_BOOST_WEIGHT = 0.3      # How far the boost can lift a liked artist's score towards the top.
WEIGHTS = {'track': 0.6, 'artist': 0.25, 'genre': 0.15}
EXPLORE_BONUS = 0.1            # Base tie-break bonus for unplayed tracks.
EXPLORE_RATIO = 0.2            # Fraction of every generated list reserved for exploration.
EXPLORE_MAX_PLAYS = 1          # Play-count ceiling for exploration candidates.
DAILY_EXPLORE_RATIO = 0.6      # A Daily Mix gives this much of itself to songs barely played (as on Android).
FAV_RATIO = 0.4                # Minimum share of a mood mix reserved for liked or often-played songs.
MOOD_ARTIST_CAP = 3            # Maximum tracks from a single artist in a mood mix when enough artists exist.
ARTIST_WINDOW = 4              # Minimum span preventing an artist twice within 4 songs.
ARTIST_CAP_RATIO = 0.2         # Maximum fraction (20%) of a list from a single artist.
ARTIST_REPEAT_PENALTY = 0.2    # Penalty scaled by share of an artist's budget used so picks stay evenly spaced.
BPM_TRANSITION_SCALE = 40.0    # BPM delta normalizing consecutive tempo steps.
BPM_TRANSITION_WEIGHT = 0.25   # Weight of tempo-jump penalty during list ordering.
GENRE_TRANSITION_WEIGHT = 0.25 # Weight of genre-switch penalty between adjacent songs.
COLD_START_PLAYS = 20          # Below this play count, blend toward genre and BPM priors.
COLD_START_PRIOR_WEIGHT = 0.45 # Maximum weight of genre and BPM priors at 0 plays.
COLD_START_MIN_NOISE = 0.02    # Minimal noise floor during cold start so daily reshuffles still vary.
DEFAULT_BPM_CENTER = 105.0     # Default BPM prior center when no positive tempo history exists.
DEFAULT_BPM_SPREAD = 35.0      # Standard deviation (BPM) for the cold-start tempo prior.
HOUR_PRIOR_WEIGHT = 2.0        # Prior strength for default time-of-day moods before plays accumulate.
HOUR_NEIGHBOR_WEIGHT = 0.25    # Weight given to adjacent hours (h-1, h+1) when learning moods.
HOUR_SKIP_DECAY = 0.25         # Decay applied to an hour's mood score from skips at that hour.
HOUR_MOOD_WEIGHT = 0.08        # Score bonus weight for matching the learned hour's mood profile.
NOISE = 0.15
MOOD_THRESHOLD = 0.6

MOODS = {
    'calm': {'genres': ('ambient', 'acoustic', 'classical', 'jazz', 'lofi', 'lo-fi', 'chill', 'folk', 'piano', 'instrumental', 'areas & towns', 'cutscenes', 'soundtrack', 'new age'), 'bpm': (40, 100)},
    'energetic': {'genres': ('rock', 'metal', 'punk', 'edm', 'dance', 'electronic', 'house', 'techno', 'hip-hop', 'hip hop', 'rap', 'trance', 'bosses', 'j-rock', 'k-pop', 'anime'), 'exclude': ('post-rock', 'soft rock'), 'bpm': (120, 220)},
    'focus': {'genres': ('ambient', 'instrumental', 'classical', 'lofi', 'lo-fi', 'electronic', 'post-rock', 'areas & towns', 'dungeons', 'video game music', 'soundtrack', 'jazz fusion'), 'bpm': (70, 125)},
    'late_night': {'genres': ('r&b', 'rnb', 'soul', 'synthwave', 'trip-hop', 'downtempo', 'jazz', 'city pop', 'jazz fusion', 'boogie', 'smooth jazz', 'neo soul'), 'bpm': (60, 110)},
    'romance': {'genres': ('romance', 'romantic', 'r&b', 'rnb', 'soul', 'neo-soul', 'neo soul', 'bossa nova', 'bolero', 'slow jam', 'quiet storm', 'smooth jazz', 'city pop'), 'exclude': ('rap', 'hip hop', 'hip-hop', 'funk'), 'bpm': (55, 105)},
    'love_songs': {'genres': ('love', 'love song', 'love songs', 'ballad', 'soft rock', 'r&b', 'rnb', 'soul', 'motown', 'doo-wop', 'adult contemporary', 'acoustic', 'city pop', 'j-pop'), 'exclude': ('rap', 'hip hop', 'hip-hop', 'funk'), 'bpm': (60, 115)},
    'bedroom_pop': {'genres': ('bedroom pop', 'dream pop', 'indie pop', 'lo-fi', 'lofi', 'chillwave', 'shoegaze', 'synth-pop', 'synth pop', 'indie', 'alternative'), 'bpm': (70, 120)},
    'heartbreak': {'genres': ('heartbreak', 'sad', 'emo', 'blues', 'ballad', 'slowcore'), 'bpm': (50, 100)},
    'chill_pop': {'genres': ('chill pop', 'chill', 'soft pop', 'indie pop', 'synth-pop', 'synth pop', 'alt-pop', 'alt pop', 'electropop', 'pop', 'city pop', 'j-pop', 'k-pop', 'anime', 'asian music'), 'exclude': ('dance pop', 'hyperpop', 'pop punk', 'power pop'), 'bpm': (75, 118)},
    'feel_good': {'genres': ('feel good', 'funk', 'disco', 'nu-disco', 'nu disco', 'motown', 'reggae', 'ska', 'afrobeat', 'dance pop', 'indie pop', 'pop', 'soul', 'city pop', 'boogie', 'j-pop', 'k-pop', 'jazz fusion'), 'bpm': (100, 145)},
    'workout': {'genres': ('workout', 'gym', 'fitness', 'edm', 'dance', 'electronic', 'house', 'techno', 'trance', 'trap', 'dubstep', 'drum and bass', 'dnb', 'hip-hop', 'hip hop', 'rap', 'hard rock', 'metal', 'punk', 'bosses', 'j-rock', 'k-pop'), 'exclude': ('post-rock', 'soft rock'), 'bpm': (125, 220)},
    'rainy_day': {'genres': ('rainy', 'rainy day', 'ambient', 'acoustic', 'folk', 'indie folk', 'jazz', 'piano', 'chamber pop', 'singer-songwriter', 'trip-hop', 'downtempo', 'slowcore', 'cutscenes', 'areas & towns', 'city pop'), 'bpm': (50, 98)},
    'road_trip': {'genres': ('road trip', 'classic rock', 'heartland rock', 'southern rock', 'folk rock', 'indie rock', 'alt-rock', 'alternative', 'americana', 'country rock', 'pop rock', 'synthwave', 'rock', 'city pop', 'jazz fusion', 'boogie', 'alternative rock', 'album rock', 'country'), 'exclude': ('post-rock', 'death metal', 'black metal'), 'bpm': (95, 148)},
}
MOOD_LABELS = {m: m.replace('_', ' ').capitalize() for m in MOODS}
MOOD_BY_LABEL = {label.lower(): key for key, label in MOOD_LABELS.items()}

TIME_MOOD_EXTRAS = {
    'morning': ('feel_good', 'chill_pop', 'road_trip', 'rainy_day', 'bedroom_pop', 'love_songs', 'romance', 'energetic', 'late_night', 'heartbreak', 'workout'),
    'afternoon': ('feel_good', 'road_trip', 'workout', 'chill_pop', 'bedroom_pop', 'love_songs', 'rainy_day', 'romance', 'calm', 'late_night', 'heartbreak'),
    'evening': ('romance', 'love_songs', 'chill_pop', 'rainy_day', 'bedroom_pop', 'heartbreak', 'feel_good', 'road_trip', 'focus', 'energetic', 'workout'),
    'night': ('romance', 'bedroom_pop', 'heartbreak', 'love_songs', 'rainy_day', 'chill_pop', 'focus', 'feel_good', 'road_trip', 'energetic', 'workout'),
}


def play_weight(listened, duration):
    """Score one play: early skips < 10s count most negative, late skips < 30s less, full >= 80% gets 1.0."""
    if duration <= 0:
        return 0.0
    if listened < min(STREAM_SECONDS, duration):
        return EARLY_SKIP_WEIGHT if listened < min(EARLY_SKIP_SECONDS, duration) else LATE_SKIP_WEIGHT
    return 1.0 if listened / duration >= FINISH_RATIO else PARTIAL_WEIGHT


def recency_weight(age_days):
    """15-day half-life decay with a linear short-term boost across the last 24 hours."""
    age_days = max(0.0, age_days)
    decay = 0.5 ** (age_days / HALF_LIFE_DAYS)
    short_days = SHORT_TERM_HOURS / 24.0
    if age_days <= short_days:
        decay *= 1.0 + SHORT_TERM_BOOST * (1.0 - age_days / short_days)
    return decay


def skip_streak_active(track_plays, now):
    """True when the most recent SKIP_STREAK_COUNT plays up to now are all skips within SKIP_STREAK_DAYS."""
    relevant = [p for p in track_plays if p['at'] <= now]
    if len(relevant) < SKIP_STREAK_COUNT:
        return False
    recent = sorted(relevant, key=lambda p: p['at'])[-SKIP_STREAK_COUNT:]
    if not all(play_weight(p['listened'], p['duration']) < 0 for p in recent):
        return False
    return (now - recent[-1]['at']) / 86400 <= SKIP_STREAK_DAYS


GENRE_ALIASES = {
    'électronique': 'electronic', 'electro': 'electronic', 'alternatif et indé': 'alternative',
    'bandes originales de films': 'soundtrack', 'films': 'soundtrack', 'jpop': 'j-pop', 'kpop': 'k-pop',
    'hip-hop': 'hip hop', 'rock pop': 'pop rock', 'r&b/soul': 'r&b',
}


def track_genres(track):
    """Normalized genre tags for a track, splitting multi-value separators without splitting hyphenated names, with
    tags in other languages or spellings read as the genre they mean (électronique -> electronic)."""
    raw = (track.get('genre') or '').strip().lower()
    if not raw:
        return ()
    parts = [GENRE_ALIASES.get(p.strip(), p.strip()) for p in re.split(r'[;,/]+', raw) if p.strip()]
    return tuple(dict.fromkeys(parts))


@functools.lru_cache(maxsize=256)
def _words_pattern(words):
    """One compiled pattern for whole-word matches of any of the words (None for no words). Cached: a big library asks
    the same few questions millions of times."""
    return re.compile('|'.join(rf'(?<![a-z0-9]){re.escape(word)}(?![a-z0-9])' for word in words)) if words else None


@functools.lru_cache(maxsize=4096)
def _normal_genre(genre):
    return '; '.join(track_genres({'genre': genre}))


def genre_matches(genre, profile):
    genre = _normal_genre(genre)
    exclude = _words_pattern(tuple(profile.get('exclude', ())))
    if exclude and exclude.search(genre):
        return False
    wanted = _words_pattern(tuple(profile['genres']))
    return bool(wanted and wanted.search(genre))


# What a song is about comes from its words, not its genre: a "Soul" tag says nothing about a broken heart.
# A lyric line counts when it holds one of these phrases.
HEARTBREAK_CUES = ('broken heart', 'heartbreak', 'tears', 'cry', 'crying', 'cried', 'goodbye', 'lonely', 'alone',
                   'miss you', 'missing you', 'without you', 'let you go', 'let me go', 'walk away', 'left me', 'leave me',
                   'you left', 'gone', 'hurt', 'hurts', 'pain', 'lost you', 'never again', 'apart', 'forget you',
                   'move on', 'moved on', 'used to love', 'no longer', 'over you', 'get over')
LOVE_CUES = ('love you', 'i love', 'in love', 'my baby', 'darling', 'honey', 'sweetheart', 'kiss', 'hold you', 'hold me',
             'forever', 'together', 'my heart', 'beautiful', 'you and me', 'by my side', 'dance with me', 'need you',
             'want you')
LYRIC_SHARE = 0.15    # share of the lines that must carry the feeling
LYRIC_LINES = 4       # and at least this many lines
# Soft genres: a fast tempo reading on these is usually a slow song counted twice per beat, not an energetic one
SOFT_GENRES = ('ambient', 'acoustic', 'classical', 'folk', 'indie folk', 'singer-songwriter', 'ballad', 'lofi', 'lo-fi',
               'piano', 'new age', 'slowcore', 'soft rock', 'bedroom pop', 'dream pop', 'smooth jazz', 'jazz',
               'cutscenes', 'areas & towns', 'soundtrack', 'bossa nova')
ENERGY_BPM = 125      # a song this fast is energetic even without an energetic genre, unless it is soft or sad
_CUE_RES = {}


def _cue_lines(lines, cues):
    pattern = _CUE_RES.get(cues)
    if pattern is None:
        pattern = _CUE_RES[cues] = re.compile(r'(?<![a-z])(?:' + '|'.join(re.escape(c) for c in cues) + r')(?![a-z])')
    return sum(1 for line in lines if pattern.search(line))


def lyric_feeling(text):
    """'heartbreak', 'love' or 'neutral' from a song's lyrics; None when they cannot tell (too short, or not in a
    language the cues are written in)."""
    text = re.sub(r'\[[^\]]*\]', '', text or '').lower()
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    letters = [c for c in text if c.isalpha()]
    if len(lines) < 8 or sum(c.isascii() for c in letters) < 0.6 * len(letters):
        return None
    sad, love = _cue_lines(lines, HEARTBREAK_CUES), _cue_lines(lines, LOVE_CUES)
    if sad >= LYRIC_LINES and sad >= LYRIC_SHARE * len(lines) and sad >= love:
        return 'heartbreak'
    if love >= LYRIC_LINES and love >= LYRIC_SHARE * len(lines) and love > sad:
        return 'love'
    return 'neutral'


INSTRUMENTAL_GENRES = ('instrumental', 'jazz', 'jazz fusion', 'soundtrack', 'cutscenes', 'areas & towns', 'bosses',
                       'dungeons', 'classical', 'ambient', 'video game music')


def title_feeling(track):
    """'heartbreak' when the title says so (for songs without lyrics), else None. Not for instrumentals: a tune
    called Alone has no words to be sad with. Bracketed version notes (Stand Alone Version) are not the title."""
    if genre_matches(track.get('genre'), {'genres': INSTRUMENTAL_GENRES}):
        return None
    title = re.sub(r'[(\[][^)\]]*[)\]]', '', track.get('title') or '').lower()
    return 'heartbreak' if _cue_lines([title], HEARTBREAK_CUES) else None


GAME_GENRES = ('areas & towns', 'dungeons', 'cutscenes', 'bosses', 'jingles & fanfares')   # the rip's own tags; real soundtracks (Deltarune, Undertale) stay
GAME_FOLDER = re.compile(r'ocarina of time|\((?:game )?rips?\)|in-game sequences', re.I)


def on_disk(path):
    """True while the song file is still there (deleted or moved songs leave every list)."""
    return os.path.isfile(path)


def is_game_rip(track):
    """Music ripped from a game: tagged with a game-music genre, or in a game-rip folder."""
    return bool(genre_matches(track.get('genre'), {'genres': GAME_GENRES})
                or GAME_FOLDER.search(os.path.dirname(track.get('id') or '')))


STEM = re.compile(r'_model_|_\((?:vocals|instrumental|no vocals)\)\s*$|\((?:drums|bass|other|no vocals)\)\s*$', re.I)


def is_stem(track):
    """A part split off a song by a vocal remover (Ultimate Vocal Remover names them ..._model_..._(Vocals))."""
    name = os.path.splitext(os.path.basename(track.get('id') or ''))[0]
    return bool(STEM.search(name) or STEM.search(track.get('title') or ''))


def attach_feelings(tracks, data_dir, known=None):
    """Sets track['feeling'] from the lyrics found so far (lyrics/index.tsv), else from what feelings.py looked up
    (feelings.json, or known when given)."""
    import lyrics
    from datafile import read_json
    index = lyrics.read_index(data_dir)
    if known is None:
        known = read_json(os.path.join(data_dir, 'feelings.json'))
        known = known if isinstance(known, dict) else {}
    for t in tracks:
        key = os.path.normcase(t['id'])
        feeling = None
        found = index.get(key)
        if found:
            try:
                with open(found[1], encoding='utf-8') as f:
                    feeling = lyric_feeling(f.read())
            except OSError:
                pass
        if not feeling and known.get(key) in ('heartbreak', 'love', 'neutral'):
            feeling = known[key]
        if feeling:
            t['feeling'] = feeling


def mood_score(track, mood):
    """0.6 for a matching genre, 0.4 for a tempo in range. A known tempo outside the range rules the mood out.
    Heartbreak and love songs listen to the lyrics first; energetic also takes fast songs that are not soft or sad."""
    profile = MOODS[mood]
    low, high = profile['bpm']
    bpm = track.get('bpm')
    feeling = track.get('feeling') or (title_feeling(track) if mood == 'heartbreak' else None)
    if mood == 'heartbreak' and feeling:
        return 1.0 if feeling == 'heartbreak' else 0.0   # the words decide (tempo readings of ballads often double)
    if mood in ('love_songs', 'romance') and feeling == 'heartbreak':
        return 0.0
    if mood in ('love_songs', 'romance') and feeling != 'love' and \
            genre_matches(track.get('genre'), {'genres': INSTRUMENTAL_GENRES}):
        return 0.0   # jazz/instrumental (The Rainbow Goblins tagged City Pop) counts only when its words are about love
    if mood in ('love_songs', 'romance') and feeling == 'neutral':
        return 0.0   # lyrics we can read that are about something else (a movie theme, a party): not a love song
    if mood == 'love_songs' and feeling == 'love':
        return 1.0 if not bpm or low <= bpm <= high * 1.15 else 0.0
    if mood in ('energetic', 'workout') and re.search(r'acoustic|ballad|piano|unplugged', (track.get('title') or '').lower()):
        return 0.0   # an acoustic version of an energetic song is not energetic
    if bpm and not low <= bpm <= high:
        return 0.0
    genre = 0.6 if genre_matches(track.get('genre'), profile) else 0.0
    if mood in ('energetic', 'workout') and not genre and bpm and bpm >= max(low, ENERGY_BPM)             and feeling != 'heartbreak' and not genre_matches(track.get('genre'), {'genres': SOFT_GENRES})             and not genre_matches(track.get('genre'), {'genres': profile.get('exclude', ())})             and not re.search(r'acoustic|ballad|piano|unplugged', (track.get('title') or '').lower()):
        genre = 0.6 if mood == 'energetic' else 0.0   # fast enough to count, for energetic (a workout wants the genre)
    return genre + (0.4 if bpm else 0.0)


def in_mood(track, mood):
    stored = (track.get('mood') or '').strip().lower()
    return stored == mood if stored else mood_score(track, mood) >= MOOD_THRESHOLD


def _daypart(hour):
    hour = hour % 24
    if 5 <= hour < 12:
        return 'morning'
    if 12 <= hour < 18:
        return 'afternoon'
    if 18 <= hour < 22:
        return 'evening'
    return 'night'


def default_time_moods(hour):
    """Fallback mood order by hour of day before personal play history is learned."""
    hour = hour % 24
    if 5 <= hour < 12:
        return ('calm', 'focus')
    if 12 <= hour < 18:
        return ('energetic', 'focus')
    if 18 <= hour < 22:
        return ('calm', 'late_night')
    return ('late_night', 'calm')


def hourly_mood_profile(tracks, plays, now=None):
    """Learn normalized mood weights per hour (0..23) from plays, blended with time-of-day priors."""
    now = time.time() if now is None else now
    by_id = {t['id']: t for t in tracks}
    pos = [defaultdict(float) for _ in range(24)]
    neg = [defaultdict(float) for _ in range(24)]
    for p in plays:
        track = by_id.get(p['track_id'])
        if not track:
            continue
        w = play_weight(p['listened'], p['duration'])
        if w == 0.0:
            continue
        rec = recency_weight(max(0.0, (now - p['at']) / 86400))
        hour = datetime.datetime.fromtimestamp(p['at']).hour
        moods = [m for m in MOODS if in_mood(track, m)]
        if not moods:
            continue
        for delta, neighbor_w in ((0, 1.0), (-1, HOUR_NEIGHBOR_WEIGHT), (1, HOUR_NEIGHBOR_WEIGHT)):
            h = (hour + delta) % 24
            for mood in moods:
                if w > 0:
                    pos[h][mood] += w * rec * neighbor_w
                else:
                    neg[h][mood] += (-w) * rec * neighbor_w
    profile = {}
    for h in range(24):
        d1, d2 = default_time_moods(h)
        raw = {m: 0.0 for m in MOODS}
        extras = TIME_MOOD_EXTRAS[_daypart(h)]
        for i, mood in enumerate(extras):
            raw[mood] = HOUR_PRIOR_WEIGHT * 0.45 * (len(extras) - 1 - i) / max(1, len(extras) - 1)
        raw[d1] = HOUR_PRIOR_WEIGHT
        raw[d2] = HOUR_PRIOR_WEIGHT * 0.6
        for mood in MOODS:
            raw[mood] = max(0.0, raw[mood] + pos[h][mood] - HOUR_SKIP_DECAY * neg[h][mood])
        peak = max(raw.values()) or 1.0
        profile[h] = {mood: value / peak for mood, value in raw.items()}
    return profile


def cold_start_blend(play_count):
    """Blend weight in [0, 1] toward genre and BPM priors when fewer than COLD_START_PLAYS exist."""
    if play_count >= COLD_START_PLAYS:
        return 0.0
    return max(0.0, 1.0 - play_count / COLD_START_PLAYS)


def bpm_prior(bpm, target_bpm=DEFAULT_BPM_CENTER):
    """Gaussian prior in (0, 1] favoring tempos near target_bpm; neutral 0.5 when BPM is unknown."""
    if not bpm or bpm <= 0:
        return 0.5
    diff = (bpm - target_bpm) / DEFAULT_BPM_SPREAD
    return math.exp(-0.5 * diff * diff)


def bpm_transition_penalty(prev_bpm, next_bpm):
    """Normalized penalty for abrupt BPM jumps when both tracks have known tempos."""
    if not prev_bpm or not next_bpm or prev_bpm <= 0 or next_bpm <= 0:
        return 0.0
    return (abs(next_bpm - prev_bpm) / BPM_TRANSITION_SCALE) * BPM_TRANSITION_WEIGHT


def genre_transition_penalty(prev_track, next_track):
    """Penalty in [0, GENRE_TRANSITION_WEIGHT] when adjacent tracks share few or no genre tags."""
    if not prev_track or not next_track:
        return 0.0
    g1 = set(track_genres(prev_track))
    g2 = set(track_genres(next_track))
    if not g1 or not g2:
        return 0.0
    jaccard = len(g1 & g2) / len(g1 | g2)
    return (1.0 - jaccard) * GENRE_TRANSITION_WEIGHT


def _reserve_slots(target, count, taken=()):
    if count <= 0 or target <= 0:
        return set()
    slots = set()
    step = max(2, target // count)
    pos = step - 1
    while len(slots) < count and pos < target:
        if pos not in taken:
            slots.add(pos)
        pos += step
    for pos in range(target - 1, 0, -1):
        if len(slots) >= count:
            break
        if pos not in taken:
            slots.add(pos)
    return slots


def _sequence_metrics(order, artists, bpms, genres, window=ARTIST_WINDOW):
    violations = 0
    for start in range(len(order)):
        seg = [artists[idx] for idx in order[start:start + window] if artists[idx]]
        violations += len(seg) - len(set(seg))
    cost = 0.0
    last_bpm = bpms[order[0]] if order and bpms[order[0]] > 0 else 0
    for k in range(len(order) - 1):
        a, b = order[k], order[k + 1]
        bpm_b = bpms[b]
        if last_bpm > 0 and bpm_b > 0:
            cost += (abs(bpm_b - last_bpm) / BPM_TRANSITION_SCALE) * BPM_TRANSITION_WEIGHT
        elif last_bpm > 0 and bpm_b <= 0:
            cost += 0.04
        if bpm_b > 0:
            last_bpm = bpm_b
        g1, g2 = genres[a], genres[b]
        if g1 and g2:
            cost += (1.0 - len(g1 & g2) / len(g1 | g2)) * GENRE_TRANSITION_WEIGHT
    return violations, cost


def _smooth_order(picked_ids, by_id, window=ARTIST_WINDOW):
    """Reorders picked_ids[1:] to reduce adjacent tempo/genre jumps without introducing artist-window clashes."""
    n = len(picked_ids)
    if n < 3:
        return picked_ids
    artists = [spread_key(by_id[tid]) for tid in picked_ids]
    bpms = [by_id[tid].get('bpm') or 0 for tid in picked_ids]
    genres = [set(track_genres(by_id[tid])) for tid in picked_ids]
    pair_genre = [[0.0] * n for _ in range(n)]
    pair_bpm = [[0.0] * n for _ in range(n)]
    for a in range(n):
        ga, ba = genres[a], bpms[a]
        for b in range(a + 1, n):
            gb, bb = genres[b], bpms[b]
            if ga and gb:
                gc = (1.0 - len(ga & gb) / len(ga | gb)) * GENRE_TRANSITION_WEIGHT
                pair_genre[a][b] = pair_genre[b][a] = gc
            if ba > 0 and bb > 0:
                bc = (abs(bb - ba) / BPM_TRANSITION_SCALE) * BPM_TRANSITION_WEIGHT
                pair_bpm[a][b] = pair_bpm[b][a] = bc

    all_have_bpm = all(b > 0 for b in bpms)

    def window_ok_around(cand, lo, hi, max_viol):
        if max_viol == 0:
            for s in range(max(0, lo - window + 1), min(n, hi + 1)):
                seen = set()
                for idx in cand[s:s + window]:
                    a = artists[idx]
                    if a:
                        if a in seen:
                            return False
                        seen.add(a)
            return True
        return _sequence_metrics(cand, artists, bpms, genres, window)[0] <= max_viol

    order = list(range(n))
    base_viol, base_cost = _sequence_metrics(order, artists, bpms, genres, window)

    # Try greedy nearest-neighbor starting from index 0; adopt if it keeps artist-window violations <= baseline
    greedy = [0]
    remaining = list(range(1, n))
    rem_counts = Counter(artists[idx] for idx in remaining if artists[idx])
    recent = [artists[0]]
    last_b = 0 if bpms[0] > 0 else -1
    while remaining:
        recent_win = set(recent[-(window - 1):]) if window > 1 else set()
        eligible = [idx for idx in remaining if not artists[idx] or artists[idx] not in recent_win] or remaining
        must = [idx for idx in eligible if artists[idx] and rem_counts[artists[idx]] * window >= len(remaining)]
        pool = must or eligible
        prev = greedy[-1]
        nxt = min(
            pool,
            key=lambda idx: (
                (pair_bpm[last_b][idx] if last_b >= 0 and bpms[idx] > 0 else (0.04 if last_b >= 0 else 0.0))
                + pair_genre[prev][idx]
            ),
        )
        greedy.append(nxt)
        remaining.remove(nxt)
        if artists[nxt]:
            rem_counts[artists[nxt]] -= 1
        recent.append(artists[nxt])
        if bpms[nxt] > 0:
            last_b = nxt
    g_viol, g_cost = _sequence_metrics(greedy, artists, bpms, genres, window)
    if g_viol <= base_viol and g_cost < base_cost - 1e-9:
        order, base_viol, base_cost = greedy, g_viol, g_cost

    for _ in range(2):
        improved = False
        for i in range(1, n):
            for j in range(i + 1, n):
                if all_have_bpm:
                    a0, a1, a2 = order[i - 1], order[i], order[i + 1] if i + 1 < n else None
                    b0, b1, b2 = order[j - 1], order[j], order[j + 1] if j + 1 < n else None
                    if j == i + 1:
                        before = pair_bpm[a0][a1] + pair_genre[a0][a1] + (pair_bpm[a1][b1] + pair_genre[a1][b1]) + (pair_bpm[b1][b2] + pair_genre[b1][b2] if b2 is not None else 0.0)
                        after = pair_bpm[a0][b1] + pair_genre[a0][b1] + (pair_bpm[b1][a1] + pair_genre[b1][a1]) + (pair_bpm[a1][b2] + pair_genre[a1][b2] if b2 is not None else 0.0)
                    else:
                        before = (pair_bpm[a0][a1] + pair_genre[a0][a1] + pair_bpm[a1][a2] + pair_genre[a1][a2]
                                  + pair_bpm[b0][b1] + pair_genre[b0][b1] + (pair_bpm[b1][b2] + pair_genre[b1][b2] if b2 is not None else 0.0))
                        after = (pair_bpm[a0][b1] + pair_genre[a0][b1] + pair_bpm[b1][a2] + pair_genre[b1][a2]
                                 + pair_bpm[b0][a1] + pair_genre[b0][a1] + (pair_bpm[a1][b2] + pair_genre[a1][b2] if b2 is not None else 0.0))
                    if after >= before - 1e-9:
                        continue
                    cand = order[:]
                    cand[i], cand[j] = cand[j], cand[i]
                    if window_ok_around(cand, i, j, base_viol):
                        order = cand
                        base_cost += after - before
                        improved = True
                else:
                    cand = order[:]
                    cand[i], cand[j] = cand[j], cand[i]
                    if not window_ok_around(cand, i, j, base_viol):
                        continue
                    _, cost = _sequence_metrics(cand, artists, bpms, genres, window)
                    if cost < base_cost - 1e-9:
                        order, base_cost = cand, cost
                        improved = True
        if not improved:
            break
    return [picked_ids[idx] for idx in order]


def artist_key(track):
    """The primary credited artist, compared without case, stray spaces or a bracketed note such as a native-script name."""
    name = (track.get('artist') or '').split(';')[0]
    return (' '.join(_BRACKETED.sub(' ', name).split()) or name.strip()).lower()


def spread_key(track):
    """Who a song counts as when spreading a list across artists: its artist, else (untagged rips) its album without
    variant notes in brackets, so a 500-song game rip with no artist counts as one artist, not as none."""
    artist = artist_key(track)
    if artist:
        return artist
    album = re.sub(r'\s*[(\[][^)\]]*[)\]]', '', (track.get('album') or '').lower()).strip(' -')
    return 'album:' + album if album else ''


_BRACKETED = re.compile(r'[(\[][^)\]]*[)\]]')
_STRIP_PUNCT = re.compile(r"['\u2019.]")
_SEP_PUNCT = re.compile(r'[-/]+')
_NON_WORD = re.compile(r'[\W_]+')
_FIRST_ARTIST_SPLIT = re.compile(r'[;&,]|\bfeat\.?(?=\s|$)', re.I)


def _normalize_text(text):
    cleaned = _STRIP_PUNCT.sub('', text.lower())
    cleaned = _SEP_PUNCT.sub(' ', cleaned)
    return _NON_WORD.sub(' ', cleaned).strip()


def song_key(track):
    """Canonical (title, first_artist) key for matching duplicate copies of a song, or None when untitled."""
    raw_title = (track.get('title') or '').strip()
    if not raw_title:
        return None
    title = _normalize_text(_BRACKETED.sub(' ', raw_title)) or _normalize_text(raw_title)
    if not title:
        return None
    raw_artist = (track.get('artist') or '').strip()
    first = _FIRST_ARTIST_SPLIT.split(raw_artist, maxsplit=1)[0]
    artist = _normalize_text(first) or _normalize_text(raw_artist)
    return (title, artist)


def track_preference(track, play_counts=None):
    """Preference order among copies of the same song: liked, then most played, then FLAC."""
    rating = track.get('rating')
    liked = 1 if (rating is not None and rating >= 4) else (-1 if (rating is not None and rating < 3) else 0)
    rating_val = float(rating) if (rating is not None and rating >= 4) else 0.0
    plays = (play_counts or {}).get(track.get('id'), 0)
    flac = 1 if os.path.splitext(track.get('id') or '')[1].lower() == '.flac' else 0
    return (liked, rating_val, plays, flac)


def dedupe_tracks(tracks, play_counts=None):
    """Keep at most one track per song_key, preferring liked, then most played, then FLAC."""
    best = {}
    out = []
    for t in tracks:
        key = song_key(t)
        if not key:
            out.append(t)
            continue
        if key not in best:
            best[key] = (len(out), t)
            out.append(t)
        else:
            idx, prev = best[key]
            if track_preference(t, play_counts) > track_preference(prev, play_counts):
                best[key] = (idx, t)
                out[idx] = t
    return out


def time_of_day(hour):
    hour = hour % 24
    if 5 <= hour < 12:
        return 'morning'
    if 12 <= hour < 18:
        return 'afternoon'
    if 18 <= hour < 22:
        return 'evening'
    return 'late night'


def select_diverse_candidate(candidates, used, recent_artists, artist_counts, artist_cap, last_bpm, score_fn,
                             allow_cap_overflow=True, last_track=None):
    """Select highest-scoring unused candidate honoring artist cap, 4-song spacing, and smooth tempo/genre."""
    unused = [t for t in candidates if t['id'] not in used]
    if not unused:
        return None
    remaining_by_artist = Counter(spread_key(t) for t in unused if spread_key(t))
    gaps = (ARTIST_WINDOW, ARTIST_WINDOW - 1, 2, 1, 0)
    cap_modes = (True, False) if allow_cap_overflow else (True,)
    for enforce_cap in cap_modes:
        for gap in gaps:
            window = set(recent_artists[-gap:]) if gap > 0 else set()
            eligible = []
            for track in unused:
                artist = spread_key(track)
                if artist:
                    if enforce_cap and artist_counts[artist] >= artist_cap:
                        continue
                    if artist in window:
                        continue
                eligible.append(track)
            if eligible:
                def rank_key(track):
                    artist = spread_key(track)
                    if not artist:
                        share = 0.0
                    else:
                        budget = min(artist_cap, artist_counts[artist] + remaining_by_artist[artist])
                        share = artist_counts[artist] / max(1, budget)
                    return (
                        score_fn(track)
                        - bpm_transition_penalty(last_bpm, track.get('bpm'))
                        - genre_transition_penalty(last_track, track)
                        - ARTIST_REPEAT_PENALTY * share
                    )

                return max(eligible, key=rank_key)
    return None


def browsing_skips(plays):
    """Positions in plays of the skips made while browsing: a short play started within BROWSE_GAP
    seconds of another short play. Skipping through five songs to find one is not five verdicts."""
    ordered = sorted(range(len(plays)), key=lambda i: plays[i]['at'])
    short = lambda i: plays[i]['listened'] < STREAM_SECONDS  # noqa: E731
    browsing = set()
    for a, b in zip(ordered, ordered[1:]):
        if short(a) and short(b) and plays[b]['at'] - plays[a]['at'] <= BROWSE_GAP:
            browsing.update((a, b))
    return browsing


def track_affinities(tracks, plays, now, weights_out=None, streaks_out=None, recent_out=None):
    sums = defaultdict(float)
    by_track = defaultdict(list)
    browsing = browsing_skips(plays)
    last_full = {}
    last_play = {}
    previous = None
    # Two files of one song share their plays: what you heard counts for the song, whichever copy was open
    by_id = {t['id']: t for t in tracks}
    groups = {}

    def song(tid):
        if tid not in groups:
            groups[tid] = (song_key(by_id[tid]) if tid in by_id else None) or tid
        return groups[tid]

    order = sorted(range(len(plays)), key=lambda n: plays[n]['at'])

    def flicked(k):
        """A browsing skip made among other songs; skipping one song over and over is not flicking."""
        i = order[k]
        return i in browsing and any(
            0 <= n < len(order) and plays[order[n]]['track_id'] != plays[i]['track_id'] and order[n] in browsing
            and abs(plays[order[n]]['at'] - plays[i]['at']) <= BROWSE_GAP
            for n in (k - 1, k + 1))

    for k, i in enumerate(order):
        p = plays[i]
        g = song(p['track_id'])
        age_days = max(0.0, (now - p['at']) / 86400)
        base = play_weight(p['listened'], p['duration'])
        weight = base * recency_weight(age_days)
        if base == 1.0:
            came = last_full.get(g)
            if came is not None and p['at'] - came <= REPLAY_DAYS * 86400:
                weight *= 1.0 + REPLAY_BONUS
            last_full[g] = p['at']
        if base > 0 and previous is not None and previous in browsing and p['at'] - plays[previous]['at'] <= BROWSE_GAP:
            weight *= 1.0 + CAUGHT_BONUS
        previous = i
        last_play[g] = max(last_play.get(g, 0), p['at'])
        browsed = i in browsing and weight < 0
        sums[g] += weight * (BROWSE_SKIP_FACTOR if browsed else 1.0)
        if not (browsed and flicked(k)):   # a skip made while flicking through songs is not a verdict, so it never starts a cooldown
            by_track[g].append(p)
    affinities = {}
    counted = set()
    for t in tracks:
        tid = t['id']
        g = song(tid)
        total = sums.get(g)
        rating = t.get('rating')
        if total is None and rating is None:
            continue
        # The cap shrinks as the song goes unplayed, so a favorite you left alone for months stops sitting at the top
        ceiling = PLAY_CAP * 0.5 ** (max(0.0, now - last_play.get(g, now)) / 86400 / HALF_LIFE_DAYS)
        play_part = max(-PLAY_CAP, min(total or 0.0, ceiling))
        rating_part = (rating - 3) * RATING_WEIGHT if rating is not None else 0.0
        raw = play_part + rating_part
        aff = math.tanh(raw / 2)
        streaked = skip_streak_active(by_track.get(g, ()), now)
        if aff > 0 and streaked:
            aff *= SKIP_STREAK_FACTOR
        affinities[tid] = aff
        if weights_out is not None:
            weights_out[tid] = max(1.0, abs(raw))
        if streaks_out is not None and streaked:
            streaks_out.add(tid)
        if recent_out is not None and g not in counted:   # once per song, so a second copy does not double an artist's depth
            counted.add(g)
            recent_out[tid] = max(-PLAY_CAP, min(total or 0.0, PLAY_CAP))
    return affinities


def listening_minutes(tracks, plays, now):
    """Minutes actually heard per artist over the last LISTEN_DAYS: a long listen counts for more than a skip."""
    artists = {t['id']: artist_key(t) for t in tracks if t.get('artist')}
    heard = defaultdict(float)
    for p in plays:
        name = artists.get(p['track_id'])
        if name and 0 <= now - p['at'] <= LISTEN_DAYS * 86400:
            seconds = max(0.0, p['listened'])
            heard[name] += (min(seconds, p['duration']) if p['duration'] > 0 else seconds) / 60
    return heard


def artist_affinities(tracks, affinities, evidence, recent, heard=None):
    """Average of the artist's songs, plus a depth bonus for listening across many songs, so an artist you play
    all week is not pulled down by the songs you have not played yet. Dislikes stay as the plain average."""
    mean = group_affinities(tracks, affinities, 'artist', evidence)
    depth = defaultdict(float)
    for t in tracks:
        if t['id'] in recent and t.get('artist'):
            depth[artist_key(t)] += recent[t['id']]
    scores = {name: aff if aff <= 0 else (1.0 - 0.6 * ARTIST_DEPTH_WEIGHT) * aff + ARTIST_DEPTH_WEIGHT * math.tanh(max(depth[name], 0.0) / ARTIST_DEPTH_K)
              for name, aff in mean.items()}
    for name, aff in scores.items():   # time spent this week lifts an artist you already like, never one you skip
        if aff > 0 and heard and heard.get(name):
            scores[name] = aff + LISTEN_BOOST_WEIGHT * math.tanh(heard[name] / LISTEN_BOOST_MINUTES) * (1.0 - aff)
    return scores


def group_affinities(tracks, affinities, key, weights=None):
    sums, totals = defaultdict(float), defaultdict(float)
    for t in tracks:
        tid = t['id']
        if tid not in affinities or not t.get(key):
            continue
        w = weights.get(tid, 1.0) if weights is not None else 1.0
        names = track_genres(t) if key == 'genre' else ((artist_key(t),) if key == 'artist' else (t[key].strip().lower(),))
        for name in names:
            sums[name] += affinities[tid] * w
            totals[name] += w
    return {name: sums[name] / totals[name] for name in sums if totals[name] > 0}


class Taste:
    def __init__(self, store, now=None):
        # Game rips (the Ocarina of Time folders) stay in Your songs but out of every made list: moods, Daily Mixes, DJ
        path = getattr(store, 'path', ':memory:')
        real = bool(path and path != ':memory:')   # the user's library (tests use made-up paths in memory)
        self.tracks = [t for t in store.tracks() if not is_game_rip(t) and not is_stem(t)
                       and (not real or on_disk(t['id']))]
        if path and path != ':memory:':
            attach_feelings(self.tracks, os.path.dirname(path))
        now = time.time() if now is None else now
        self.now = now
        self.plays = store.plays()
        evidence = {}
        self.skip_streaked = set()
        recent = {}
        self.track = track_affinities(self.tracks, self.plays, now, evidence, self.skip_streaked, recent)
        self.artist = artist_affinities(self.tracks, self.track, evidence, recent, listening_minutes(self.tracks, self.plays, now))
        self.genre = group_affinities(self.tracks, self.track, 'genre', evidence)
        self.play_counts = Counter(p['track_id'] for p in self.plays)
        self.hour_moods = hourly_mood_profile(self.tracks, self.plays, now)
        self.genre_priors, self.preferred_bpm, self.hour_bpm = self._build_priors()

    def _build_priors(self):
        by_id = {t['id']: t for t in self.tracks}
        genre_counts = Counter()
        for t in self.tracks:
            for g in track_genres(t):
                genre_counts[g] += 1
        max_count = max(genre_counts.values()) if genre_counts else 1
        genre_priors = {g: math.log1p(c) / math.log1p(max_count) for g, c in genre_counts.items()}

        bpm_sum, bpm_w = 0.0, 0.0
        hbpm_sum, hbpm_w = [0.0] * 24, [0.0] * 24
        for p in self.plays:
            t = by_id.get(p['track_id'])
            if not t or not (t.get('bpm') and t['bpm'] > 0):
                continue
            w = play_weight(p['listened'], p['duration'])
            if w <= 0:
                continue
            rec = recency_weight(max(0.0, (self.now - p['at']) / 86400))
            bpm_sum += t['bpm'] * w * rec
            bpm_w += w * rec
            hour = datetime.datetime.fromtimestamp(p['at']).hour
            for delta, nw in ((0, 1.0), (-1, HOUR_NEIGHBOR_WEIGHT), (1, HOUR_NEIGHBOR_WEIGHT)):
                hh = (hour + delta) % 24
                hbpm_sum[hh] += t['bpm'] * w * rec * nw
                hbpm_w[hh] += w * rec * nw
        for t in self.tracks:
            if (t.get('rating') or 0) >= 5 and t.get('bpm') and t['bpm'] > 0:
                bpm_sum += t['bpm'] * 2.0
                bpm_w += 2.0
        preferred_bpm = bpm_sum / bpm_w if bpm_w > 0 else None
        hour_bpm = {h: (hbpm_sum[h] / hbpm_w[h] if hbpm_w[h] > 0 else None) for h in range(24)}
        return genre_priors, preferred_bpm, hour_bpm

    def artist_affinity(self, t):
        return self.artist.get(artist_key(t), 0.0)

    def genre_affinity(self, t):
        genres = track_genres(t)
        if not genres:
            return 0.0
        return sum(self.genre.get(g, 0.0) for g in genres) / len(genres)

    def is_track_disliked(self, t):
        rating = t.get('rating')
        return self.track.get(t['id'], 0.0) < 0.0 or (rating is not None and rating < 3)

    def is_group_disliked(self, t):
        if self.artist_affinity(t) < 0.0:
            return True
        return any(self.genre.get(g, 0.0) < 0.0 for g in track_genres(t))

    def is_explore_candidate(self, t, max_plays=EXPLORE_MAX_PLAYS):
        if self.play_counts.get(t['id'], 0) > max_plays:
            return False
        if self.is_track_disliked(t) or self.is_group_disliked(t):
            return False
        a_aff = self.artist_affinity(t)
        return a_aff > 0.0 or any(self.genre.get(g, 0.0) > 0.0 for g in track_genres(t))

    def is_discoverable(self, t):
        return t['id'] not in self.track and self.is_explore_candidate(t, max_plays=0)

    def is_fav_candidate(self, t):
        if self.is_track_disliked(t) or self.track.get(t['id'], 0.0) <= 0.0:
            return False
        return (t.get('rating') or 0) >= 4 or self.play_counts.get(t['id'], 0) >= 2

    def moods_for_hour(self, hour):
        profile = self.hour_moods[hour % 24]
        defaults = {m: i for i, m in enumerate(default_time_moods(hour))}
        return tuple(sorted(MOODS, key=lambda m: (-profile[m], defaults.get(m, len(MOODS)))))

    def cold_start_prior(self, t, hour=None):
        genres = track_genres(t)
        genre_prior = max(
            (max(self.genre.get(g, 0.0), 0.5 * self.genre_priors.get(g, 0.0)) for g in genres),
            default=0.0,
        )
        target_bpm = (self.hour_bpm[hour % 24] if hour is not None else None) or self.preferred_bpm
        if target_bpm is None and hour is not None:
            low, high = MOODS[self.moods_for_hour(hour)[0]]['bpm']
            target_bpm = (low + high) / 2.0
        target_bpm = target_bpm or DEFAULT_BPM_CENTER
        return 0.5 * genre_prior + 0.5 * bpm_prior(t.get('bpm'), target_bpm)

    def effective_noise(self):
        blend = cold_start_blend(len(self.plays))
        return NOISE * max(COLD_START_MIN_NOISE / NOISE, 1.0 - blend)

    def score(self, t, hour=None):
        tid = t['id']
        t_aff = self.track.get(tid, 0.0)
        a_aff = self.artist_affinity(t)
        g_aff = self.genre_affinity(t)
        total = WEIGHTS['track'] * t_aff + WEIGHTS['artist'] * a_aff + WEIGHTS['genre'] * g_aff
        if tid not in self.track:
            total += EXPLORE_BONUS
        if (t.get('rating') or 0) >= 5 and t_aff > 0.0 and tid not in self.skip_streaked:
            total += LIKE_BONUS
        if hour is not None and not self.is_track_disliked(t):
            profile = self.hour_moods[hour % 24]
            mood_w = max((profile[m] for m in MOODS if in_mood(t, m)), default=0.0)
            total += HOUR_MOOD_WEIGHT * mood_w
        blend = cold_start_blend(len(self.plays))
        if blend > 0.0 and not self.is_track_disliked(t) and not self.is_group_disliked(t):
            total += blend * COLD_START_PRIOR_WEIGHT * self.cold_start_prior(t, hour=hour)
        return total

    def generate(self, mood, size, rng=None, hour=None, skip=None):
        """A cohesive mood mix: songs in the mood, max 3 per artist once enough artists fit, ~40% liked/often-played."""
        pool = dedupe_tracks([t for t in self.tracks if in_mood(t, mood) and not (skip and skip(t))], self.play_counts)
        genre_weights = Counter()
        for t in pool:
            for g in track_genres(t):
                genre_weights[g] += max(0.1, 1.0 + self.genre.get(g, 0.0))
        top_bonuses = {g: bonus for (g, _), bonus in zip(genre_weights.most_common(4), (0.15, 0.10, 0.06, 0.03))}
        low, high = MOODS[mood]['bpm']
        extra = {}
        for t in pool:
            bonus = max((top_bonuses.get(g, 0.0) for g in track_genres(t)), default=0.0)
            bpm = t.get('bpm')
            if bpm and low <= bpm <= high:
                bonus += 0.08
            if bonus:
                extra[t['id']] = bonus

        keys = Counter(spread_key(t) for t in pool)
        top = max(keys.values(), default=0)
        # Strict with enough artists, or when one artist or rip owns most of a big pool (it would fill the whole mix);
        # a tiny library still fills its mixes
        strict = len(keys) >= STRICT_CAP_ARTISTS or (len(pool) > size and top > len(pool) / 2)
        return self.pick(
            pool, size, rng, hour=hour, strict_cap=strict,
            artist_cap=MOOD_ARTIST_CAP, reserve_favs=True, extra_scores=extra,
        )

    def pick(self, candidates, size, rng=None, hour=None, reserve_explore=True, strict_cap=False,
             artist_cap=None, reserve_favs=False, extra_scores=None, smooth=True, explore_ratio=EXPLORE_RATIO):
        """Up to size of the candidates, best first, spread across artists. strict_cap: never let one artist go over
        the cap, even if the list comes out shorter (a Daily Mix of one artist is no mix)."""
        rng = rng or random.Random()
        candidates = dedupe_tracks(candidates, self.play_counts)
        target = min(size, len(candidates))
        if target <= 0:
            return []
        sigma = self.effective_noise()
        extra = extra_scores or {}
        scores = {t['id']: self.score(t, hour=hour) + extra.get(t['id'], 0.0) + rng.gauss(0, sigma) for t in candidates}
        explore_cands = [t for t in candidates if self.is_explore_candidate(t)] if reserve_explore else []
        explore_ids = {t['id'] for t in explore_cands}
        explore_target = round(target * explore_ratio) if explore_cands else 0
        explore_slots = _reserve_slots(target, explore_target)

        fav_cands = [t for t in candidates if self.is_fav_candidate(t) and t['id'] not in explore_ids] if reserve_favs else []
        if reserve_favs and len(fav_cands) < round(target * FAV_RATIO):
            seen_fav = {t['id'] for t in fav_cands}
            fav_cands.extend(
                t for t in candidates
                if t['id'] not in seen_fav and t['id'] not in explore_ids
                and not self.is_track_disliked(t) and self.track.get(t['id'], 0.0) > 0.0
            )
        fav_ids = {t['id'] for t in fav_cands}
        fav_target = min(target - len(explore_slots), round(target * FAV_RATIO)) if fav_cands else 0
        fav_slots = _reserve_slots(target, fav_target, taken=explore_slots)

        core_pool = [t for t in candidates if not self.is_track_disliked(t) and not self.is_group_disliked(t)]
        neutral_fallback = [t for t in candidates if not self.is_track_disliked(t)]
        disliked_last = [t for t in candidates if self.is_track_disliked(t)]

        # A strict cap allows at least two songs an artist, so a small pool of a few artists still makes a short list
        cap = max(1, artist_cap) if artist_cap is not None else max(2 if strict_cap else 1, int(target * ARTIST_CAP_RATIO))
        core_picked, disliked_picked = [], []
        used, recent_artists, artist_counts = set(), [], defaultdict(int)
        last_bpm, last_track, explored, faved = None, None, 0, 0

        for step in range(target):
            want_explore = step in explore_slots and explored < explore_target
            want_fav = step in fav_slots and faved < fav_target
            if want_explore:
                pools = (explore_cands, core_pool, neutral_fallback, disliked_last)
            elif want_fav:
                pools = (fav_cands, core_pool, neutral_fallback, disliked_last)
            else:
                pools = (core_pool, neutral_fallback, disliked_last)
            chosen = None
            for allow_overflow in ((False,) if strict_cap else (False, True)):
                for pool in pools:
                    chosen = select_diverse_candidate(
                        pool, used, recent_artists, artist_counts, cap, last_bpm,
                        lambda t: scores[t['id']], allow_cap_overflow=allow_overflow, last_track=last_track,
                    )
                    if chosen is not None:
                        break
                if chosen is not None:
                    break
            if chosen is None:
                break
            if self.is_track_disliked(chosen):
                disliked_picked.append(chosen['id'])
            else:
                core_picked.append(chosen['id'])
            used.add(chosen['id'])
            artist = spread_key(chosen)
            recent_artists.append(artist)
            if artist:
                artist_counts[artist] += 1
            if chosen.get('bpm') and chosen['bpm'] > 0:
                last_bpm = chosen['bpm']
            last_track = chosen
            if chosen['id'] in explore_ids:
                explored += 1
            if chosen['id'] in fav_ids:
                faved += 1
        if smooth and len(core_picked) >= 3:
            by_id = {t['id']: t for t in candidates}
            core_picked = _smooth_order(core_picked, by_id)
        return core_picked + disliked_picked
