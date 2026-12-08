import base64
import json
import os
import urllib.request
import subprocess
import struct
import time
import re
import tempfile
import wave

import ai
from datafile import online

DEFAULT_MODEL = 'gemini-2.5-flash-preview-tts'
DEFAULT_VOICE = 'Kore'
VOICE_FILE = 'dj_voice.wav'
SAMPLE_RATE = 24000
CHANNELS = 1
SAMPLE_WIDTH = 2
STYLE_PREFIX = ('Say this like a friendly, charismatic radio host chatting with one listener: relaxed, warm and mellow, with a smile in the voice, '
                'lively natural intonation that rises and falls like real conversation, a playful lift on questions, and gentle emphasis on the song title '
                'and artist. Speak slowly, at a calm, relaxed pace a little slower than normal conversation, letting each phrase breathe, with a tiny breath at commas, never flat, never robotic, never shouting. Deliver the teasing opening line a touch slower than the rest, savoring it and landing its last word, then a short pause before announcing the next song: ')


def _extract_pcm(data):
    if not isinstance(data, dict):
        raise ai.AiError('invalid tts response')
    block = (data.get('promptFeedback') or {}).get('blockReason')
    if block:
        raise ai.AiError(f'blocked: {block}')
    candidates = data.get('candidates') or []
    if not candidates or not isinstance(candidates[0], dict):
        raise ai.AiError('empty tts reply')
    candidate = candidates[0]
    finish = candidate.get('finishReason')
    if finish and finish not in ('STOP', 'MAX_TOKENS'):
        raise ai.AiError(f'blocked: {finish}')
    parts = (candidate.get('content') or {}).get('parts') or []
    chunks = []
    for part in parts:
        if not isinstance(part, dict):
            continue
        inline = part.get('inlineData') or part.get('inline_data')
        if isinstance(inline, dict) and inline.get('data'):
            encoded = inline['data']
            if not isinstance(encoded, str):
                raise ai.AiError('invalid audio payload')
            chunks.append(base64.b64decode(re.sub(r'\s+', '', encoded), validate=True))
    pcm = b''.join(chunks)
    if len(pcm) < SAMPLE_WIDTH:
        raise ai.AiError('empty audio reply')
    return pcm


def trim_leading_silence(pcm, threshold=300, keep_ms=60):
    """Drops quiet samples at the start so the voice begins right away, keeping a short natural lead-in."""
    samples = len(pcm) // SAMPLE_WIDTH
    values = struct.unpack('<%dh' % samples, pcm[:samples * SAMPLE_WIDTH])
    first = next((i for i, v in enumerate(values) if abs(v) > threshold), None)
    if first is None:
        return pcm
    start = max(0, first - SAMPLE_RATE * keep_ms // 1000)
    return pcm[start * SAMPLE_WIDTH:]


def _write_wav(out_path, pcm):
    folder = os.path.dirname(out_path) or '.'
    os.makedirs(folder, exist_ok=True)
    temp_path = None
    try:
        with tempfile.NamedTemporaryFile(dir=folder, prefix=os.path.basename(out_path) + '.',
                                         suffix='.tmp', delete=False) as f:
            temp_path = f.name
        with wave.open(temp_path, 'wb') as w:
            w.setnchannels(CHANNELS)
            w.setsampwidth(SAMPLE_WIDTH)
            w.setframerate(SAMPLE_RATE)
            w.writeframes(trim_leading_silence(pcm[:len(pcm) // SAMPLE_WIDTH * SAMPLE_WIDTH]))
        os.replace(temp_path, out_path)
    except BaseException:
        if temp_path:
            try:
                os.unlink(temp_path)
            except OSError:
                pass
        raise


TEASE_PAUSE = 1.5
TAIL_STYLE = STYLE_PREFIX.split(' Deliver the teasing')[0].rstrip('.') + ': '
TEASE_STYLE = ('Say this like a friendly, charismatic radio host teasing a listener: warm, mellow, a smile in the voice, '
               'very slow and savored, a little slower than normal conversation, with a playful lift on the question and the last word landing softly: ')


def trim_trailing_silence(pcm, threshold=300, keep_ms=50):
    samples = len(pcm) // SAMPLE_WIDTH
    values = struct.unpack('<%dh' % samples, pcm[:samples * SAMPLE_WIDTH])
    last = next((i for i in range(samples - 1, -1, -1) if abs(values[i]) > threshold), None)
    if last is None:
        return pcm
    return pcm[:min(samples, last + SAMPLE_RATE * keep_ms // 1000) * SAMPLE_WIDTH]


def split_tease(text):
    """Splits a DJ line into (tease, announcement) at the first next-cue, or (None, text) when there is no tease."""
    found = ai._CUE.search(text)
    if not found or found.start() == 0:
        return None, text
    head, tail = text[:found.start()].strip(), text[found.start():].strip()
    return (head, tail) if len(head.split()) >= 3 and tail else (None, text)


def _speak(prefix, text, voice, key, model):
    url = ai.GEMINI_URL.format(model=model)
    body = {
        'contents': [{'parts': [{'text': prefix + text}]}],
        'generationConfig': {
            'responseModalities': ['AUDIO'],
            'speechConfig': {'voiceConfig': {'prebuiltVoiceConfig': {'voiceName': voice}}},
        },
    }
    data = ai.post_json(url, {'x-goog-api-key': key}, body)
    try:
        return _extract_pcm(data)
    except (ValueError, KeyError, IndexError, TypeError) as error:
        raise ai.AiError(f'{type(error).__name__}: {error}') from error


LOCAL_PORT = int(os.environ.get('MIDNIGHT_TTS_PORT', '8765'))
LOCAL_URL = 'http://127.0.0.1:%d' % LOCAL_PORT
LOCAL_TIMEOUT = 600  # the voice on the processor takes about four times a line's length, more with retakes
STOP_TIMEOUT = 2


def _local_up():
    try:
        with urllib.request.urlopen(LOCAL_URL + '/health', timeout=1) as response:
            return response.status == 200
    except (OSError, ValueError):
        return False


def stop_local_server():
    """Asks a running local voice to exit and free the graphics card. Never starts it and never raises."""
    request = urllib.request.Request(LOCAL_URL + '/quit', b'{}', {'content-type': 'application/json'}, method='POST')
    try:
        with urllib.request.urlopen(request, timeout=STOP_TIMEOUT) as response:
            response.read()
            return response.status == 200
    except (OSError, ValueError):
        return False


LOCAL_VOICES = {'voxcpm': ('.venv-voxcpm', 'voxcpm_server.py'), 'turbo': ('.venv-cb', 'turbo_server.py'),
                'sesame': ('.venv-csm', 'sesame_server.py')}


def local_voice(exists=os.path.exists):
    """(name, python, script) of the local voice to run: VoxCPM2 when installed, else Chatterbox-Turbo, else Sesame,
    or None. MIDNIGHT_TTS_ENGINE=turbo (or sesame) picks that one first."""
    here = os.path.dirname(os.path.abspath(__file__))
    order = ['voxcpm', 'turbo', 'sesame']
    wanted = os.environ.get('MIDNIGHT_TTS_ENGINE', '').lower()
    if wanted in order:
        order.remove(wanted)
        order.insert(0, wanted)
    for name in order:
        venv, script_name = LOCAL_VOICES[name]
        python = os.path.join(here, '..', 'tts-local', venv, 'Scripts', 'python.exe')
        script = os.path.join(here, script_name)
        if exists(python) and exists(script):
            return name, python, script
    return None


def start_local_server():
    """Starts the local voice in the background. It needs a little while to load the model, so the first line may use another voice."""
    found = local_voice()
    if not found:
        return False
    _name, python, script = found
    stamp = os.path.join(tempfile.gettempdir(), 'aimp_midnight_voice_started')
    try:
        if time.time() - os.path.getmtime(stamp) < 240:
            return False
    except OSError:
        pass
    with open(stamp, 'w') as f:
        f.write(str(time.time()))
    flags = getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'DETACHED_PROCESS', 0)
    subprocess.Popen([python, script], cwd=os.path.dirname(script), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                     stderr=subprocess.DEVNULL, creationflags=flags)
    return True


def keep_local_alive():
    """Tells a running local voice someone is still using it, so it does not shut down while idle. True if it answered."""
    try:
        request = urllib.request.Request(LOCAL_URL + '/keepalive', b'{}', {'content-type': 'application/json'},
                                         method='POST')
        with urllib.request.urlopen(request, timeout=2) as response:
            return response.status == 200
    except (OSError, ValueError):
        return False


def synthesize_local(text, out_path):
    """Speaks with the local voice. Returns out_path, or None when the local voice is not ready (it is started if needed)."""
    if not str(text or '').strip():
        return None
    if not _local_up():
        start_local_server()
        return None
    request = urllib.request.Request(LOCAL_URL + '/speak', json.dumps({'text': text}).encode(),
                                     {'content-type': 'application/json'})
    try:
        with urllib.request.urlopen(request, timeout=LOCAL_TIMEOUT) as response:
            wav = response.read()
    except (OSError, ValueError):
        return None
    folder = os.path.dirname(out_path) or '.'
    os.makedirs(folder, exist_ok=True)
    fd, temp_path = tempfile.mkstemp(dir=folder, prefix=os.path.basename(out_path) + '.', suffix='.tmp')
    try:
        with os.fdopen(fd, 'wb') as f:
            f.write(wav)
        os.replace(temp_path, out_path)
    except BaseException:
        try:
            os.unlink(temp_path)
        except OSError:
            pass
        raise
    return out_path


def synthesize(text, out_path, voice=DEFAULT_VOICE, key=None, model=None):
    """The DJ voice: Midnight's local voice, or None when it is not ready (the DJ then stays quiet for that song).
    It never falls back to Gemini: another voice reading the line sounded like a different person. Gemini is used
    only when chosen on purpose with MIDNIGHT_TTS_PROVIDER=gemini."""
    if os.environ.get('MIDNIGHT_TTS_PROVIDER', 'local') == 'gemini':
        return synthesize_gemini(text, out_path, voice, key, model)
    return synthesize_local(text, out_path)


def synthesize_gemini(text, out_path, voice=DEFAULT_VOICE, key=None, model=None):
    """Synthesizes text to a 24 kHz 16-bit mono WAV at out_path. Returns out_path, or None without a key.

    A line with a teasing opening is spoken in two parts with exactly TEASE_PAUSE seconds of silence between them."""
    key = os.environ.get('GEMINI_API_KEY') if key is None else key
    if not key or not online() or not str(text or '').strip():
        return None
    model = model or os.environ.get('MIDNIGHT_TTS_MODEL') or DEFAULT_MODEL
    voice = voice or DEFAULT_VOICE
    tease, rest = split_tease(str(text))
    if tease is None:
        pcm = _speak(STYLE_PREFIX, text, voice, key, model)
    else:
        head = trim_trailing_silence(trim_leading_silence(_speak(TEASE_STYLE, tease, voice, key, model)))
        tail = trim_leading_silence(_speak(TAIL_STYLE, rest, voice, key, model))
        pcm = head + bytes(int(SAMPLE_RATE * TEASE_PAUSE) * SAMPLE_WIDTH) + tail
    _write_wav(out_path, pcm)
    return out_path
