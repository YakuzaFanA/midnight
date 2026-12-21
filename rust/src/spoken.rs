//! The parts of engine/spoken.py the lookups need: artist names split and written in plain letters.
//! No romaji here (the converter is GPL): Japanese is left out, as the Python does without pykakasi.

use regex::Regex;
use std::sync::LazyLock;

macro_rules! regex {
    ($pattern:expr) => {{
        static RE: LazyLock<Regex> = LazyLock::new(|| Regex::new($pattern).unwrap());
        &*RE
    }};
}

const JOINED_NAMES: [&str; 7] = [
    "earth, wind & fire",
    "crosby, stills, nash & young",
    "crosby, stills & nash",
    "emerson, lake & palmer",
    "blood, sweat & tears",
    "peter, paul and mary",
    "peter, paul & mary",
];
const KNOWN_NAMES: [(&str, &str); 5] = [
    ("高中正義", "Masayoshi Takanaka"),
    ("東北新幹線", "Tohoku Shinkansen"),
    ("竹内まりや", "Mariya Takeuchi"),
    ("大貫妙子", "Taeko Onuki"),
    ("松原正樹", "Masaki Matsubara"),
];

/// The separate artists in a tag: "A;B", "A, B", "A feat. B". Names with a comma ("Tyler, The Creator") stay whole.
pub fn artists(raw: &str) -> Vec<String> {
    let text = raw.trim();
    if text.is_empty() {
        return Vec::new();
    }
    if JOINED_NAMES.contains(&text.to_lowercase().as_str()) {
        return vec![text.to_string()];
    }
    let without = regex!(r"\s*[(\[（][^)\]）]*[)\]）]").replace_all(text, "").trim().to_string();
    let text = if without.is_empty() { text.to_string() } else { without };
    let mut parts: Vec<String> = Vec::new();
    for chunk in regex!(r"\s*;\s*|\s+/\s+").split(&text) {
        for piece in regex!(r"(?i)\s+(?:feat\.?|ft\.|featuring|with|x)\s+").split(chunk) {
            let names: Vec<&str> = piece.split(',').map(str::trim).filter(|n| !n.is_empty()).collect();
            for name in &names {
                match parts.last_mut() {
                    Some(last) if name.to_lowercase().starts_with("the ") && names.len() > 1 => {
                        *last = format!("{last}, {name}");
                    }
                    _ => parts.push(name.to_string()),
                }
            }
        }
    }
    let mut seen = std::collections::HashSet::new();
    parts.retain(|n| seen.insert(n.to_lowercase()));
    parts
}

fn plain(text: &str) -> String {
    let mut text = text.replace(['’', '‘'], "'").replace(['“', '”'], "\"");
    if regex!(r"[぀-ヿ㐀-䶿一-鿿ｦ-ﾟ]").is_match(&text) {
        text = regex!(r"[　-ヿ㐀-䶿一-鿿\x{FF00}-\x{FFEF}]+").replace_all(&text, "  ").into_owned();
    }
    let text = regex!(r"[^\x00-\x7f]+").replace_all(&text, |found: &regex::Captures| {
        let chunk = &found[0];
        let latin = any_ascii::any_ascii(chunk);
        // other scripts are spelled as one capitalised word; accents are just dropped
        if regex!(r"[^\x00-\x{24F}\x{2018}-\x{201F}…]").is_match(chunk) {
            capitalize(&latin)
        } else {
            latin
        }
    });
    regex!(r"\s+").replace_all(&text, " ").trim().to_string()
}

fn capitalize(word: &str) -> String {
    let mut chars = word.chars();
    match chars.next() {
        Some(first) => first.to_uppercase().collect::<String>() + &chars.as_str().to_lowercase(),
        None => String::new(),
    }
}

/// Changes every match that no dot follows (APT. and H.E.R. stay as they are).
fn undotted(text: &str, pattern: &Regex, change: impl Fn(&str) -> String) -> String {
    pattern
        .replace_all(text, |found: &regex::Captures| {
            let word = found.get(0).map_or((0, ""), |m| (m.end(), m.as_str()));
            if text[word.0..].starts_with('.') {
                word.1.to_string()
            } else {
                change(word.1)
            }
        })
        .into_owned()
}

/// ALL-CAPS words read as words, except short ones without a vowel.
fn calm_caps(text: &str) -> String {
    let text = undotted(text, regex!(r"\b[A-Z][A-Z']{2,}\b"), |w| {
        if w.contains(['A', 'E', 'I', 'O', 'U', 'Y']) {
            capitalize(w)
        } else {
            w.to_string()
        }
    });
    let short = regex!(r"\b(?:ON|IN|OF|TO|MY|ME|BE|IS|IT|AT|AS|BY|DO|GO|NO|SO|UP|WE|OR|AN|IF|HE)\b");
    undotted(&text, short, capitalize)
}

/// The artists as said on air: "A", "A and B", "A, B, and C", or "A, B, and more".
pub fn artist(raw: &str) -> String {
    let names: Vec<String> = artists(raw)
        .iter()
        .map(|name| {
            let known = KNOWN_NAMES.iter().find(|(k, _)| k == name).map_or(name.as_str(), |(_, v)| v);
            calm_caps(&plain(known)).replace(" & ", " and ")
        })
        .filter(|n| !n.is_empty())
        .collect();
    match names.as_slice() {
        [] => String::new(),
        [a] => a.clone(),
        [a, b] => format!("{a} and {b}"),
        [a, b, c] => format!("{a}, {b}, and {c}"),
        [a, b, ..] => format!("{a}, {b}, and more"),
    }
}
