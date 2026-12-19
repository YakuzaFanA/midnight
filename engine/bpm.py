import array
import math
import os
import shutil
import subprocess

RATE = 11025
HOP = 128
FPS = RATE / HOP
MIN_BPM, MAX_BPM = 60, 200
PRIOR_CENTER, PRIOR_WIDTH = 120, 0.9
MIN_SECONDS = 8
START_SECONDS, WINDOW_SECONDS = 20, 90
SMOOTH_FRAMES = 43
TRIED_PREFIX = 'bpm_tried:'


def find_ffmpeg():
    return shutil.which(os.environ.get('FFMPEG') or 'ffmpeg')


def decode(path, start=START_SECONDS, seconds=WINDOW_SECONDS):
    """Mono 16-bit PCM at RATE, skipping the intro when the song is long enough. Empty bytes on failure."""
    ffmpeg = find_ffmpeg()
    if not ffmpeg:
        return b''
    for offset in (start, 0):
        command = [ffmpeg, '-v', 'error', '-ss', str(offset), '-t', str(seconds), '-i', path,
                   '-ac', '1', '-ar', str(RATE), '-f', 's16le', '-']
        try:
            pcm = subprocess.run(command, capture_output=True, timeout=120).stdout
        except (OSError, subprocess.TimeoutExpired):
            return b''
        if len(pcm) / 2 / RATE >= MIN_SECONDS:
            return pcm
    return b''


def onset_strength(pcm):
    samples = array.array('h')
    samples.frombytes(pcm[:len(pcm) // 2 * 2])
    frames = len(samples) // HOP
    energy = [math.log1p(sum(x * x for x in samples[i * HOP:(i + 1) * HOP]) / HOP) for i in range(frames)]
    flux = [0.0] + [max(0.0, energy[i] - energy[i - 1]) for i in range(1, frames)]
    running = [0.0]
    for value in flux:
        running.append(running[-1] + value)
    onsets = []
    for i, value in enumerate(flux):
        lo, hi = max(0, i - SMOOTH_FRAMES), min(frames, i + SMOOTH_FRAMES)
        onsets.append(max(0.0, value - (running[hi] - running[lo]) / (hi - lo)))
    return smooth(onsets)


def smooth(values, kernel=(1, 2, 3, 2, 1)):
    """Widens each peak so a beat period that is not a whole number of frames still lines up."""
    half, total = len(kernel) // 2, sum(kernel)
    padded = [0.0] * half + values + [0.0] * half
    return [sum(k * padded[i + j] for j, k in enumerate(kernel)) / total for i in range(len(values))]


def prior(bpm):
    return math.exp(-0.5 * (math.log2(bpm / PRIOR_CENTER) / PRIOR_WIDTH) ** 2)


def estimate(pcm):
    """Tempo in whole BPM from raw PCM, or None when there is no steady beat to find."""
    if len(pcm) / 2 / RATE < MIN_SECONDS:
        return None
    onsets = onset_strength(pcm)
    if max(onsets, default=0.0) <= 0.0:
        return None
    first, last = int(FPS * 60 / MAX_BPM), int(FPS * 60 / MIN_BPM)
    longest = min(2 * last, len(onsets) // 2)
    ac = {}
    for lag in range(first - 1, longest + 2):
        ac[lag] = sum(a * b for a, b in zip(onsets, onsets[lag:])) / (len(onsets) - lag)
    best, best_score = None, 0.0
    for lag in range(first, last + 1):
        score = (ac[lag] + 0.5 * ac.get(2 * lag, 0.0)) * prior(FPS * 60 / lag)
        if score > best_score:
            best, best_score = lag, score
    if best is None:
        return None
    left, mid, right = ac[best - 1], ac[best], ac[best + 1]
    curve = left - 2 * mid + right
    shift = 0.5 * (left - right) / curve if curve < 0 else 0.0
    return round(FPS * 60 / (best + max(-1.0, min(1.0, shift))))


def estimate_file(path):
    return estimate(decode(path))


def scan(store, analyze=estimate_file, limit=None):
    """Fills in the tempo of tracks that have none. Each track is tried once. Returns {track_id: bpm}."""
    if analyze is estimate_file and not find_ffmpeg():
        return {}
    found, tried = {}, 0
    for track in store.tracks():
        if limit is not None and tried >= limit:   # songs with no tempo count too, or a run could decode the whole library
            break
        key = TRIED_PREFIX + track['id']
        if track.get('bpm') or store.get_meta(key) or not os.path.exists(track['id']):
            continue
        tried += 1
        bpm = analyze(track['id'])
        store.set_meta(key, 1)
        if bpm:
            store.upsert_track(track['id'], bpm=bpm)
            found[track['id']] = bpm
    return found
