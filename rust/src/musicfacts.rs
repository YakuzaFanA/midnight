//! engine/musicfacts.py: facts about artists and songs from MusicBrainz and English Wikipedia.
//! The DJ's fun facts (learn, grounded) come with the DJ text.

use crate::library::Result;
use crate::web::{self, Web};
use regex::Regex;
use serde_json::{Map, Value};
use std::sync::LazyLock;

const MB: &str = "https://musicbrainz.org/ws/2/";
const SOURCE_CHARS: usize = 6000;

pub fn key(text: &str) -> String {
    static SPACES: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+").unwrap());
    let lower = text.replace(['’', '‘', '`'], "'").trim().to_lowercase();
    SPACES.replace_all(&lower, " ").into_owned()
}

/// GET with a retry when the service is busy. None on 404, Err on failure.
pub fn get(web: &Web, url: &str) -> Result<Option<Value>> {
    web.json(url, &[429, 503], 400_000)
}

/// A MusicBrainz query, at its pace of about one a second.
pub fn musicbrainz_get(web: &Web, path: &str, pairs: &[(&str, &str)]) -> Result<Option<Value>> {
    web.pause(1.5);
    let mut all = pairs.to_vec();
    all.push(("fmt", "json"));
    get(web, &format!("{MB}{path}?{}", web::query(&all)))
}

pub fn quoted(text: &str) -> String {
    text.replace(['\\', '"'], " ")
}

pub fn text<'a>(value: &'a Value, name: &str) -> &'a str {
    value[name].as_str().unwrap_or("")
}

pub fn list<'a>(value: &'a Option<Value>, path: &str) -> &'a [Value] {
    value.as_ref().and_then(|v| v.pointer(path)).and_then(Value::as_array).map(Vec::as_slice).unwrap_or_default()
}

/// The extract of the first page in a Wikipedia answer that has one.
pub fn extract(answer: &Option<Value>) -> String {
    answer
        .as_ref()
        .and_then(|a| a.pointer("/query/pages"))
        .and_then(Value::as_object)
        .and_then(|pages| pages.values().map(|p| text(p, "extract")).find(|e| !e.is_empty()))
        .unwrap_or("")
        .to_string()
}

fn without_brackets(text: &str) -> String {
    static NOTE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*[(\[].*?[)\]]").unwrap());
    NOTE.replace_all(text, "").into_owned()
}

/// MusicBrainz facts about an artist, or nothing. Among artists sharing the name, the one that recorded a title.
pub fn lookup_artist(web: &Web, name: &str, titles: &[&str]) -> Result<Map<String, Value>> {
    let query = format!("artist:\"{0}\" OR alias:\"{0}\"", quoted(name));
    let answer = musicbrainz_get(web, "artist", &[("query", &query), ("limit", "5")])?;
    let found = list(&answer, "/artists");
    let score = |a: &Value| a["score"].as_f64().unwrap_or(0.0);
    let same: Vec<&Value> = found.iter().filter(|a| key(text(a, "name")) == key(name) && score(a) >= 70.0).collect();
    let mut best = None;
    if !titles.is_empty() && same.len() > 1 {
        'artists: for artist in same {
            for title in titles.iter().take(2) {
                if lookup_year(web, text(artist, "id"), title)?.is_some() {
                    best = Some(artist);
                    break 'artists;
                }
            }
        }
    } else {
        best = found.first().filter(|a| score(a) >= 95.0);
    }
    let Some(best) = best else { return Ok(Map::new()) };
    let id = text(best, "id");
    let data = musicbrainz_get(web, &format!("artist/{id}"), &[("inc", "url-rels")])?.unwrap_or_default();
    let mut links: Vec<(&str, &str)> = Vec::new();
    for link in data["relations"].as_array().into_iter().flatten() {
        let kind = text(link, "type");
        if link["ended"].as_bool() != Some(true) && !links.iter().any(|(k, _)| *k == kind) {
            links.push((kind, text(&link["url"], "resource")));
        }
    }
    let link = |kind: &str| links.iter().find(|(k, _)| *k == kind).map_or("", |(_, v)| v);
    let begin: String = text(&data["life-span"], "begin").chars().take(4).collect();
    let mut out = Map::new();
    let fields = [
        ("mbid", id),
        ("type", text(&data, "type")),
        ("area", text(&data["area"], "name")),
        ("begin_area", text(&data["begin-area"], "name")),
        ("begin", begin.as_str()),
        ("homepage", link("official homepage")),
        ("wikidata", link("wikidata")),
        ("discogs", link("discogs")),
    ];
    for (name, value) in fields {
        if !value.is_empty() {
            out.insert(name.to_string(), Value::from(value));
        }
    }
    if data["life-span"]["ended"].as_bool() == Some(true) {
        out.insert("ended".to_string(), Value::from(true));
    }
    Ok(out)
}

/// The first release year of a song by this artist.
pub fn lookup_year(web: &Web, mbid: &str, title: &str) -> Result<Option<String>> {
    let query = format!("recording:\"{}\" AND arid:{mbid}", quoted(title));
    let answer = musicbrainz_get(web, "recording", &[("query", &query), ("limit", "25")])?;
    let wanted = key(&without_brackets(title));
    Ok(list(&answer, "/recordings")
        .iter()
        .filter(|r| !text(r, "first-release-date").is_empty() && key(&without_brackets(text(r, "title"))) == wanted)
        .map(|r| text(r, "first-release-date").chars().take(4).collect::<String>())
        .min())
}

fn wikipedia(web: &Web, pairs: &[(&str, &str)]) -> Result<Option<Value>> {
    get(web, &format!("https://en.wikipedia.org/w/api.php?{}", web::query(pairs)))
}

/// The artist's Wikipedia article: only one named exactly like the artist, about someone who makes music.
pub fn sources(web: &Web, name: &str) -> Result<Option<String>> {
    static MAKES_MUSIC: LazyLock<Regex> = LazyLock::new(|| {
        Regex::new(r"(?i)\b(band|singer|musician|rapper|songwriter|producer|composer|duo|DJ|group|orchestra)\b")
            .unwrap()
    });
    static BRACKET: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*\(.*?\)").unwrap());
    static HEADING: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\n=+ .*? =+\n").unwrap());
    static SPACES: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+").unwrap());
    let search = format!("{} music artist", quoted(name));
    let hits = wikipedia(
        web,
        &[("action", "query"), ("list", "search"), ("srlimit", "5"), ("format", "json"), ("srsearch", &search)],
    )?;
    for hit in list(&hits, "/query/search") {
        let title = text(hit, "title");
        if key(&BRACKET.replace_all(title, "")) != key(name) {
            continue;
        }
        let article = extract(&wikipedia(
            web,
            &[
                ("action", "query"),
                ("prop", "extracts"),
                ("explaintext", "1"),
                ("format", "json"),
                ("redirects", "1"),
                ("titles", title),
            ],
        )?);
        if MAKES_MUSIC.is_match(&article.chars().take(400).collect::<String>()) {
            let joined = HEADING.replace_all(&article, "\n");
            return Ok(Some(SPACES.replace_all(&joined, " ").trim().chars().take(SOURCE_CHARS).collect()));
        }
    }
    Ok(None)
}
