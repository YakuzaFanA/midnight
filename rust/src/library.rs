//! What the engine reads from the data folder: taste.db, the music folders and the lyrics found so far.
//! Ports of engine/store.py and the reading parts of library.py, lyrics.py and datafile.py.

use crate::taste::{lyric_feeling, Play, Taste, Track};
use rusqlite::{types::ValueRef, Connection, Row};
use std::collections::HashMap;
use std::path::Path;

const NOISE_SECONDS: f64 = 2.0;
const LAST_DAY: f64 = 32_503_680_000.0;
const SCHEMA: &str = "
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
";

pub type Result<T> = std::result::Result<T, String>;

fn text_of(row: &Row, name: &str) -> Option<String> {
    match row.get_ref(name).ok()? {
        ValueRef::Text(t) => Some(String::from_utf8_lossy(t).into_owned()),
        ValueRef::Integer(i) => Some(i.to_string()),
        ValueRef::Real(r) => Some(r.to_string()),
        _ => None,
    }
}

fn number_of(row: &Row, name: &str) -> Option<f64> {
    match row.get_ref(name).ok()? {
        ValueRef::Integer(i) => Some(i as f64),
        ValueRef::Real(r) => Some(r),
        _ => None,
    }
}

#[derive(Clone)]
pub struct Playlist {
    pub name: String,
    pub kind: String,
    pub day: String,
    pub tracks: Vec<String>,
    pub subtitle: String,
}

pub struct Store {
    db: Connection,
}

fn sql<T>(r: rusqlite::Result<T>) -> Result<T> {
    r.map_err(|e| format!("taste.db: {e}"))
}

impl Store {
    pub fn open(path: &Path) -> Result<Store> {
        let db = sql(Connection::open(path))?;
        sql(db.busy_timeout(std::time::Duration::from_secs(5)))?; // as Python's sqlite3 does
        sql(db.execute_batch(SCHEMA))?;
        for (table, column, add) in
            [("tracks", "art", "art text"), ("auto_playlists", "subtitle", "subtitle text not null default ''")]
        {
            let has: i64 = sql(db.query_row(
                &format!("select count(*) from pragma_table_info('{table}') where name = '{column}'"),
                [],
                |r| r.get(0),
            ))?;
            if has == 0 {
                sql(db.execute(&format!("alter table {table} add column {add}"), []))?;
            }
        }
        Ok(Store { db })
    }

    pub fn tracks(&self) -> Result<Vec<Track>> {
        let mut query = sql(self.db.prepare("select * from tracks"))?;
        let rows = sql(query.query_map([], |r| {
            Ok(Track {
                id: text_of(r, "id").unwrap_or_default(),
                title: text_of(r, "title"),
                artist: text_of(r, "artist"),
                album: text_of(r, "album"),
                genre: text_of(r, "genre"),
                bpm: number_of(r, "bpm"),
                duration: number_of(r, "duration"),
                rating: number_of(r, "rating"),
                mood: text_of(r, "mood"),
                art: text_of(r, "art"),
                feeling: None,
            })
        }))?;
        sql(rows.collect())
    }

    /// Every play except the ones under NOISE_SECONDS and ones dated outside the calendar.
    pub fn plays(&self) -> Result<Vec<Play>> {
        let mut query = sql(self.db.prepare("select * from plays"))?;
        let rows = sql(query.query_map([], |r| {
            Ok(number_of(r, "at").map(|at| Play {
                track_id: text_of(r, "track_id").unwrap_or_default(),
                at,
                listened: number_of(r, "listened").unwrap_or(0.0),
                duration: number_of(r, "duration").unwrap_or(0.0),
            }))
        }))?;
        let all: Vec<Option<Play>> = sql(rows.collect())?;
        Ok(all
            .into_iter()
            .flatten()
            .filter(|p| p.at >= 0.0 && p.at < LAST_DAY && p.listened >= NOISE_SECONDS)
            .collect())
    }

    /// Everything written inside is saved in one step, or not at all.
    pub fn all_or_nothing<T>(&mut self, work: impl FnOnce(&mut Store) -> Result<T>) -> Result<T> {
        sql(self.db.execute_batch("begin immediate"))?;
        let done = work(self);
        sql(self.db.execute_batch(if done.is_ok() { "commit" } else { "rollback" }))?;
        done
    }

    pub fn add_track(&self, id: &str) -> Result<()> {
        sql(self.db.execute("insert or ignore into tracks (id) values (?1)", [id])).map(drop)
    }

    /// column is one of the fixed names in the schema, never text from outside.
    pub fn set_text(&self, id: &str, column: &str, value: &str) -> Result<()> {
        sql(self.db.execute(&format!("update tracks set {column} = ?1 where id = ?2"), [value, id])).map(drop)
    }

    pub fn set_optional_text(&self, id: &str, column: &str, value: Option<&str>) -> Result<()> {
        sql(self.db.execute(&format!("update tracks set {column} = ?1 where id = ?2"), rusqlite::params![value, id]))
            .map(drop)
    }

    pub fn set_number(&self, id: &str, column: &str, value: Option<f64>) -> Result<()> {
        sql(self.db.execute(&format!("update tracks set {column} = ?1 where id = ?2"), rusqlite::params![value, id]))
            .map(drop)
    }

    pub fn set_art_if_missing(&self, id: &str, art: &str) -> Result<bool> {
        sql(self.db.execute("update tracks set art = ?1 where id = ?2 and coalesce(art, '') = ''", [art, id]))
            .map(|n| n == 1)
    }

    pub fn record_play(&self, id: &str, at: f64, listened: f64, duration: f64) -> Result<()> {
        sql(self.db.execute(
            "insert into plays (track_id, at, listened, duration) values (?1, ?2, ?3, ?4)",
            rusqlite::params![id, at, listened, duration],
        ))
        .map(drop)
    }

    pub fn get_meta(&self, key: &str) -> Result<Option<String>> {
        let mut query = sql(self.db.prepare_cached("select value from meta where key = ?1"))?;
        let mut rows = sql(query.query([key]))?;
        Ok(sql(rows.next())?.and_then(|r| text_of(r, "value")))
    }

    pub fn set_meta(&self, key: &str, value: &str) -> Result<()> {
        sql(self.db.execute("insert or replace into meta (key, value) values (?1, ?2)", [key, value])).map(drop)
    }

    pub fn auto_playlists(&self) -> Result<Vec<Playlist>> {
        let mut query = sql(self.db.prepare("select * from auto_playlists order by rowid"))?;
        let rows = sql(query.query_map([], |r| {
            Ok(Playlist {
                name: text_of(r, "name").unwrap_or_default(),
                kind: text_of(r, "kind").unwrap_or_default(),
                day: text_of(r, "day").unwrap_or_default(),
                tracks: serde_json::from_str(&text_of(r, "track_ids").unwrap_or_default()).unwrap_or_default(),
                subtitle: text_of(r, "subtitle").unwrap_or_default(),
            })
        }))?;
        sql(rows.collect())
    }

    pub fn replace_auto_playlists(&mut self, day: &str, lists: &[Playlist]) -> Result<()> {
        let all = sql(self.db.transaction())?;
        sql(all.execute("delete from auto_playlists", []))?;
        for p in lists {
            let tracks = serde_json::to_string(&p.tracks).map_err(|e| e.to_string())?;
            sql(all.execute(
                "insert into auto_playlists (name, kind, day, track_ids, subtitle) values (?1, ?2, ?3, ?4, ?5)",
                [&p.name, &p.kind, day, &tracks, &p.subtitle],
            ))?;
        }
        sql(all.commit())
    }
}

/// os.path.normcase: Windows paths compare without case and with one kind of slash.
pub fn normcase(path: &str) -> String {
    if cfg!(windows) {
        path.replace('/', "\\").to_lowercase()
    } else {
        path.to_string()
    }
}

pub fn path_key(path: &str) -> String {
    let full = std::path::absolute(path)
        .map(|p| {
            if cfg!(windows) {
                return p;
            }
            p.components().fold(std::path::PathBuf::new(), |mut out, part| {
                if part == std::path::Component::ParentDir {
                    out.pop();
                } else {
                    out.push(part);
                }
                out
            })
        })
        .map(|p| p.to_string_lossy().into_owned())
        .unwrap_or_else(|_| path.to_string());
    let mut key = normcase(&full);
    while key.len() > 1 && key.ends_with(std::path::MAIN_SEPARATOR) && !key[..key.len() - 1].ends_with(':') {
        key.pop();
    }
    key
}

/// The lines of a file as Python's text mode splits them: CR, LF or both.
pub fn text_lines(text: &str) -> impl Iterator<Item = &str> {
    text.split(['\n', '\r']).filter(|l| !l.is_empty())
}

/// The music folders, ready to test songs against (none: every song counts).
pub struct Roots(Vec<String>);

impl Roots {
    pub fn new(paths: &[String]) -> Roots {
        Roots(paths.iter().map(|p| path_key(p)).collect())
    }

    pub fn holds(&self, path: &str) -> bool {
        if self.0.is_empty() {
            return true;
        }
        let target = path_key(path);
        self.0.iter().any(|root| {
            target == *root
                || target.starts_with(&format!("{}{}", root.trim_end_matches(['\\', '/']), std::path::MAIN_SEPARATOR))
        })
    }
}

/// The text of a file, or "" when there is none. A BOM from Notepad is dropped.
pub fn read_text(path: &Path) -> String {
    let bytes = std::fs::read(path).unwrap_or_default();
    let text = String::from_utf8_lossy(&bytes);
    text.strip_prefix('\u{feff}').unwrap_or(&text).to_string()
}

pub fn read_roots(data_dir: &Path) -> Vec<String> {
    let list = data_dir.join("music_dirs.txt");
    if !list.is_file() {
        return Vec::new();
    }
    let folders: Vec<String> = text_lines(&read_text(&list))
        .map(str::trim)
        .filter(|l| !l.is_empty() && !l.starts_with('#') && Path::new(l).is_dir())
        .map(String::from)
        .collect();
    let inside = Roots::new(&folders);
    let mut roots = folders.clone();
    for line in text_lines(&read_text(&data_dir.join("added_songs.tsv"))) {
        let row: Vec<&str> = line.split('\t').collect();
        if row.len() > 1
            && row[0] == "T"
            && Path::new(row[1]).is_file()
            && !(!folders.is_empty() && inside.holds(row[1]))
        {
            roots.push(row[1].to_string());
        }
    }
    if roots.is_empty() {
        roots.push(list.to_string_lossy().into_owned()); // every folder removed: hold no song, not every song
    }
    roots
}

/// known: what feelings.py looked up, for songs the lyrics say nothing about.
pub fn attach_feelings(tracks: &mut [Track], data_dir: &Path, known: &serde_json::Value) {
    let mut index: HashMap<String, String> = HashMap::new();
    for line in text_lines(&read_text(&data_dir.join("lyrics").join("index.tsv"))) {
        if let Some((song, file)) = line.split_once('\t') {
            if !song.is_empty() && !file.is_empty() {
                index.insert(normcase(song), file.to_string());
            }
        }
    }
    for t in tracks {
        let key = normcase(&t.id);
        let mut feeling = index
            .get(&key)
            .and_then(|file| std::fs::read(file).ok())
            .and_then(|bytes| lyric_feeling(&String::from_utf8_lossy(&bytes)))
            .map(String::from);
        if feeling.is_none() {
            feeling = known
                .get(&key)
                .and_then(|v| v.as_str())
                .filter(|f| ["heartbreak", "love", "neutral"].contains(f))
                .map(String::from);
        }
        if feeling.is_some() {
            t.feeling = feeling;
        }
    }
}

/// taste.Taste(store, now): the songs still on disk and inside the music folders, with what their lyrics say.
pub fn load_taste(store: &Store, data_dir: &Path, now: f64) -> Result<Taste> {
    let roots = Roots::new(&read_roots(data_dir));
    let mut tracks = store.tracks()?;
    tracks.retain(|t| Path::new(&t.id).is_file() && roots.holds(&t.id));
    let known = serde_json::from_str(&read_text(&data_dir.join("feelings.json"))).unwrap_or_default();
    attach_feelings(&mut tracks, data_dir, &known);
    Ok(Taste::new(tracks, store.plays()?, now))
}
