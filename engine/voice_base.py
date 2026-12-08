"""The shared DJ voice server: voice settings (voice.json), the finished sound (pace, pauses, radio chain,
loudness), the session-opening breath, the Whisper word check, and the local HTTP server with idle shutdown.

Each voice model (voxcpm_server.py, turbo_server.py, sesame_server.py) subclasses BaseVoice and only supplies
generate(). Listens on 127.0.0.1 only."""
import io
import json
import os
import re
import sys
import time
import wave
import socket
from http.server import BaseHTTPRequestHandler, HTTPServer

# The voice models are already downloaded: use them as they are instead of asking Hugging Face for updates at every
# start (which printed an "unauthenticated requests" token warning and sent a request each time). Set HF_HUB_OFFLINE=0
# to let a fresh install download them. Set before transformers or huggingface_hub are imported.
os.environ.setdefault('HF_HUB_OFFLINE', '1')
os.environ.setdefault('TRANSFORMERS_OFFLINE', '1')
os.environ.setdefault('HF_HUB_DISABLE_TELEMETRY', '1')


class ExclusiveServer(HTTPServer):
    """Binds the port for this process only. Python's default allows address reuse, which on Windows lets a second
    voice server bind the same port and load another full copy of the model instead of exiting."""
    allow_reuse_address = False

    def server_bind(self):
        if hasattr(socket, 'SO_EXCLUSIVEADDRUSE'):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()

    def handle_error(self, request, client_address):
        # A caller that hangs up before the reply (a health check timing out, the plugin closing) is normal, not a fault.
        if isinstance(sys.exc_info()[1], ConnectionError):
            return
        super().handle_error(request, client_address)

PORT = int(os.environ.get('MIDNIGHT_TTS_PORT', '8765'))
IDLE_EXIT_DJ_OFF = 120
IDLE_EXIT = 600
POLL_SECONDS = 5   # also how soon a parked voice hands the graphics card back after PARK_AFTER
HERE = os.path.dirname(os.path.abspath(__file__))
REFS = ((os.path.join(HERE, 'dj_voice_ref_1.wav'), 'Sometimes a fresh beginning needs a little pushing.'),
        (os.path.join(HERE, 'dj_voice_ref_2.wav'), "Up next, Come On, Let's Go, by Tyler, The Creator. Let's see where that takes us."))
RATE = 24000
PAUSE_FLOOR = 0.01
CUE = re.compile(r'\b(coming up next|playing next|up next|next up|next on the radio|on deck)\b', re.IGNORECASE)

# Every dial in voice.json: (default, lowest, highest). An int default keeps the dial whole-numbered.
DIALS = {
    # How the voice records (changing one records the line again)
    'seed': (1234, 0, 10 ** 6),
    'temperature': (0.7, 0.2, 1.2),           # Sesame only
    'depth_temperature': (0.6, 0.2, 1.2),     # Sesame only
    'top_k': (40, 5, 100),                    # Sesame only
    'frames_per_word': (8, 5, 14),            # Sesame only
    'turbo_temperature': (0.8, 0.3, 1.3),     # Turbo only
    'end_trick': (1, 0, 1),                   # Turbo: say "Enjoy." and cut it, so the name ends falling
    'clear_takes': (1, 0, 1),                 # listen with Whisper and retake a misheard line
    # How a line is split into takes
    'one_take': (0, 0, 1),
    'tease_pause': (1.5, 0.3, 4.0),
    'closing_pause': (0.8, 0.2, 3.0),
    'intro_split': (0, 0, 1),
    'intro_pause': (0.4, 0.0, 1.5),           # the breath after the opening's greeting
    'intro_gap': (0.45, 0.1, 1.5),
    # The finished sound (changing one replays at once)
    'pace': (1.0, 0.8, 1.1),
    'max_pause': (0.3, 0.1, 1.5),
    'loudness': (0.08, 0.03, 0.2),
    'warmth': (3.0, 0.0, 6.0),
    'compression': (2.5, 1.0, 4.0),
    'presence': (0.0, 0.0, 8.0),
    'drive': (0.0, 0.0, 1.0),
}
DEFAULTS = {name: default for name, (default, _low, _high) in DIALS.items()}
LIMITS = {name: (low, high) for name, (_default, low, high) in DIALS.items()}
MAX_PAUSE, TARGET_RMS = DEFAULTS['max_pause'], DEFAULTS['loudness']
WARMTH_DB, COMPRESSION = DEFAULTS['warmth'], DEFAULTS['compression']


def settings_path():
    folder = os.environ.get('MIDNIGHT_DIR') or os.path.join(os.environ.get('APPDATA', HERE), 'Midnight')
    return os.path.join(folder, 'voice.json')


def load_settings():
    """The voice dials from voice.json in the data folder, read on every line so edits apply at once.
    Missing, broken or out-of-range values fall back to the defaults (or are clamped)."""
    values = dict(DEFAULTS)
    try:
        with open(settings_path(), encoding='utf-8') as f:
            data = json.load(f)
    except (OSError, ValueError):
        return values
    if isinstance(data, dict):
        for key, (low, high) in LIMITS.items():
            value = data.get(key)
            if isinstance(value, (int, float)) and not isinstance(value, bool):
                values[key] = type(DEFAULTS[key])(min(max(value, low), high))
    return values


def save_settings(values):
    """Writes voice.json (used by both tuners); the voice reads it on its next line."""
    path = settings_path()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    temp = path + '.tmp'
    with open(temp, 'w', encoding='utf-8') as f:
        json.dump(values, f, indent=1)
    os.replace(temp, path)


def tighten_pauses(samples, max_pause=None):
    """Shortens every silence inside a spoken part longer than a breath to MAX_PAUSE seconds."""
    import numpy as np
    n = len(samples)
    if n == 0:
        return samples
    quiet = np.abs(samples) < PAUSE_FLOOR
    edges = np.flatnonzero(np.diff(np.concatenate(([False], quiet, [False])).astype(np.int8)))
    limit = int(RATE * (MAX_PAUSE if max_pause is None else max_pause))
    drop = np.zeros(n, dtype=bool)
    for start, end in zip(edges[::2], edges[1::2]):
        if end - start > limit and start > 0 and end < n:
            drop[start + limit:end] = True
    return samples[~drop]


def _peak(out, freq, gain_db, q):
    """One peaking EQ band (RBJ biquad)."""
    import numpy as np
    from scipy.signal import lfilter
    a_gain = 10 ** (gain_db / 40.0)
    w0 = 2 * np.pi * freq / RATE
    alpha = np.sin(w0) / (2 * q)
    b = [1 + alpha * a_gain, -2 * np.cos(w0), 1 - alpha * a_gain]
    a = [1 + alpha / a_gain, -2 * np.cos(w0), 1 - alpha / a_gain]
    return lfilter(np.array(b) / a[0], np.array(a) / a[0], out)


def broadcast(samples, warmth_db=WARMTH_DB, ratio=COMPRESSION, presence_db=0.0, drive=0.0):
    """The radio chain: a gentle low-mid lift around 200 Hz for close-to-the-mic warmth, then soft compression so
    quiet and loud words sit closer together. The radio-host extras (0 = off):
    - presence_db: cleans out rumble below 80 Hz, trims boxiness at 450 Hz and lifts 3.5 kHz, so the voice sits
      forward and clear like a broadcast mic;
    - drive: a touch of warm tape-like saturation after the compressor (0..1).
    warmth 0, ratio 1, presence 0 and drive 0 leave the voice untouched."""
    import numpy as np
    from scipy.signal import butter, lfilter
    out = np.asarray(samples, dtype=np.float64)
    if len(out) == 0:
        return np.asarray(samples, dtype=np.float32)
    if presence_db > 0:
        b, a = butter(2, 80.0 / (RATE / 2), 'highpass')
        out = lfilter(b, a, out)
        out = _peak(out, 450.0, -presence_db * 0.5, 1.0)
        out = _peak(out, 3500.0, presence_db, 0.8)
    if warmth_db > 0:
        out = _peak(out, 200.0, warmth_db, 0.9)
    if ratio > 1.0:
        smooth = 1.0 - np.exp(-1.0 / (0.03 * RATE))
        power = lfilter([smooth], [1, -(1 - smooth)], out * out)
        level_db = 10 * np.log10(np.maximum(power, 1e-10))
        threshold = np.percentile(level_db[power > 1e-7], 50) if np.any(power > 1e-7) else 0.0
        over = np.maximum(level_db - threshold, 0.0)
        out = out * 10 ** (-over * (1 - 1 / ratio) / 20.0)
    if drive > 0:
        peak = float(np.max(np.abs(out))) or 1.0
        k = 1.0 + 4.0 * drive
        out = np.tanh(out / peak * k) / np.tanh(k) * peak
    return out.astype(np.float32)


def soften_edges(samples, fade_in=0.015, fade_out=0.03):
    """Tiny fades at both ends of a part so the parts join without clicks."""
    import numpy as np
    n = len(samples)
    a, b = min(int(RATE * fade_in), n // 2), min(int(RATE * fade_out), n // 2)
    out = samples.copy()
    if a:
        out[:a] *= np.linspace(0.0, 1.0, a, dtype=np.float32)
    if b:
        out[n - b:] *= np.linspace(1.0, 0.0, b, dtype=np.float32)
    return out


def match_loudness(samples, target=None):
    """Brings every part to the same average loudness so no part sounds louder or softer than another."""
    import numpy as np
    rms = float(np.sqrt(np.mean(np.square(samples)))) if len(samples) else 0.0
    if rms < 1e-4:
        return samples
    return np.clip(samples * ((TARGET_RMS if target is None else target) / rms), -0.98, 0.98).astype(np.float32)


SENTENCE_END = re.compile(r'(?<![A-Z])(?<!\bMr\.)(?<!\bMrs\.)(?<!\bMs\.)(?<!\bDr\.)(?<!\bSt\.)(?<!\bvs\.)(?<!\bft\.)(?<=[.!?])\s+(?=[A-Z])')


def split_parts(text):
    """(tease, announcement, closing): the sentences before the next-cue, the cue sentence, and what follows it.
    A missing part is None. A line without a cue is one announcement, and a one or two word lead-in joins the announcement."""
    sentences = [x.strip() for x in SENTENCE_END.split(text.strip()) if x.strip()]
    at = next((i for i, x in enumerate(sentences) if CUE.search(x)), None)
    if at is None:
        return None, text.strip(), None
    tease = ' '.join(sentences[:at])
    announce = sentences[at]
    if tease and len(tease.split()) < 3:
        announce, tease = tease + ' ' + announce, None
    return tease or None, announce, ' '.join(sentences[at + 1:]) or None


def to_wav(samples):
    import numpy as np
    pcm = (np.clip(samples, -1, 1) * 32767).astype('<i2').tobytes()
    buf = io.BytesIO()
    with wave.open(buf, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm)
    return buf.getvalue()


WARMUP_TEXT = 'A quiet warm-up line before the first song.'


class BaseVoice:
    """A voice model: subclasses set it up in __init__ and implement generate(text, previous, cfg, warmup),
    the raw recording of one part. speak() turns a whole line into the finished WAV."""
    def part(self, text, previous=None, cfg=None, warmup=False):
        """One spoken part, finished with the sound dials."""
        cfg = cfg or DEFAULTS
        return finish(self.generate(text, previous, cfg, warmup), cfg)

    def recorded(self, text, previous, cfg):
        """The raw recording of a part, reused when the text, the part before it and the voice dials are unchanged, so
        moving a sound dial (pauses, loudness, warmth, compression) replays at once instead of recording again."""
        key = (text, previous[0] if previous else None, previous_key(previous), voice_key(cfg))
        cache = self.__dict__.setdefault('takes', {})
        if key in cache:
            cache[key] = cache.pop(key)
            return cache[key]
        raw = self.generate(text, None if previous is None else (previous[0], finish(previous[1], DEFAULTS)), cfg)
        cache[key] = raw
        while len(cache) > TAKES_KEPT:
            cache.pop(next(iter(cache)))
        return raw

    def speak(self, text):
        import numpy as np
        cfg = load_settings()
        text = pronounce(text)
        tease, announce, closing = split_parts(text)
        parts = [(tease, cfg['tease_pause']), (announce, cfg['closing_pause'] if closing else 0.0), (closing, 0.0)]
        if cfg['one_take'] >= 0.5:
            # The whole line in one breath: the voice keeps its own rhythm and its own short pause before the song
            parts = [(text, 0.0)]
        introduction = intro_parts(text, cfg)
        if introduction:
            parts = introduction
        pieces, previous = [], None
        for number, (part_text, gap) in enumerate(parts):
            if not part_text:
                continue
            raw = self.recorded(part_text, previous, cfg)
            done = finish(raw, cfg)
            if introduction and len(introduction) == 1:
                done = lengthen_pause_near(done, greeting_end(part_text), cfg['intro_pause'])
            pieces.append(done)
            if gap:
                pieces.append(np.zeros(int(RATE * gap), dtype=np.float32))
            previous = (part_text, raw)
        # A short silent tail, so the last word (the artist's name) always finishes before the player ends the clip
        pieces.append(np.zeros(int(RATE * TAIL_SECONDS), dtype=np.float32))
        return to_wav(np.concatenate(pieces))


# Names the voice says wrong, spelled the way they sound. Only the voice sees these; the caption keeps the real name.
# The list ships in engine/pronounce.json; the user's own pronounce.json in the data folder adds to it or overrides it.
PRONOUNCE_FILE = os.path.join(HERE, 'pronounce.json')


def _read_words(path):
    try:
        with open(path, encoding='utf-8') as f:
            data = json.load(f)
    except (OSError, ValueError):
        return {}
    if not isinstance(data, dict):
        return {}
    return {str(k): str(v) for k, v in data.items() if not str(k).startswith('_') and str(k).strip() and str(v).strip()}


def pronunciations():
    words = _read_words(PRONOUNCE_FILE)
    words.update(_read_words(os.path.join(os.path.dirname(settings_path()), 'pronounce.json')))
    return words


def pronounce(text):
    """The line with hard names respelled for the voice, matched as whole words."""
    for written, said in sorted(pronunciations().items(), key=lambda kv: -len(kv[0])):
        # A name that ends in a period (H.E.R.) at the end of a sentence keeps the sentence's own period
        text = re.sub(r'(?<![\w.])' + re.escape(written) + r'(?![\w])',
                      lambda m, s=said, w=written: s + ('.' if w.endswith('.') and not s.endswith('.') and m.end() == len(m.string) else ''),
                      text)
    return text


# The line that follows every session greeting; the same as djlines.AI_LINE (a test checks).
AI_LINE = "Yes, I'm AI — but I still have those grooves."


def intro_parts(text, cfg):
    """[(part, pause after)] for a session opening (a short greeting ending in "personal DJ." followed by AI_LINE),
    or None for any other line.
    - intro_split off (the default): one take, so it flows like one person talking (separate takes sound doubled);
      speak() then widens the pause after the greeting to a short breath (lengthen_pause_near);
    - intro_split on: greeting, AI line and the rest as three separate takes."""
    at = text.find(AI_LINE)
    first = text[:at].strip() if at > 0 else ''
    if not first.endswith('personal DJ.') or len(first.split()) > 9:
        return None
    rest = text[at + len(AI_LINE):].strip()
    if cfg['intro_split'] >= 0.5:
        return [(first, cfg['intro_pause']), (AI_LINE, cfg['intro_gap'] if rest else 0.0), (rest or None, 0.0)]
    return [(text, 0.0)]


def greeting_end(text):
    """Where the greeting ends in an opening, as a share of its words (0..1), or None when it is not an opening."""
    at = text.find(AI_LINE)
    if at <= 0:
        return None
    return len(text[:at].split()) / max(1, len(text.split()))


def lengthen_pause_near(samples, fraction, target, rate=RATE):
    """Makes the natural pause closest to `fraction` of the take (the end of the greeting) at least `target` seconds long
    by adding silence inside it; the words and their intonation are untouched. Returns the samples as they are when
    there is no clear pause near there or it is already long enough."""
    import numpy as np
    frame = int(rate * 0.01)
    count = len(samples) // frame
    if count < 50 or target <= 0:
        return samples
    level = np.sqrt(np.mean(np.square(samples[:count * frame]).reshape(count, frame), axis=1))
    quiet = level < 0.12 * np.percentile(level, 90)
    runs, i = [], 0
    while i < count:
        if quiet[i]:
            start = i
            while i < count and quiet[i]:
                i += 1
            if start > 0 and i < count - 5 and i - start >= 8:
                runs.append((start, i - start))
        else:
            i += 1
    want = fraction * count
    near = [r for r in runs if abs(r[0] + r[1] / 2 - want) <= 0.15 * count]
    if not near:
        return samples
    start, run = min(near, key=lambda r: abs(r[0] + r[1] / 2 - want))
    missing = int(rate * target) - run * frame
    if missing <= 0:
        return samples
    at = (start + run // 2) * frame
    return np.concatenate([samples[:at], np.zeros(missing, dtype=samples.dtype), samples[at:]])


TAKES_KEPT = 24
TAIL_SECONDS = 0.25
VOICE_DIALS = ('seed', 'temperature', 'depth_temperature', 'top_k', 'frames_per_word', 'turbo_temperature', 'end_trick', 'clear_takes')
TURBO_DIALS = ('turbo_temperature', 'seed')  # the voice dials Chatterbox-Turbo listens to


def voice_key(cfg):
    """The dials that change the recording itself. The rest only shape the finished sound."""
    return tuple(cfg[k] for k in VOICE_DIALS)


def previous_key(previous):
    return None if previous is None else (len(previous[1]), float(previous[1][:4096].sum()))


CONTRACTIONS = (("i'm", 'i am'), ('im', 'i am'), ("you're", 'you are'), ("it's", 'it is'), ("that's", 'that is'),
                ("don't", 'do not'), ("can't", 'can not'), ("we're", 'we are'), ("they're", 'they are'), ("i've", 'i have'),
                ("i'll", 'i will'), ("let's", 'let us'))
WORD_MATCH = 0.75


def _spoken_words(text):
    """The words of a line for comparing with what was heard: lowercase, contractions written out (Whisper may write either),
    hyphenated words joined (Toe-toe -> toetoe), dashes and punctuation dropped."""
    text = text.lower().replace('’', "'").replace('—', ' ').replace('-', '')
    for short, full in CONTRACTIONS:
        text = re.sub(r"\b" + re.escape(short) + r"\b", full, text)
    return re.findall(r"[a-z0-9]+(?:'[a-z]+)?", text)


def clarity(wanted, heard):
    """How closely what Whisper heard matches the words meant, 0..1: the share of words found in order, where a close
    spelling counts (Toe-toe for Toto) but a different word does not ("groups" for "grooves"). One wrong word in a short
    line scores below CLEAR_ENOUGH."""
    import difflib
    a, b = _spoken_words(wanted), _spoken_words(heard)
    if not a or not b:
        return 0.0
    close = lambda x, y: x == y or difflib.SequenceMatcher(None, x, y).ratio() >= WORD_MATCH
    best = [[0] * (len(b) + 1) for _ in range(len(a) + 1)]
    for i in range(1, len(a) + 1):
        for j in range(1, len(b) + 1):
            best[i][j] = best[i - 1][j - 1] + 1 if close(a[i - 1], b[j - 1]) else max(best[i - 1][j], best[i][j - 1])
    return 2.0 * best[len(a)][len(b)] / (len(a) + len(b))


CLEAR_ENOUGH = 0.95
TRICK_WORD = 'Enjoy.'
TRICK_MIN_GAP = 0.10


def trim_extra_sentence(samples, rate=RATE, min_gap=TRICK_MIN_GAP):
    """Cuts the extra "Enjoy." (see end_trick) off a take at the middle of the last real pause. Returns None when there
    is no clear pause, so the caller tries another take."""
    import numpy as np
    frame = int(rate * 0.01)
    if len(samples) < frame * 50:
        return None
    count = len(samples) // frame
    level = np.sqrt(np.mean(np.square(samples[:count * frame]).reshape(count, frame), axis=1))
    # "Quiet" is near silence only (6% of the loud level), so a soft word ending such as the "-ves" of "grooves" still
    # counts as speech and is never cut
    quiet = level < 0.06 * np.percentile(level, 90)
    loud = np.flatnonzero(~quiet)
    if len(loud) == 0:
        return None
    i = int(loud[-1])
    while i > 0 and not quiet[i]:      # walk back over the extra word
        i -= 1
    gap_end = i
    while i > 0 and quiet[i]:          # and over the pause before it
        i -= 1
    gap_start = i + 1
    if (gap_end - gap_start + 1) * 0.01 < min_gap or gap_start < 30:
        return None
    cut = (gap_start + (gap_end - gap_start) // 2) * frame     # the middle of the pause, so the last word keeps its tail
    out = samples[:cut].copy()
    fade = min(len(out), int(rate * 0.04))
    out[-fade:] *= np.linspace(1.0, 0.0, fade, dtype=out.dtype)
    return out


def slow_down(samples, pace):
    """Gives the words more time: pace 0.9 plays them about 10% slower without changing the pitch. 1.0 changes nothing.
    Without librosa (or on any failure) the samples come back as they are."""
    if pace >= 0.995 or len(samples) < 2048:
        return samples
    try:
        import librosa
        return librosa.effects.time_stretch(samples, rate=float(pace)).astype(samples.dtype)
    except Exception:
        return samples


def finish(samples, cfg):
    """The sound dials: pace, pauses inside the part, the radio chain, loudness and soft edges. Fast, so it can rerun freely."""
    voiced = broadcast(tighten_pauses(slow_down(samples, cfg['pace']), cfg['max_pause']), cfg['warmth'], cfg['compression'],
                       cfg['presence'], cfg['drive'])
    return soften_edges(match_loudness(voiced, cfg['loudness']))


def make_handler(voice):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            self.send_response(200 if self.path == '/health' else 404)
            self.end_headers()
            self.wfile.write(b'ok' if self.path == '/health' else b'')

        def local_caller(self):
            """Only Midnight's own programs: a web page in a browser sends an Origin header, a foreign Host (DNS
            rebinding) or a form/text body, and is turned away before it can stop the voice or queue lines."""
            host = (self.headers.get('host') or '').rsplit(':', 1)[0].strip('[]').lower()
            content_type = (self.headers.get('content-type') or '').split(';')[0].strip().lower()
            return (host in ('127.0.0.1', 'localhost', '::1') and self.headers.get('origin') is None
                    and content_type == 'application/json')

        def _reply_error(self, status):
            self.send_response(status)
            self.send_header('content-length', '0')
            self.send_header('connection', 'close')
            self.end_headers()
            self.close_connection = True
            try:
                self.wfile.flush()
                self.connection.shutdown(socket.SHUT_WR)
            except OSError:
                return
            # Drain any unread request bytes after flushing so Windows does not RST before the client reads the reply.
            try:
                old_timeout = self.connection.gettimeout()
            except OSError:
                return
            try:
                self.connection.settimeout(0.02)
                remaining = 65536
                deadline = time.monotonic() + 0.05
                while remaining > 0 and time.monotonic() < deadline:
                    chunk = self.rfile.read1(remaining)
                    if not chunk:
                        break
                    remaining -= len(chunk)
            except (OSError, ValueError):
                pass
            finally:
                try:
                    self.connection.settimeout(old_timeout)
                except OSError:
                    pass

        def do_POST(self):
            if not self.local_caller():
                self._reply_error(403)
                return
            if self.path == '/quit':
                self.server.quit = True
                self.send_response(200)
                self.end_headers()
                return
            self.server.last_request = time.monotonic()
            if self.path == '/keepalive':
                self.send_response(200)
                self.end_headers()
                return
            try:
                raw_length = self.headers.get('content-length')
                size = int(raw_length) if raw_length is not None else 0
                if size < 0 or size > 4000:
                    raise ValueError('bad content-length')
                text = str(json.loads(self.rfile.read(size))['text']).strip()[:600]
                if not text or self.path != '/speak':
                    raise ValueError('bad request')
                wav = voice.speak(text)
            except Exception:
                self._reply_error(400)
                return
            self.send_response(200)
            self.send_header('content-type', 'audio/wav')
            self.send_header('content-length', str(len(wav)))
            self.end_headers()
            self.wfile.write(wav)
            self.server.last_request = time.monotonic()
    return Handler


def should_exit(idle_seconds, dj_off):
    """True when the voice server should free the graphics card: soon after the DJ is switched off, or after a long
    time with no lines asked for."""
    return (dj_off and idle_seconds >= IDLE_EXIT_DJ_OFF) or idle_seconds >= IDLE_EXIT


def dj_off_path():
    return os.path.join(os.path.dirname(settings_path()), 'dj_off')


def serve_until_idle(server):
    """Answers requests until /quit is posted or should_exit says the voice has been idle long enough."""
    server.timeout = POLL_SECONDS
    server.quit = False
    server.last_request = time.monotonic()
    try:
        while not server.quit:
            server.handle_request()
            idle = time.monotonic() - server.last_request
            rest = getattr(getattr(server, 'voice', None), 'rest', None)
            if rest:
                rest(idle)  # a voice that borrowed the graphics card gives it back once idle
            if should_exit(idle, os.path.exists(dj_off_path())):
                break
    finally:
        server.server_close()


def serve(make_voice):
    """Runs a voice server: below-normal priority, exits at once when another one already has the port, then loads
    the voice and answers until idle."""
    run_in_background_priority()
    try:
        server = ExclusiveServer(('127.0.0.1', PORT), None)
    except OSError:
        return 0
    server.voice = make_voice()
    server.RequestHandlerClass = make_handler(server.voice)
    serve_until_idle(server)
    return 0


def run_in_background_priority():
    """Below-normal CPU priority, so making voices can never make AIMP's playback stutter."""
    if os.name == 'nt':
        import ctypes
        kernel32 = ctypes.windll.kernel32
        kernel32.GetCurrentProcess.restype = ctypes.c_void_p
        kernel32.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        kernel32.SetPriorityClass(kernel32.GetCurrentProcess(), 0x00004000)
