import json
import math
import os

from ingest import storable

OFFSET_KEY = 'likes_offset'


def apply_hearts(store, path):
    """Rates every song with a heart (likes.txt) as liked: likes synced from the phone have no event in likes.jsonl."""
    try:
        with open(path, encoding='utf-8-sig', errors='replace') as f:
            liked = {os.path.normcase(line) for line in f.read().splitlines()}
    except OSError:
        return
    with store.all_or_nothing():
        for track in store.tracks():
            if track['rating'] != 5 and os.path.normcase(track['id']) in liked:
                store.upsert_track(track['id'], rating=5.0)


def ingest(store, path):
    """Imports like/unlike rating events the plugin has appended to likes.jsonl since the last call.

    Rating <= 0 clears the rating (null) so unliked songs are not penalized.
    """
    if not os.path.exists(path):
        return 0
    with store.all_or_nothing():
        offset = int(store.get_meta(OFFSET_KEY, 0))
        if offset > os.path.getsize(path):
            offset = 0
        with open(path, 'rb') as f:
            f.seek(offset)
            data = f.read()
        complete = data[:data.rfind(b'\n') + 1]
        applied = 0
        for line in complete.splitlines():
            try:
                event = json.loads(line)
                track_id = event['path']
                raw_rating = event['rating']
                if not isinstance(track_id, str) or not track_id or not storable(track_id):
                    continue
                rating = None if raw_rating is None or float(raw_rating) <= 0 else float(raw_rating)
                if rating is not None and not math.isfinite(rating):
                    continue
            except (ValueError, KeyError, TypeError, OverflowError):
                continue
            store.upsert_track(track_id, rating=rating)
            applied += 1
        store.set_meta(OFFSET_KEY, offset + len(complete))
        return applied
