//! engine/artistinfo.py: "About the artist": facts from MusicBrainz, and an introduction from English Wikipedia,
//! else the artist's own website, else Discogs.

use crate::datafile::{self, online, read_json_kept, write_json, write_text};
use crate::library::{Result, Store};
use crate::musicfacts::{self as facts, key, text};
use crate::spoken;
use crate::taste::Track;
use crate::web::{self, Canned, Web};
use indexmap::IndexMap;
use regex::Regex;
use serde::Deserialize;
use serde_json::{json, Map, Value};
use std::collections::{HashMap, VecDeque};
use std::path::{Path, PathBuf};
use std::sync::LazyLock;
use std::thread::ScopedJoinHandle;

const BIO_CHARS: usize = 420;
const BUDGET: u64 = 1800;
const TEXT_THREADS: usize = 2; // more gets refused by Wikipedia
const BATCH: usize = 20;
const RETRY_DAYS: f64 = 30.0;

macro_rules! regex {
    ($pattern:expr) => {{
        static RE: LazyLock<Regex> = LazyLock::new(|| Regex::new($pattern).unwrap());
        &*RE
    }};
}

fn spaced(text: &str) -> String {
    text.split_whitespace().collect::<Vec<_>>().join(" ")
}

/// The first sentences of an article, up to BIO_CHARS characters.
fn intro(text: &str) -> String {
    let text = spaced(text);
    let Some((cut_at, _)) = text.char_indices().nth(BIO_CHARS) else { return text };
    let cut = &text[..cut_at];
    match cut.rfind(". ") {
        Some(end) if cut[..end].chars().count() > 80 => cut[..end + 1].to_string(),
        _ => format!("{}…", cut.rsplit_once(' ').map_or(cut, |(head, _)| head)),
    }
}

fn wikipedia_api(web: &Web, pairs: &[(&str, &str)]) -> Result<Option<Value>> {
    facts::get(web, &format!("https://en.wikipedia.org/w/api.php?{}", web::query(pairs)))
}

/// The article MusicBrainz links to through Wikidata, else one found by name.
fn wikipedia(web: &Web, info: &Map<String, Value>, name: &str) -> Result<String> {
    let link = info.get("wikidata").and_then(Value::as_str).unwrap_or("");
    if let Some(item) = regex!(r"/(Q\d+)$").captures(link) {
        let item = &item[1];
        let asked = web::query(&[
            ("action", "wbgetentities"),
            ("ids", item),
            ("props", "sitelinks"),
            ("sitefilter", "enwiki"),
            ("format", "json"),
        ]);
        let entity = facts::get(web, &format!("https://www.wikidata.org/w/api.php?{asked}"))?.unwrap_or_default();
        let title = text(&entity["entities"][item]["sitelinks"]["enwiki"], "title");
        if !title.is_empty() {
            let found = facts::extract(&wikipedia_api(
                web,
                &[
                    ("action", "query"),
                    ("prop", "extracts"),
                    ("exintro", "1"),
                    ("explaintext", "1"),
                    ("format", "json"),
                    ("titles", title),
                ],
            )?);
            if !found.is_empty() {
                return Ok(found);
            }
        }
    }
    Ok(facts::sources(web, name)?.unwrap_or_default())
}

/// The first part of the article with exactly each name as its title, for up to BATCH names in one request.
fn intros(web: &Web, names: &[String]) -> Result<HashMap<String, String>> {
    let names: Vec<&str> = names.iter().map(String::as_str).filter(|n| !n.contains('|')).collect();
    let titles = names.join("|");
    let answer = wikipedia_api(
        web,
        &[
            ("action", "query"),
            ("prop", "extracts"),
            ("exintro", "1"),
            ("explaintext", "1"),
            ("exlimit", "20"),
            ("redirects", "1"),
            ("format", "json"),
            ("titles", &titles),
        ],
    )?
    .unwrap_or_default();
    let query = &answer["query"];
    let mut moved = HashMap::new();
    for kind in ["normalized", "redirects"] {
        for entry in query[kind].as_array().into_iter().flatten() {
            moved.insert(text(entry, "from"), text(entry, "to"));
        }
    }
    let pages: HashMap<&str, &str> =
        query["pages"].as_object().into_iter().flatten().map(|(_, p)| (text(p, "title"), text(p, "extract"))).collect();
    let musician = regex!(r"(?i)\b(band|singer|musician|rapper|songwriter|record producer|composer|duo|DJ)\b");
    let mut found = HashMap::new();
    for name in names {
        let title = moved.get(name).copied().unwrap_or(name);
        let page = pages.get(moved.get(title).copied().unwrap_or(title)).copied().unwrap_or("");
        let start: String = page.chars().take(200).collect();
        if musician.is_match(&start) && !start.contains("may refer to") {
            found.insert(name.to_string(), page.to_string());
        }
    }
    Ok(found)
}

/// A page's own description of itself, or "" when it is too short to say anything.
fn description(page: &str) -> String {
    let hidden = regex!(r"(?is)<!--.*?-->|<script\b[^>]*>.*?</script>|<style\b[^>]*>.*?</style>");
    let tag = regex!(r#"(?is)<meta\b((?:"[^"]*"|'[^']*'|[^'">])*)>"#);
    let attribute = regex!(r#"(?s)([^\s"'/=<>]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'>]+)))?"#);
    let mut best = String::new();
    for meta in tag.captures_iter(&hidden.replace_all(page, " ")) {
        let mut attributes = HashMap::new();
        for found in attribute.captures_iter(&meta[1]) {
            let value = found.get(2).or_else(|| found.get(3)).or_else(|| found.get(4)).map_or("", |m| m.as_str());
            attributes.insert(found[1].to_lowercase(), html_escape::decode_html_entities(value).into_owned());
        }
        let named = |n: &str| attributes.get(n).filter(|v| !v.is_empty());
        let kind = named("property").or_else(|| named("name")).map(|k| k.to_lowercase()).unwrap_or_default();
        let content = named("content").cloned().unwrap_or_default();
        if (kind == "og:description" || kind == "description") && content.chars().count() > best.chars().count() {
            best = content;
        }
    }
    let text = spaced(&best);
    if text.chars().count() >= 60 {
        text
    } else {
        String::new()
    }
}

/// The artist's website's description, or "". A dead or odd site is just no answer.
fn website(web: &Web, url: &str) -> String {
    let url = regex!(r"(?i)^http://").replace(url, "https://");
    if !web.public(&url) {
        return String::new();
    }
    let Ok(answer) = web.follow("GET", &url, 300_000, 15, |next| web.public(next)) else { return String::new() };
    if !(200..300).contains(&answer.status) || !answer.content_type.contains("html") {
        return String::new();
    }
    let charset = answer
        .content_type
        .split(';')
        .filter_map(|p| p.trim().split_once('='))
        .find(|(k, _)| k.eq_ignore_ascii_case("charset"))
        .map(|(_, v)| v.trim_matches('"'));
    let encoding = match charset {
        Some(name) => encoding_rs::Encoding::for_label(name.as_bytes()),
        None => Some(encoding_rs::UTF_8),
    };
    let Some(encoding) = encoding else { return String::new() };
    description(&encoding.decode_without_bom_handling(&answer.body).0)
}

fn discogs(web: &Web, url: &str) -> Result<String> {
    let Some(item) = regex!(r"discogs\.com/artist/(\d+)").captures(url) else { return Ok(String::new()) };
    let answer = facts::get(web, &format!("https://api.discogs.com/artists/{}", &item[1]))?.unwrap_or_default();
    let named = regex!(r"\[[alrm]=([^\]]*)\]").replace_all(text(&answer, "profile"), "$1").into_owned();
    Ok(spaced(&regex!(r"\[/?[^\]]*\]").replace_all(&named, "")))
}

/// (introduction, where it is from)
fn about(web: &Web, info: &Map<String, Value>, name: &str) -> Result<(String, &'static str)> {
    let link = |n: &str| info.get(n).and_then(Value::as_str).unwrap_or("");
    let found = intro(&wikipedia(web, info, name)?);
    if !found.is_empty() {
        return Ok((found, "Wikipedia"));
    }
    let found = intro(&website(web, link("homepage")));
    if !found.is_empty() {
        return Ok((found, "the artist's website"));
    }
    let found = intro(&discogs(web, link("discogs"))?);
    Ok(if found.is_empty() { (String::new(), "") } else { (found, "Discogs") })
}

/// "Group • Paris, France • Formed 1993" from what MusicBrainz knows.
fn facts_line(info: &Value) -> String {
    let (kind, begin) = (text(info, "type"), text(info, "begin"));
    let (from, area) = (text(info, "begin_area"), text(info, "area"));
    let place = [from, if area == from { "" } else { area }]
        .into_iter()
        .filter(|p| !p.is_empty())
        .collect::<Vec<_>>()
        .join(", ");
    let when = match begin {
        "" => String::new(),
        _ => format!("{}{begin}", if kind == "Person" { "Born " } else { "Formed " }),
    };
    if place.is_empty() && when.is_empty() {
        return String::new();
    }
    [kind, &place, &when].into_iter().filter(|p| !p.is_empty()).collect::<Vec<_>>().join(" • ")
}

fn name_of(t: &Track) -> String {
    spoken::artists(t.artist.as_deref().unwrap_or("")).into_iter().next().unwrap_or_default()
}

fn table(tracks: &[Track], data: &Map<String, Value>) -> String {
    let mut rows = IndexMap::new();
    for t in tracks {
        let tag = t.artist.as_deref().unwrap_or("");
        let Some(info) = data.get(&key(&name_of(t))) else { continue };
        let (line, bio) = (facts_line(info), text(info, "bio"));
        if (!line.is_empty() || !bio.is_empty()) && !tag.contains(['\t', '\r', '\n']) {
            rows.insert(tag.to_string(), format!("{tag}\t{}\t{bio}\t{}\n", spaced(&line), text(info, "source")));
        }
    }
    rows.values().map(String::as_str).collect()
}

type Introduction = Result<(String, &'static str)>;

struct Saver<'a> {
    dir: &'a Path,
    tracks: &'a [Track],
    now: f64,
    data: Map<String, Value>,
    saved: usize,
    failed: usize,
}

impl Saver<'_> {
    fn store(&self) -> Result<()> {
        write_json(&self.dir.join("artists.json"), &self.data)?;
        write_text(&self.dir.join("artists.tsv"), &table(self.tracks, &self.data))
    }

    fn keep(
        &mut self,
        artist: String,
        mut info: Map<String, Value>,
        work: ScopedJoinHandle<Introduction>,
    ) -> Result<()> {
        let Ok(Ok((mut bio, source))) = work.join() else {
            self.failed += 1;
            return Ok(());
        };
        let mut source = source.to_string();
        self.failed = 0; // only failures in a row mean a service is down
        if bio.is_empty() {
            if let Some(old) = self.data.get(&artist).filter(|o| !text(o, "bio").is_empty()) {
                (bio, source) = (text(old, "bio").to_string(), text(old, "source").to_string());
                // the quick pass's
            }
        }
        info.insert("bio".into(), json!(bio));
        info.insert("source".into(), json!(source));
        info.insert("checked".into(), json!(self.now));
        self.data.insert(artist, Value::Object(info));
        self.saved += 1;
        self.store()?;
        write_text(&self.dir.join("artists.lock"), &std::process::id().to_string())
        // still alive
    }
}

/// Looks up the artists not known yet, the ones played last first. Returns how many were saved.
fn fill(web: &Web, dir: &Path, tracks: &[Track], recent: &HashMap<String, f64>, now: f64) -> Result<usize> {
    let started = std::time::Instant::now();
    let spent = || started.elapsed().as_secs() > BUDGET;
    let data = read_json_kept(&dir.join("artists.json"))?;
    let mut names: IndexMap<String, (String, f64, usize)> = IndexMap::new(); // name, last play, songs
    for t in tracks {
        let name = name_of(t);
        if !name.is_empty() {
            let entry = names.entry(key(&name)).or_insert((name, 0.0, 0));
            entry.1 = entry.1.max(recent.get(&t.id).copied().unwrap_or(0.0));
            entry.2 += 1;
        }
    }
    write_text(&dir.join("artists.tsv"), &table(tracks, &data))?;
    let mut saver = Saver { dir, tracks, now, data, saved: 0, failed: 0 };
    let mut order: Vec<&String> = names.keys().collect();
    order.sort_by(|a, b| names[*b].1.total_cmp(&names[*a].1).then(names[*b].2.cmp(&names[*a].2)));

    // first the Wikipedia introductions by name, twenty to a request, so there is something to read at once
    let new: Vec<&String> = order.iter().copied().filter(|k| !saver.data.contains_key(*k)).collect();
    for group in new.chunks(BATCH) {
        if spent() || !online(dir) {
            break;
        }
        let spoken_names: Vec<String> = group.iter().map(|k| spoken::artist(&names[*k].0)).collect();
        let Ok(texts) = intros(web, &spoken_names) else { break };
        for (artist, spoken_name) in group.iter().zip(&spoken_names) {
            let bio = intro(texts.get(spoken_name).map_or("", String::as_str));
            if !bio.is_empty() {
                let entry = json!({ "bio": bio, "source": "Wikipedia", "quick": true, "checked": now });
                saver.data.insert((*artist).clone(), entry);
            }
        }
        saver.store()?;
    }

    std::thread::scope(|scope| {
        let mut waiting: VecDeque<(String, Map<String, Value>, ScopedJoinHandle<Introduction>)> = VecDeque::new();
        for artist in &order {
            if let Some(entry) = saver.data.get(*artist) {
                let fresh = now - entry["checked"].as_f64().unwrap_or(0.0) < RETRY_DAYS * 86400.0;
                if entry["quick"].as_bool() != Some(true) && (!text(entry, "bio").is_empty() || fresh) {
                    continue;
                }
            }
            while waiting.len() >= TEXT_THREADS || waiting.front().is_some_and(|w| w.2.is_finished()) {
                let Some((name, info, work)) = waiting.pop_front() else { break };
                saver.keep(name, info, work)?;
            }
            if spent() || !online(dir) || saver.failed >= 5 {
                break;
            }
            let titles: Vec<&str> = tracks
                .iter()
                .filter(|t| key(&name_of(t)) == **artist)
                .filter_map(|t| t.title.as_deref())
                .filter(|t| !t.is_empty())
                .collect();
            let Ok(info) = facts::lookup_artist(web, &names[*artist].0, &titles) else {
                saver.failed += 1;
                continue;
            };
            let (spoken_name, asked) = (spoken::artist(&names[*artist].0), info.clone());
            let work = scope.spawn(move || about(web, &asked, &spoken_name));
            waiting.push_back(((*artist).clone(), info, work));
        }
        for (name, info, work) in waiting {
            saver.keep(name, info, work)?;
        }
        Ok::<_, String>(())
    })?;
    Ok(saver.saved)
}

#[derive(Deserialize)]
pub struct Request {
    data_dir: PathBuf,
    now: Option<f64>,
    canned: Option<HashMap<String, Canned>>,
}

/// artistinfo.py --library
pub fn run(r: Request) -> Result<Value> {
    let dir = r.data_dir.as_path();
    if !online(dir) {
        return Ok(json!({ "offline": true }));
    }
    let lock = dir.join("artists.lock");
    let Some(held) = datafile::claim(&lock, 15.0 * 60.0)? else { return Ok(json!({ "busy": true })) };
    let web = Web::new(r.canned);
    let now = r.now.unwrap_or_else(datafile::now);
    let done = Store::open(&dir.join("taste.db")).and_then(|store| {
        let mut plays = store.plays()?;
        plays.sort_by(|a, b| a.at.total_cmp(&b.at));
        let recent = plays.into_iter().map(|p| (p.track_id, p.at)).collect();
        fill(&web, dir, &store.tracks()?, &recent, now)
    });
    drop(held);
    Ok(json!({ "saved": done?, "asked": web.seen() }))
}

#[cfg(test)]
mod tests {
    #[test]
    fn page_description() {
        let page = r#"<!-- <meta name="description" content="hidden hidden hidden hidden hidden hidden hidden hidden"> -->
            <meta content="Tom &amp; Jerry are a band from nowhere who have played together for many years." property="og:description">"#;
        let told = "Tom & Jerry are a band from nowhere who have played together for many years.";
        assert_eq!(super::description(page), told);
        assert_eq!(super::description("<meta name=description content=short>"), "");
    }
}
