import contextlib
import json
import sqlite3
import time

NOISE_SECONDS = 2  # plays shorter than this were never really listened to (see Store.plays)

SCHEMA = """
create table if not exists tracks (
    id text primary key, title text, artist text, album text, genre text,
    bpm real, duration real, rating real, mood text
);
create table if not exists plays (
    track_id text not null references tracks(id), at real not null,
    listened real not null, duration real not null
);
create index if not exists plays_track on plays(track_id);
create table if not exists meta (key text primary key, value text not null);
create table if not exists auto_playlists (
    name text primary key, kind text not null, day text not null, track_ids text not null, subtitle text not null default ''
);
"""

TRACK_FIELDS = ('title', 'artist', 'album', 'genre', 'bpm', 'duration', 'rating', 'mood', 'art')


LAST_DAY = 32503680000   # the year 3000: no real play is dated later


class Store:
    def __init__(self, path=':memory:'):
        self.path = path
        self.together = False
        self.db = sqlite3.connect(path)
        try:
            self.db.row_factory = sqlite3.Row
            self.db.executescript(SCHEMA)
            columns = {r['name'] for r in self.db.execute('pragma table_info(tracks)')}
            if 'art' not in columns:
                self.db.execute('alter table tracks add column art text')
                self.db.commit()
            ap_columns = {r['name'] for r in self.db.execute('pragma table_info(auto_playlists)')}
            if 'subtitle' not in ap_columns:
                self.db.execute("alter table auto_playlists add column subtitle text not null default ''")
                self.db.commit()
        except BaseException:
            self.db.close()   # a file that is not a database must not stay open (it could not be moved or deleted)
            raise

    def close(self):
        self.db.close()

    def commit(self):
        if not self.together:
            self.db.commit()

    @contextlib.contextmanager
    def all_or_nothing(self):
        """Everything written inside is saved in one step, or not at all."""
        self.db.execute('begin immediate')
        self.together = True
        try:
            yield
            self.db.commit()
        except BaseException:
            self.db.rollback()
            raise
        finally:
            self.together = False

    def upsert_track(self, track_id, **fields):
        unknown = set(fields) - set(TRACK_FIELDS)
        if unknown:
            raise ValueError(f'unknown track fields: {sorted(unknown)}')
        if not isinstance(track_id, str):
            raise TypeError(f'a track id is the file path, not {type(track_id).__name__}')
        try:
            self.db.execute('insert or ignore into tracks (id) values (?)', (track_id,))
            for name, value in fields.items():
                self.db.execute(f'update tracks set {name} = ? where id = ?', (value, track_id))
        except Exception:
            if not self.together:
                self.db.rollback()   # a rejected value must not leave half a row behind
            raise
        self.commit()

    def set_art_if_missing(self, track_id, art):
        updated = self.db.execute("update tracks set art = ? where id = ? and coalesce(art, '') = ''", (art, track_id))
        self.commit()
        return updated.rowcount == 1

    def record_play(self, track_id, listened, duration, at=None):
        self.db.execute('insert into plays (track_id, at, listened, duration) values (?, ?, ?, ?)',
                        (track_id, time.time() if at is None else at, listened, duration))
        self.commit()

    def get_meta(self, key, default=None):
        row = self.db.execute('select value from meta where key = ?', (key,)).fetchone()
        return row['value'] if row else default

    def set_meta(self, key, value):
        self.db.execute('insert or replace into meta (key, value) values (?, ?)', (key, str(value)))
        self.commit()

    def replace_auto_playlists(self, day, playlists):
        rows = [(p['name'], p['kind'], day, json.dumps(p['tracks']), p.get('subtitle') or '') for p in playlists]
        if self.together:
            self.db.execute('delete from auto_playlists')
            self.db.executemany(
                'insert into auto_playlists (name, kind, day, track_ids, subtitle) values (?, ?, ?, ?, ?)', rows
            )
            return
        with self.db:
            self.db.execute('delete from auto_playlists')
            self.db.executemany(
                'insert into auto_playlists (name, kind, day, track_ids, subtitle) values (?, ?, ?, ?, ?)', rows
            )

    def auto_playlists(self):
        rows = self.db.execute('select * from auto_playlists order by rowid').fetchall()
        return [
            {'name': r['name'], 'kind': r['kind'], 'day': r['day'], 'tracks': json.loads(r['track_ids']),
             'subtitle': r['subtitle'] or ''}
            for r in rows
        ]

    def tracks(self):
        return [dict(r) for r in self.db.execute('select * from tracks')]

    def plays(self, with_noise=False):
        """Every play, without the ones under NOISE_SECONDS: a song loaded and replaced at once (testing the DJ, a set
        starting, the player stepping through a list) is not a skip, and counting those as skips once made almost
        every artist look disliked. They stay in the database; with_noise=True returns them too."""
        rows = [dict(r) for r in self.db.execute('select * from plays')]
        rows = [r for r in rows if isinstance(r['at'], (int, float)) and 0 <= r['at'] < LAST_DAY]   # a play dated outside the calendar is junk
        return rows if with_noise else [r for r in rows if (r['listened'] or 0) >= NOISE_SECONDS]
