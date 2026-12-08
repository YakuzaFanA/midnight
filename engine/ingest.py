import json
import math
import os

OFFSET_KEY = 'plays_offset'
TRACK_FIELDS = ('title', 'artist', 'album', 'genre')


def ingest(store, path):
    """Imports plays the plugin has appended to plays.jsonl since the last call. Returns how many were added.

    The track id is the file path. A half-written last line is left for the next call.
    """
    if not os.path.exists(path):
        return 0
    with store.all_or_nothing():   # the plays and how far was read, so no play is ever counted twice
        return read_plays(store, path)


def read_plays(store, path):
    offset = int(store.get_meta(OFFSET_KEY, 0))
    if offset > os.path.getsize(path):
        offset = 0
    with open(path, 'rb') as f:
        f.seek(offset)
        data = f.read()
    complete = data[:data.rfind(b'\n') + 1]
    added = 0
    for line in complete.splitlines():
        try:
            play = json.loads(line)
            track_id = play['path']
            listened, duration = float(play['listened']), float(play['duration'])
        except (ValueError, KeyError, TypeError, OverflowError):
            continue
        if not isinstance(track_id, str) or not track_id.strip():
            continue
        if not (math.isfinite(listened) and math.isfinite(duration)) or listened < 0 or duration < 0:
            continue
        fields = {k: play[k] for k in TRACK_FIELDS if isinstance(play.get(k), str) and play[k]}
        raw_bpm = play.get('bpm')
        try:
            bpm = float(raw_bpm) if raw_bpm is not None else 0.0
        except (ValueError, TypeError, OverflowError):
            bpm = 0.0
        if math.isfinite(bpm) and bpm > 0:
            fields['bpm'] = bpm
        if duration > 0:
            fields['duration'] = duration
        raw_at = play.get('at')
        try:
            at = float(raw_at) if raw_at is not None else None
        except (ValueError, TypeError, OverflowError):
            at = None
        if at is not None and not (math.isfinite(at) and 0 <= at < 32503680000):   # up to the year 3000
            at = None
        store.upsert_track(track_id, **fields)
        store.record_play(track_id, listened, duration, at)
        added += 1
    store.set_meta(OFFSET_KEY, offset + len(complete))
    return added
