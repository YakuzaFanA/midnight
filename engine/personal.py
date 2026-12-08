"""Personal notes for the DJ: one short fact from the listener's own history about the upcoming song, the way a host
who knows you would mention it ("you've had this on repeat all week"). Only ever given to the local model."""
import datetime
import hashlib
import os

DAY = 86400
REPEAT_DAYS = 7
REPEAT_PLAYS = 3
FORGOTTEN_DAYS = 60
FORGOTTEN_PLAYS = 4
TOP_COUNT = 15
NOTE_SHARE = 2  # about one line in this many gets a note, so the DJ is not personal every time


SKIP_SECONDS = 20
SKIP_WINDOW = 1800
SKIPS_FOR_NOTE = 2


def is_skip(play):
    """Moved on from a song of normal length within the first 20 seconds."""
    return (play.get('duration') or 0) > 60 and (play.get('listened') or 0) < SKIP_SECONDS


def real_play(play):
    """A play counts when it was listened to for 30 seconds or half the song, whichever is shorter."""
    duration = play.get('duration') or 0
    return (play.get('listened') or 0) >= min(30.0, 0.5 * duration if duration > 0 else 30.0)


class History:
    """Per-song play counts and last play time, built once from all plays."""

    def __init__(self, plays, now):
        self.now = now
        self.total, self.recent, self.last, self.today = {}, {}, {}, {}
        today = datetime.date.fromtimestamp(now)
        for play in plays:
            if not real_play(play):
                continue
            key = os.path.normcase(play['track_id'])
            self.total[key] = self.total.get(key, 0) + 1
            if now - play['at'] <= REPEAT_DAYS * DAY:
                self.recent[key] = self.recent.get(key, 0) + 1
            if play['at'] <= now and datetime.date.fromtimestamp(play['at']) == today:
                self.today[key] = self.today.get(key, 0) + 1
            self.last[key] = max(self.last.get(key, 0), play['at'])
        ranked = sorted(self.total, key=lambda k: self.total[k], reverse=True)
        self.top = {k for k in ranked[:TOP_COUNT] if self.total[k] >= 3}
        # Quick skips in a row, newest first, within the last half hour
        self.recent_skips = 0
        for play in sorted(plays, key=lambda p: p['at'], reverse=True):
            if now - play['at'] > SKIP_WINDOW or not (is_skip(play)):
                break
            self.recent_skips += 1

    def kind(self, track_id, always=False):
        """What stands out about this song in the history: 'repeat', 'forgotten', 'top', 'new', or None.
        Most songs get None on a given day (see NOTE_SHARE), so the DJ is not personal every time."""
        key = os.path.normcase(track_id or '')
        if not key:
            return None
        if self.recent_skips >= SKIPS_FOR_NOTE:
            return 'after_skip'
        day = int(self.now // DAY)
        if not always and int(hashlib.sha1(f'{key}|{day}'.encode('utf-8')).hexdigest()[:8], 16) % NOTE_SHARE:
            return None
        total = self.total.get(key, 0)
        if self.recent.get(key, 0) >= REPEAT_PLAYS:
            return 'repeat'
        if total >= FORGOTTEN_PLAYS and key in self.last and (self.now - self.last[key]) / DAY >= FORGOTTEN_DAYS:
            return 'forgotten'
        if key in self.top:
            return 'top'
        if total == 0 and self.total:
            return 'new'
        return None

    def note(self, track_id, always=False):
        """The same fact as a sentence for the line-writing model, or None."""
        found = self.kind(track_id, always)
        key = os.path.normcase(track_id or '')
        if found == 'after_skip':
            return 'The listener has just skipped a couple of songs in a row, so offer something else lightly, without blame.'
        if found == 'repeat':
            return 'The listener has played this song %d times this week; it is on repeat for them.' % self.recent[key]
        if found == 'forgotten':
            months = max(2, round((self.now - self.last[key]) / DAY / 30))
            return 'The listener used to play this song a lot but has not played it in about %d months.' % months
        if found == 'top':
            return 'This is one of the listener\'s most played songs.'
        if found == 'new':
            return 'The listener has never played this song before; it is new to them.'
        return None
