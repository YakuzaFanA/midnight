import json
import os
import re
import time
import urllib.error
import urllib.request

from datafile import online

ANTHROPIC_URL = 'https://api.anthropic.com/v1/messages'
GEMINI_URL = 'https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent'
OLLAMA_URL = 'http://127.0.0.1:11434'
DEFAULT_MODELS = {'anthropic': 'claude-haiku-5-5', 'gemini': 'gemini-flash-lite-latest', 'local': 'gemma2:9b'}
TIMEOUT = 60
RETRIES = 4
RETRY_DELAY = 2
RETRY_CODES = (429, 500, 502, 503, 504)
LOCAL_KEEP_ALIVE = '5m'
UNLOAD_TIMEOUT = 3


class AiError(Exception):
    pass


def post_json(url, headers, body):
    request = urllib.request.Request(url, json.dumps(body).encode(), {**headers, 'content-type': 'application/json'})
    try:
        return _send(request)
    except (OSError, ValueError, KeyError, IndexError, TypeError) as error:
        if isinstance(error, urllib.error.HTTPError):
            error.close()
        raise AiError(f'{type(error).__name__}: {error}') from error


def _send(request):
    for attempt in range(RETRIES):
        try:
            with urllib.request.urlopen(request, timeout=TIMEOUT) as response:
                return json.load(response)
        except urllib.error.HTTPError as error:
            if error.code not in RETRY_CODES or attempt == RETRIES - 1:
                raise
            error.close()
            time.sleep(RETRY_DELAY * 2 ** attempt)


def chosen_provider():
    """Which service writes lines and moods: local unless the person chose another (MIDNIGHT_AI_PROVIDER)."""
    return os.environ.get('MIDNIGHT_AI_PROVIDER') or 'local'


def local_model_name():
    return os.environ.get('MIDNIGHT_LOCAL_MODEL') or DEFAULT_MODELS['local']


def unload_local_model():
    """Asks Ollama to free the local model's graphics memory now. Never raises; True when Ollama answered."""
    body = json.dumps({'model': local_model_name(), 'keep_alive': 0}).encode()
    request = urllib.request.Request(OLLAMA_URL + '/api/generate', body, {'content-type': 'application/json'})
    try:
        with urllib.request.urlopen(request, timeout=UNLOAD_TIMEOUT) as response:
            response.read()
        return True
    except urllib.error.HTTPError as error:
        error.close()
        return False
    except (OSError, ValueError, AiError):
        return False


class Client:
    """Cloud model client. Only title, artist, genre and bpm ever reach it, never ids, paths or audio."""

    def __init__(self, provider, key, model=None):
        self.provider, self.key = provider, key
        self.model = model or DEFAULT_MODELS[provider]

    @classmethod
    def local(cls):
        """The Ollama model on this PC, or None when Ollama is not running or the model is not installed."""
        model = local_model_name()
        try:
            with urllib.request.urlopen(OLLAMA_URL + '/api/tags', timeout=2) as response:
                names = [m.get('name', '') for m in json.load(response).get('models', [])]
        except (OSError, ValueError, AttributeError):
            return None
        if not any(n == model or n.split(':')[0] == model for n in names):
            return None
        return cls('local', '', model)

    @classmethod
    def from_env(cls):
        if chosen_provider() == 'local':
            return cls.local()
        if not online():
            return None
        model = os.environ.get('MIDNIGHT_AI_MODEL')
        chosen = chosen_provider()   # 'cloud' is the older value: any key found
        for provider, variable in (('gemini', 'GEMINI_API_KEY'), ('anthropic', 'ANTHROPIC_API_KEY')):
            if chosen in (provider, 'cloud') and os.environ.get(variable):
                return cls(provider, os.environ[variable], model)
        return None

    def complete(self, system, user, max_tokens=400, effort=None):
        if self.provider == 'local':
            body = {'model': self.model, 'stream': False, 'keep_alive': LOCAL_KEEP_ALIVE, 'options': {'num_predict': max_tokens, 'num_ctx': 1024},
                    'messages': [{'role': 'system', 'content': system}, {'role': 'user', 'content': user}]}
            try:
                text = post_json(OLLAMA_URL + '/api/chat', {}, body)['message']['content']
            except (KeyError, TypeError) as error:
                raise AiError(f'{type(error).__name__}: {error}') from error
            if not text.strip():
                raise AiError('empty reply')
            return text
        if self.provider == 'anthropic':
            url, headers = ANTHROPIC_URL, {'x-api-key': self.key, 'anthropic-version': '2023-06-01'}
            body = {'model': self.model, 'max_tokens': max_tokens, 'system': system,
                    'messages': [{'role': 'user', 'content': user}]}
            if effort:
                body['output_config'] = {'effort': effort}   # Haiku 5.5: low/medium/high/xhigh/max, medium by default
        else:
            url, headers = GEMINI_URL.format(model=self.model), {'x-goog-api-key': self.key}
            body = {'systemInstruction': {'parts': [{'text': system}]}, 'contents': [{'parts': [{'text': user}]}],
                    'generationConfig': {'maxOutputTokens': max_tokens}}
        try:
            data = post_json(url, headers, body)
            if self.provider == 'anthropic':
                if data.get('stop_reason') == 'refusal':
                    raise AiError('refused')
                # Current models think first: the reply is the text blocks, after any (empty) thinking block
                return ''.join(block.get('text', '') for block in data['content'] if block.get('type') == 'text')
            return ''.join(part.get('text', '') for part in data['candidates'][0]['content']['parts'])
        except (ValueError, KeyError, IndexError, TypeError) as error:
            raise AiError(f'{type(error).__name__}: {error}') from error

    _send = staticmethod(_send)


def safe_view(track):
    track = track or {}
    return {k: track[k] for k in ('title', 'artist', 'genre', 'bpm') if track.get(k) is not None}


DJ_BANNED = ('perfect', 'vibe', 'energy', 'track', 'banger', 'tune', 'groove', 'kick', 'keep it going', 'buckle up',
             'get ready', 'love this', 'legendary', 'rockin', 'wow', 'whoa', 'amazing', 'incredible', 'awesome')
DJ_OPENERS = ('alright', 'okay', 'up next', 'next up', 'whew', 'man,', 'wow', 'phew', 'well,')


def dj_violations(line):
    low = line.lower()
    return sum(word in low for word in DJ_BANNED) + (2 if low.startswith(DJ_OPENERS) else 0) + (3 if len(line.split()) > 70 else 0)


NEXT_CUES = ('coming up next', 'playing next', 'up next', 'next up', 'next on the radio', 'on deck')
_CUE = re.compile(r'\b(coming up next|playing next|up next|next up|next on the radio|on deck|next)\b', re.IGNORECASE)


def _clean_reply(text):
    lines = [re.sub(r'\s+', ' ', part).strip().strip('"') for part in text.strip().splitlines()]
    return [line for line in lines if line]


SPOKEN_FORMS = (('going to', 'gonna'), ('kind of', 'kinda'), ('sort of', 'sorta'), ('want to', 'wanna'),
                ('got to', 'gotta'), ('you all', "y'all"))
FILLERS = ('Alright,', 'Man,', 'Yo,')


def radio_speak(text):
    """Spells the line the way a host says it (gonna, kinda, y'all), which reads looser and less stiff out loud."""
    for formal, spoken in SPOKEN_FORMS:
        text = re.sub(r'\b' + formal + r'\b', spoken, text)
        text = re.sub(r'\b' + formal.capitalize() + r'\b', spoken.capitalize(), text)
    return text


def ease_in(tease, seed):
    """About one line in three opens with a short easing word, so the voice settles into the sentence."""
    if not tease or sum(map(ord, seed)) % 3:
        return tease
    filler = FILLERS[sum(map(ord, seed)) // 3 % len(FILLERS)]
    first = tease.split(' ', 1)[0]
    if first not in ('I', "I'm", "I've", "I'll", "I'd") and len(first) > 1 and first[1:].islower():
        tease = tease[0].lower() + tease[1:]
    return f'{filler} {tease}'


def assemble_dj_line(tease, closing, upcoming, seed=''):
    """Builds tease + next-cue + title (+ artist) + optional closing. The song name is never left to the model."""
    title = (upcoming or {}).get('title') or ''
    artist = (upcoming or {}).get('artist') or ''
    cue = NEXT_CUES[sum(map(ord, title + seed)) % len(NEXT_CUES)].capitalize()
    tease = ease_in(radio_speak(tease.strip()), title + artist + seed).rstrip('.')
    if tease and tease[-1] not in '?!':
        tease += '!'
    name = f'{title}, by {artist}' if artist else title
    line = f'{tease} {cue}, {name}.'.strip()
    return f'{line} {closing.strip()}'.strip() if closing else line


def _mentions(text, upcoming):
    low = text.lower()
    for key in ('title', 'artist'):
        value = ((upcoming or {}).get(key) or '').strip().lower()
        if len(value) > 2 and value in low:
            return True
    return False


PERSONAL_RULE = (' A personal_note about the listener\'s own history with the next song may be given. When it is, build '
                 'the line around it, said warmly to the listener in second person like a friend who noticed, for '
                 'example: You have had this one on repeat all week. Or: It has been a while since you played this '
                 'one. Keep numbers loose, never read out exact counts.')


def dj_line(client, previous, upcoming, mood, time_of_day, personal=None):
    """Spoken radio-host link into the upcoming song. Empty when the model is unavailable. `personal` (a note from the
    listener's history) is only shared with the local model, never with a cloud one."""
    personal = personal if personal and getattr(client, 'provider', None) == 'local' else None
    system = ('You are a late-night FM radio host with a real personality, talking between songs, with mellow, unhurried '
              'words and a magnetic, charming host personality: smooth, confident, a bit playful, never hyper or shouting. '
              'Write ONLY the teasing opening that comes before the next song is announced: one warm, reflective statement of '
              'about ten to fourteen words that nods to the song that just ended, the mood, or the hour, and hints at what is '
              'coming. It must be a statement, not a question, and never a tag question ending in the words isnt it, doesnt it '
              'or dont you. Examples: That one left the room feeling a little warmer. The night is getting quieter, and I like '
              'it. Do not say any song title or artist name, and do not say next, up next or playing next. You may draw on '
              'the meaning of the next title without saying it. Let it breathe like a host thinking on the fly: put one '
              'natural mid-thought pause in it, written as ... or as an em dash. Write that one line only, nothing after it. '
              'Sound spoken and intimate, with contractions and a dry smile of humor. '
              'Never use these words or phrases: ' + ', '.join(DJ_BANNED) + '. Do not start with Alright, Okay, Wow, Well or '
              'Man. No emojis, no hashtags. Reply with only the line.') + (PERSONAL_RULE if personal else '')
    context = {'just_played': safe_view(previous), 'up_next': safe_view(upcoming), 'mood': mood,
               'time_of_day': time_of_day}
    if personal:
        context['personal_note'] = personal
    user = json.dumps(context)
    best = None
    for _ in range(3):
        try:
            lines = _clean_reply(client.complete(system, user, max_tokens=120))
        except AiError:
            break
        if not lines:
            continue
        tease = lines[0]
        penalty = dj_violations(tease) + (3 if _mentions(tease, upcoming) else 0) \
            + (2 if tease.rstrip().endswith('?') else 0) + (1 if len(tease.split()) > 18 else 0)
        if best is None or penalty < best[0]:
            best = (penalty, tease)
        if penalty == 0:
            break
    if best is None or not (upcoming or {}).get('title'):
        return ''
    return assemble_dj_line(best[1], '', upcoming)
