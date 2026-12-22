import datetime
import math
import os
import shutil
import sys
import time

import ai
from datafile import online, read_json, write_json, write_text
import djlines
import personal
import djcache
import djfacts
import musicfacts
import djset
import export
import library
import sync
import taste
import tts as tts_api
from store import Store

SETTINGS_FILE = 'dj.json'
STATE_FILE = 'dj_state.json'
SESSIONS_FILE = 'dj_sessions.json'
LINE_FILE = 'dj_line.json'
NEXT_FILE = 'dj_next.json'
OFF_FILE = 'dj_off'
SET_FILE = 'dj_set'
READY_FILE = 'dj_ready'
HOME_FILE = 'home.tsv'
VOICE_FILE = tts_api.VOICE_FILE
INTRO_WAIT_SECONDS = 15   # how long a song's intro may be waited for while the voice is still making it
DEFAULT_SETTINGS = {'enabled': True, 'every': 3, 'min_gap_seconds': 90, 'voice': tts_api.DEFAULT_VOICE}
TALK_CYCLE, TALK_SLOTS = 5, (0, 2)   # set positions 0, 2, 5, 7, 10, 12...: a line every 2 or 3 songs
RECENT_LIMIT = 90        # three whole sets
SESSION_RECENT_ADD = 30  # a set's first songs, the ones likely heard, so the next sets pick others
SET_SIZE = 150           # about ten hours: the DJ stops at the end of its set, so the set is long


def _is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def _is_int(value):
    return isinstance(value, int) and not isinstance(value, bool)


def load_settings(data_dir):
    raw = read_json(os.path.join(data_dir, SETTINGS_FILE))
    enabled = raw.get('enabled') if isinstance(raw.get('enabled'), bool) else DEFAULT_SETTINGS['enabled']
    every = raw.get('every')
    if not (_is_int(every) and every >= 1):
        every = DEFAULT_SETTINGS['every']
    gap = raw.get('min_gap_seconds')
    if not (_is_number(gap) and gap >= 0):
        gap = DEFAULT_SETTINGS['min_gap_seconds']
    voice = raw.get('voice')
    voice = voice.strip() if isinstance(voice, str) and voice.strip() else DEFAULT_SETTINGS['voice']
    return {'enabled': enabled, 'every': every, 'min_gap_seconds': gap, 'voice': voice}


def load_state(data_dir):
    raw = read_json(os.path.join(data_dir, STATE_FILE))
    count = raw.get('count')
    if not (_is_int(count) and count >= 0):
        count = 0
    last_spoken = raw.get('last_spoken')
    if not _is_number(last_spoken):
        last_spoken = None
    return {'count': count, 'last_spoken': last_spoken}


def next_line_id(data_dir):
    prev = read_json(os.path.join(data_dir, LINE_FILE)).get('id')
    return prev + 1 if _is_int(prev) and prev >= 0 else 1


def uses_model():
    """The DJ speaks from its own line bank (djlines) unless MIDNIGHT_DJ_WRITER=model asks the line-writing model."""
    return os.environ.get('MIDNIGHT_DJ_WRITER', '').lower() == 'model'


def make_line(client, history, previous, upcoming, hour, now, tracks=None, world=None):
    """The DJ line for the upcoming song, from the line bank or (when asked) the model. With the library's tracks,
    about one link in three is a fun tease from a true fact about the song (djfacts); world is musicfacts.load()."""
    if uses_model():
        if client is None:
            return ''
        return ai.dj_line(client, previous, upcoming, track_mood(upcoming), time_of_day(hour),
                          history.note(upcoming['id'])).strip()
    seed = '%s|%d' % (upcoming['id'], int(now // 86400))
    if previous is None:
        seed += '|%d' % int(now)  # the session opening differs every time, even with the same first song on the same day
    weekday = datetime.datetime.fromtimestamp(now).weekday()
    tease = None
    if previous is not None and tracks and djfacts.chance(seed):
        known = musicfacts.known(None, upcoming, world) if world else None
        tease = djfacts.tease(upcoming, history, tracks, seed, known)
    return djlines.ready_line(previous, upcoming, time_of_day(hour), history.kind(upcoming['id']), seed, weekday,
                              tease)


def track_mood(track):
    return next((m for m in taste.MOODS if taste.in_mood(track, m)), 'neutral')


time_of_day = taste.time_of_day


def _find_track(tracks, by_case, path):
    if not path:
        return None
    return tracks.get(path) or by_case.get(os.path.normcase(path))


def previous_track(store, tracks, path, prev_path=None, by_case=None):
    by_case = {os.path.normcase(k): v for k, v in tracks.items()} if by_case is None else by_case
    target_case = os.path.normcase(path)
    if prev_path:
        if os.path.normcase(prev_path) == target_case:
            return None
        found = _find_track(tracks, by_case, prev_path)
        if found is not None:
            return found
    for play in sorted(reversed(store.plays()), key=lambda p: p['at'], reverse=True):
        if os.path.normcase(play['track_id']) != target_case and play['track_id'] in tracks:
            return tracks[play['track_id']]
    return None


def run(store, data_dir, path, client, now=None, hour=None, prev=None, tts=None):
    """Decides whether the AI DJ speaks for the upcoming song and writes dj_line.json (and optional WAV) when it does."""
    if os.path.exists(os.path.join(data_dir, OFF_FILE)):
        return None
    settings = load_settings(data_dir)
    if not settings['enabled']:
        return None
    tracks = {t['id']: t for t in store.tracks()}
    by_case = {os.path.normcase(k): v for k, v in tracks.items()}
    upcoming = _find_track(tracks, by_case, path)
    if upcoming is None:
        return None

    now = time.time() if now is None else now
    hour = datetime.datetime.now().hour if hour is None else hour
    state = load_state(data_dir)
    count = state['count'] + 1
    last_spoken = state['last_spoken']

    line = None
    in_set = os.path.exists(os.path.join(data_dir, SET_FILE))
    # The set's first song, asked for without a previous song, is the start of a session: it always gets the opening
    # (the recorded one when ready), never an intro cached for that song as a link from another song
    first = first_dj_track(data_dir) if in_set and not prev else None
    starting = bool(first) and os.path.normcase(first) == os.path.normcase(path)
    if starting:
        opening = take_opening(data_dir, now)
        if opening:
            write_json(os.path.join(data_dir, STATE_FILE), {'count': count, 'last_spoken': now})
            write_next(data_dir, path)
            return opening['text']
    set_song = in_set   # dj_next.json follows every song of the set, the quiet ones too (they announce the next intro)
    if in_set and not talks_on(export.current_dj_set(os.path.join(data_dir, HOME_FILE)), path):
        in_set = False   # a song between the DJ's lines: no intro in a set (the every/min-gap rules below still apply)
        due = False
    else:
        due = (count - 1) % settings['every'] == 0
    gap_ok = last_spoken is None or now - last_spoken >= settings['min_gap_seconds']
    wants_intro = (in_set or (due and gap_ok)) and not starting
    cached = djcache.take(data_dir, path) if wants_intro else None
    if wants_intro and not cached:
        # Skipping ahead right after the opening finds the voice still busy with this very intro: wait for it
        cached = djcache.wait_for(data_dir, path, INTRO_WAIT_SECONDS)
    if cached:
        line = cached['text']
        write_json(os.path.join(data_dir, LINE_FILE), {'id': next_line_id(data_dir), 'text': line, 'path': path,
                                                       'at': now, 'audio': cached['audio']})
        last_spoken = now
    elif (in_set or (due and gap_ok)) and (client is not None or not uses_model()):
        previous = None if starting else previous_track(store, tracks, path, prev, by_case)
        reply = make_line(client, personal.History(store.plays(), now), previous, upcoming, hour, now,
                          list(tracks.values()), musicfacts.load(data_dir))
        if reply:
            line = reply
            entry = {'id': next_line_id(data_dir), 'text': line, 'path': path, 'at': now}
            if tts is not None:
                try:
                    audio = tts(line, os.path.join(data_dir, VOICE_FILE), settings['voice'])
                except (ai.AiError, OSError):
                    audio = None
                if audio:
                    entry['audio'] = audio
            write_json(os.path.join(data_dir, LINE_FILE), entry)
            last_spoken = now

    write_json(os.path.join(data_dir, STATE_FILE), {'count': count, 'last_spoken': last_spoken})
    if set_song:
        write_next(data_dir, path)
    return line


def talks_on(order, path):
    """True for the set songs Midnight introduces: the first (the opening), then every second or third song (the gaps
    alternate 2, 3), so he is a host between songs rather than a voice on every one, and each line has a few songs'
    time to be recorded. A song that is not in the planned set (the list is unknown or changed) is introduced as
    before."""
    keys = [os.path.normcase(p) for p in order]
    key = os.path.normcase(path)
    if key not in keys:
        return True
    return keys.index(key) % TALK_CYCLE in TALK_SLOTS


def song_before(order, path):
    """The song just before path in the set, or None (the one the intro links from)."""
    keys = [os.path.normcase(p) for p in order]
    key = os.path.normcase(path)
    i = keys.index(key) if key in keys else -1
    return order[i - 1] if i > 0 else None


def first_dj_track(data_dir):
    """Path of the first song in the DJ list of home.tsv, or None."""
    order = export.current_dj_set(os.path.join(data_dir, HOME_FILE))
    return order[0] if order else None


def _load_sessions(data_dir):
    raw = read_json(os.path.join(data_dir, SESSIONS_FILE))
    session = raw.get('session')
    if not (_is_int(session) and session >= 0):
        session = 0
    raw_recent = raw.get('recent')
    recent = [p for p in raw_recent if isinstance(p, str) and p] if isinstance(raw_recent, list) else []
    return session, recent


def _replace_dj_block(home_path, dj_lines):
    try:
        with open(home_path, encoding='utf-8', newline='') as f:
            existing = f.readlines()
    except OSError:
        existing = []
    eol = '\r\n' if any(line.endswith('\r\n') for line in existing) else '\n'
    block = [line + eol for line in dj_lines]
    start = end = None
    for i, line in enumerate(existing):
        fields = line.rstrip('\r\n').split('\t')
        if fields and fields[0] == 'P':
            if start is not None:
                end = i
                break
            if len(fields) >= 3 and fields[1] == 'DJ' and fields[2] == 'dj':
                start = i
    if start is None:
        updated = block + existing
    else:
        if end is None:
            end = len(existing)
        updated = existing[:start] + block + existing[end:]
    write_text(home_path, ''.join(updated))


def fresh_set(store, data_dir, now=None, hour=None):
    """Builds a new DJ set avoiding recent sessions, replaces the DJ block in home.tsv, and prunes stale cache entries."""
    session, recent = _load_sessions(data_dir)
    session += 1
    roots = library.read_roots(data_dir)
    if now is None:
        picked = djset.build(store, size=SET_SIZE, session=session, avoid=recent, roots=roots, hour=hour)
    else:
        today = datetime.date.fromtimestamp(now)
        effective_hour = datetime.datetime.fromtimestamp(now).hour if hour is None else hour
        picked = djset.build(store, size=SET_SIZE, today=today, now=now, hour=effective_hour,
                             session=session, avoid=recent, roots=roots)
    if not picked:
        return []

    by_id = {t['id']: t for t in store.tracks()}
    dj_tracks = [export.view(by_id[i]) for i in picked if i in by_id]
    if not dj_tracks:
        return []
    dj_lines = list(export.lines([{'name': 'DJ', 'kind': 'dj', 'tracks': dj_tracks}]))
    _replace_dj_block(os.path.join(data_dir, HOME_FILE), dj_lines)

    # in a small library the memory stays short, or every song would count as recent and nothing would change
    updated_recent = (recent + picked[:min(SESSION_RECENT_ADD, len(by_id) // 3)])[-min(RECENT_LIMIT, len(by_id) // 2):]
    write_json(os.path.join(data_dir, SESSIONS_FILE), {'session': session, 'recent': updated_recent})
    djcache.keep_only(data_dir, picked)
    return picked


def prefetch(store, data_dir, client, after_path, speak=None, hour=None, limit=None, while_off=False):
    """Makes intros for the songs that follow after_path in the DJ list, up to the cache limit (or `limit` new ones),
    one at a time. Only the local voice is used (never the cloud fallback), only one prefetcher runs at once, and it
    stops as soon as the DJ is turned off (unless while_off: the next session's first intros are made right after
    the DJ is turned off) or the local voice is not ready. Returns how many intros it made."""
    off = os.path.join(data_dir, OFF_FILE)
    is_off = (lambda: False) if while_off else (lambda: os.path.exists(off))
    if (client is None and uses_model()) or is_off():
        return 0
    if not djcache.acquire_lock(data_dir):
        return 0
    made = 0
    try:
        djcache.prune_spent_audio(data_dir)
        order = export.current_dj_set(os.path.join(data_dir, HOME_FILE))
        tracks = {t['id']: t for t in store.tracks()}
        library = list(tracks.values())
        world = musicfacts.load(data_dir)
        by_case = {os.path.normcase(k): v for k, v in tracks.items()}
        hour = datetime.datetime.now().hour if hour is None else hour
        # The voice shuts down soon after its last line (to free the graphics card), so the first intro waits for it
        # to load again instead of giving up, or the ready intros would run out after a few songs
        speak = speak or (lambda text, out: _wait_for_local_voice(text, out, None, PREFETCH_VOICE_WAIT))
        history = personal.History(store.plays(), time.time())
        previous_path = after_path
        # The set's first song is only ever introduced by the opening, so no link intro is made for it
        window = [p for p in djcache.upcoming(order, after_path)
                  if os.path.normcase(p) != os.path.normcase(order[0]) and talks_on(order, p)]
        # Only the next songs count: intros for songs already passed, skipped or no longer in the list would fill the
        # cache and stop it from making the very next intros, so a quick skip would find nothing ready
        djcache.keep_only(data_dir, window)
        for path in window:
            if is_off() or (limit is not None and made >= limit):
                break
            if djcache.get(data_dir, path):
                continue
            upcoming = _find_track(tracks, by_case, path)
            if upcoming is None:
                continue
            previous = _find_track(tracks, by_case, song_before(order, path) or previous_path)
            text = make_line(client, history, previous, upcoming, hour, history.now, library, world)
            if not text:
                continue
            try:
                audio = speak(text, djcache.audio_file(data_dir, path))
            except (ai.AiError, OSError):
                audio = None
            if not audio:
                break
            djcache.put(data_dir, path, text, audio)
            made += 1
            if made == 1 and not while_off:      # while off, the opening still has to take the next line id
                write_next(data_dir, after_path)
    finally:
        djcache.release_lock(data_dir)
    return made


def write_next(data_dir, after_path):
    """Leaves the ready intro for the song after after_path in dj_next.json, so the plugin can start the DJ the moment
    that song begins instead of waiting for this script. Its id is the one the next dj_line will get, so the plugin
    never speaks the same intro twice. Removed when there is no ready intro."""
    target = os.path.join(data_dir, NEXT_FILE)
    upcoming = djcache.upcoming(export.current_dj_set(os.path.join(data_dir, HOME_FILE)), after_path, 1)
    entry = djcache.get(data_dir, upcoming[0]) if upcoming else None
    if not entry:
        try:
            os.unlink(target)
        except OSError:
            pass
        return None
    note = {'id': next_line_id(data_dir), 'text': entry['text'], 'path': upcoming[0], 'audio': entry['audio']}
    write_json(target, note)
    return note


def spawn_prefetch(after_path):
    """Starts a hidden background prefetcher for the songs after after_path and returns at once."""
    import subprocess
    flags = (getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'DETACHED_PROCESS', 0)
             | getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    try:
        subprocess.Popen([sys.executable, os.path.abspath(__file__), '--prefetch', after_path],
                         cwd=os.path.dirname(os.path.abspath(__file__)), stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=flags)
    except OSError:
        pass


PREFETCH_VOICE_WAIT = 180.0  # seconds a prefetcher waits for the local voice to (re)start before giving up
LEARN_AHEAD = 20             # songs ahead in the DJ list whose artist and song facts are looked up
LEARN_SECONDS = 600
LEARN_LOCK_STALE = LEARN_SECONDS + 300


def learn_ahead(store, data_dir, after_path, learn=None):
    """Looks up facts (musicfacts) for the next songs in the DJ list that are not known yet, so later intros can
    tease them. One learner at a time; a lock older than LEARN_LOCK_STALE was left by a process that died."""
    if not online():
        return 0
    lock = os.path.join(data_dir, musicfacts.LOCK)
    started = read_json(lock).get('at')
    if _is_number(started) and time.time() - started < LEARN_LOCK_STALE:
        return 0
    write_json(lock, {'at': time.time()})
    try:
        tracks = {t['id']: t for t in store.tracks()}
        by_case = {os.path.normcase(k): v for k, v in tracks.items()}
        songs = [t for t in (_find_track(tracks, by_case, p)
                             for p in djcache.upcoming(export.current_dj_set(os.path.join(data_dir, HOME_FILE)),
                                                       after_path, LEARN_AHEAD)) if t]
        return (learn or musicfacts.learn)(data_dir, songs, budget_seconds=LEARN_SECONDS)
    finally:
        try:
            os.unlink(lock)
        except OSError:
            pass

# The next session's opening, recorded when the DJ is turned off or Midnight closes, so pressing DJ speaks at once
OPENING_FILE = 'dj_opening.json'
# the listener's own welcome: when this file is in the data folder it opens every session, and no opening is generated
INTRO_FILE = 'dj_intro.wav'
INTRO_TEXT = ("Welcome back. It's Midnight, your personal DJ. Yes, I'm AI, but I still have those grooves. Think of "
              "this as your own little radio station, built around what you actually listen to. Without further ado, "
              "let's get into it.")
OPENING_AUDIO = 'dj_opening.wav'
PREPARE_LOCK = 'dj_preparing'
OPENING_STOCK = 3               # intros recorded with the opening, for the set's next songs
OPENING_MAX_AGE = 8 * 3600      # an older set was picked for another time of day: make a new one instead
PREPARE_WAIT = 150.0            # how long starting the DJ waits for an opening that is being recorded right now


def _opening_ready(data_dir, now):
    """The recorded opening, when it is for the first song of the current DJ list, its audio exists and it is recent."""
    entry = read_json(os.path.join(data_dir, OPENING_FILE))
    first = first_dj_track(data_dir)
    if not (first and entry.get('path') and entry.get('text') and entry.get('audio') and _is_number(entry.get('at'))):
        return None
    if os.path.normcase(entry['path']) != os.path.normcase(first) or not os.path.exists(entry['audio']):
        return None
    return entry if 0 <= now - entry['at'] < OPENING_MAX_AGE else None


def prepare_opening(store, data_dir, client, now=None, speak=None, hour=None):
    """Picks the next DJ set and records its opening ahead of time (dj_opening.json + dj_opening.wav). Keeps a still
    valid opening instead of making a new one. Returns the opening entry, or None when nothing could be recorded."""
    now = time.time() if now is None else now
    if not load_settings(data_dir)['enabled'] or (client is None and uses_model()):
        return None
    ready = _opening_ready(data_dir, now)
    if ready:
        return ready
    lock = os.path.join(data_dir, PREPARE_LOCK)
    write_json(lock, {'at': now})
    try:
        if not fresh_set(store, data_dir, hour=hour):
            return None
        path = first_dj_track(data_dir)
        tracks = {t['id']: t for t in store.tracks()}
        upcoming = _find_track(tracks, {os.path.normcase(k): v for k, v in tracks.items()}, path)
        if upcoming is None:
            return None
        hour = datetime.datetime.now().hour if hour is None else hour
        intro = os.path.join(data_dir, INTRO_FILE)
        if os.path.exists(intro):
            entry = {'path': path, 'text': INTRO_TEXT, 'audio': intro, 'at': now}
            write_json(os.path.join(data_dir, OPENING_FILE), entry)
            return entry
        text = make_line(client, personal.History(store.plays(), now), None, upcoming, hour, now)
        if not text:
            return None
        speak = speak or (lambda text, out: _wait_for_local_voice(text, out, None, PREFETCH_VOICE_WAIT))
        try:
            audio = speak(text, os.path.join(data_dir, OPENING_AUDIO))
        except (ai.AiError, OSError):
            audio = None
        if not audio:
            return None
        entry = {'path': path, 'text': text, 'audio': audio, 'at': now}
        write_json(os.path.join(data_dir, OPENING_FILE), entry)
        return entry
    finally:
        try:
            os.unlink(lock)
        except OSError:
            pass


def wait_for_prepare(data_dir, wait=PREPARE_WAIT):
    """Waits while an opening is being recorded right now (the DJ was turned off and on again quickly)."""
    lock = os.path.join(data_dir, PREPARE_LOCK)
    deadline = time.time() + wait
    while os.path.exists(lock) and time.time() < deadline:
        started = read_json(lock).get('at')
        if not _is_number(started) or time.time() - started > PREPARE_WAIT + PREFETCH_VOICE_WAIT:
            break                                    # left behind by a process that died
        time.sleep(2)


def take_opening(data_dir, now=None):
    """Starts the session with the recorded opening: it becomes the DJ line at once (its audio copied to the line's
    voice file) and is used up. Returns the line entry, or None when there is no usable recorded opening."""
    now = time.time() if now is None else now
    ready = _opening_ready(data_dir, now)
    if not ready:
        return None
    voice_path = os.path.join(data_dir, VOICE_FILE)
    try:
        shutil.copyfile(ready['audio'], voice_path)
    except OSError:
        return None
    entry = {'id': next_line_id(data_dir), 'text': ready['text'], 'path': ready['path'], 'at': now, 'audio': voice_path}
    write_json(os.path.join(data_dir, LINE_FILE), entry)
    try:
        os.unlink(os.path.join(data_dir, OPENING_FILE))
    except OSError:
        pass
    return entry


def _wait_for_local_voice(text, out_path, voice, wait=120.0):
    deadline = time.time() + wait
    while True:
        done = tts_api.synthesize_local(text, out_path)
        if done or time.time() >= deadline:
            return done
        time.sleep(3)


def prewarm(store, data_dir, client, tts=None, now=None, hour=None):
    """Prepares the intro for the first song of the DJ list ahead of time, so starting the DJ speaks at once.
    Returns the line entry, or None when there is nothing to prepare."""
    path = first_dj_track(data_dir)
    if not path or (client is None and uses_model()):
        return None
    existing = read_json(os.path.join(data_dir, LINE_FILE))
    if existing.get('path') and os.path.normcase(existing['path']) == os.path.normcase(path)             and existing.get('audio') and os.path.exists(existing['audio']):
        return existing
    tracks = {t['id']: t for t in store.tracks()}
    by_case = {os.path.normcase(k): v for k, v in tracks.items()}
    upcoming = _find_track(tracks, by_case, path)
    if upcoming is None:
        return None
    intro = os.path.join(data_dir, INTRO_FILE)
    if os.path.exists(intro):
        voice_path = os.path.join(data_dir, VOICE_FILE)
        shutil.copyfile(intro, voice_path)
        entry = {'id': next_line_id(data_dir), 'text': INTRO_TEXT, 'path': path,
                 'at': time.time() if now is None else now, 'audio': voice_path}
        write_json(os.path.join(data_dir, LINE_FILE), entry)
        return entry
    hour = datetime.datetime.now().hour if hour is None else hour
    when = time.time() if now is None else now
    text = make_line(client, personal.History(store.plays(), when), None, upcoming, hour, when)
    if not text:
        return None
    entry = {'id': next_line_id(data_dir), 'text': text, 'path': path, 'at': time.time() if now is None else now}
    speak = tts or _wait_for_local_voice
    try:
        audio = speak(text, os.path.join(data_dir, VOICE_FILE), load_settings(data_dir)['voice'])
    except (ai.AiError, OSError):
        audio = None
    if audio:
        entry['audio'] = audio
    write_json(os.path.join(data_dir, LINE_FILE), entry)
    return entry


def _parse_args(argv):
    path, prev = None, None
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg == '--prev' and i + 1 < len(argv):
            prev = argv[i + 1]
            i += 2
        elif arg.startswith('--prev='):
            prev = arg.split('=', 1)[1]
            i += 1
        elif path is None:
            path = arg
            i += 1
        else:
            i += 1
    return path, prev


def main():
    if '--release' in sys.argv[1:]:
        # The DJ was turned off or Midnight is closing: record the next session's opening and the intros of its first
        # songs (so skipping right after pressing DJ still finds one ready), then the voice frees the graphics card on
        # its own shortly after its last line
        folder = sync.data_dir()
        # Marked at once, so turning the DJ straight back on waits for this opening instead of racing it
        write_json(os.path.join(folder, PREPARE_LOCK), {'at': time.time()})
        ai.unload_local_model()
        store = Store(os.path.join(folder, 'taste.db'))
        try:
            client = ai.Client.from_env()
            made = prepare_opening(store, folder, client)
            if made:
                prefetch(store, folder, client, made['path'], limit=OPENING_STOCK, while_off=True)
        except Exception:
            made = None
        finally:
            store.close()
            try:
                os.unlink(os.path.join(folder, PREPARE_LOCK))
            except OSError:
                pass
        if not made:
            tts_api.stop_local_server()
        return
    if '--prewarm' in sys.argv[1:]:
        folder = sync.data_dir()
        os.makedirs(folder, exist_ok=True)
        store = Store(os.path.join(folder, 'taste.db'))
        try:
            wait_for_prepare(folder)
            client = ai.Client.from_env()
            if not take_opening(folder):    # no recorded opening: pick a set and record it now (slow)
                fresh_set(store, folder)
                prewarm(store, folder, client)
            write_json(os.path.join(folder, READY_FILE), {'at': time.time()})
            first = first_dj_track(folder)
            if first:
                write_next(folder, first)          # an intro recorded with the opening is ready for the second song
                prefetch(store, folder, client, first)
        finally:
            store.close()
            if not os.path.exists(os.path.join(folder, READY_FILE)):
                write_json(os.path.join(folder, READY_FILE), {'at': time.time()})
        return
    if '--prefetch' in sys.argv[1:]:
        args = sys.argv[1:]
        after = args[args.index('--prefetch') + 1] if args.index('--prefetch') + 1 < len(args) else None
        folder = sync.data_dir()
        store = Store(os.path.join(folder, 'taste.db'))
        try:
            if after:
                prefetch(store, folder, ai.Client.from_env(), after)
                if not os.path.exists(os.path.join(folder, OFF_FILE)):
                    learn_ahead(store, folder, after)     # after the intros, so it never delays them
        finally:
            store.close()
        return
    path, prev = _parse_args(sys.argv[1:])
    if not path:
        return
    folder = sync.data_dir()
    os.makedirs(folder, exist_ok=True)
    store = Store(os.path.join(folder, 'taste.db'))
    try:
        run(store, folder, path, ai.Client.from_env(), prev=prev, tts=tts_api.synthesize)
    finally:
        store.close()
    if os.path.exists(os.path.join(folder, SET_FILE)) and not os.environ.get('MIDNIGHT_DJ_NO_PREFETCH'):
        spawn_prefetch(path)


if __name__ == '__main__':
    main()
