"""Song titles and artist names the way a host would say them, so the English-only voice does not stumble:
Japanese becomes romaji, other scripts and accents become plain letters, several artists become "A and B",
and tags like "(feat. X)" or "- 2011 Remaster" are dropped."""
import re

try:
    import pykakasi
    _KAKASI = pykakasi.kakasi()
except Exception:  # the voice still works without it; Japanese names are then left out of the line
    _KAKASI = None
try:
    from anyascii import anyascii
except Exception:
    anyascii = None

JAPANESE = re.compile(r'[぀-ヿ㐀-䶿一-鿿ｦ-ﾟ]')
NON_LATIN = re.compile(r'[^\x00-ɏ‘-‟…]')
LONG_VOWEL = re.compile(r'([aeiou])\1|ou(?=[^aeiou]|$)')
DROP_PAREN = re.compile(r'\s*[(\[][^)\]]*\b(feat\.?|ft\.|featuring|with|remaster(ed)?|from|soundtrack|version|ver\.?|acoustic|tv size|instrumental|inst\.?|demo|edit|mono|'
                        r'stereo|bonus|live|deluxe|new take|prod\.?)\b[^)\]]*[)\]]', re.IGNORECASE)
DROP_SUFFIX = re.compile(r'\s+-\s+[^-]*\b(remaster(ed)?|version|edit|live|mono|stereo|mix)\b.*$', re.IGNORECASE)
FEAT = re.compile(r'\s+(?:feat\.?|ft\.|featuring|with|x)\s+', re.IGNORECASE)
JOINED_NAMES = {'earth, wind & fire', 'crosby, stills, nash & young', 'crosby, stills & nash', 'emerson, lake & palmer',
                'blood, sweat & tears', 'peter, paul and mary', 'peter, paul & mary'}


def _romaji(text):
    if _KAKASI is None:
        return ''
    words = []
    for token in _KAKASI.convert(text):
        word = token['hepburn'] if JAPANESE.search(token['orig']) else token['orig']
        word = LONG_VOWEL.sub(lambda m: m.group(0)[0], word.replace('・', ' '))
        words.append(word)
    out = ' '.join(w for w in ' '.join(words).split())
    return ' '.join(w[:1].upper() + w[1:] if w.islower() else w for w in out.split())


def plain(text):
    """Letters the voice can read: romaji for Japanese, plain letters for other scripts and accents."""
    text = (text or '').replace('’', "'").replace('‘', "'").replace('“', '"').replace('”', '"')
    if JAPANESE.search(text):
        text = re.sub(r'[　-ヿ㐀-䶿一-鿿＀-￯]+', lambda m: ' ' + _romaji(m.group(0)) + ' ', text)
    if anyascii is not None:
        text = re.sub(r'[^\x00-\x7f]+', _ascii, text)
    return re.sub(r'\s+', ' ', text).strip()


def _ascii(match):
    """Accents dropped (é -> e); other scripts spelled in Latin letters, as one capitalised word (강남 -> Gangnam)."""
    chunk = match.group(0)
    latin = anyascii(chunk)
    return latin.capitalize() if NON_LATIN.search(chunk) else latin


def _calm_caps(text):
    """ALL-CAPS words read as words, not spelled out: MISTY MAUVE -> Misty Mauve, CAT'S EYE -> Cat's Eye. Short
    words without a vowel and dotted ones (APT., H.E.R.) stay as they are."""
    def calm(m):
        word = m.group(0)
        return word.capitalize() if re.search(r'[AEIOUY]', word) else word
    text = re.sub(r"\b[A-Z][A-Z']{2,}\b(?!\.)", calm, text)
    # Common two-letter words too (RIDE ON TIME -> Ride On Time), but not names like LA or AI
    return re.sub(r'\b(?:ON|IN|OF|TO|MY|ME|BE|IS|IT|AT|AS|BY|DO|GO|NO|SO|UP|WE|OR|AN|IF|HE)\b(?!\.)',
                  lambda m: m.group(0).capitalize(), text)


def title(raw):
    """The song title as said on air, or '' when nothing readable is left."""
    text = KNOWN_NAMES.get((raw or '').strip(), (raw or '').strip())
    if NON_LATIN.search(text) and not JAPANESE.search(text):
        # A translation in brackets next to a readable title: say only the readable part
        latin = re.sub(r'\s*[(\[][^)\]]*[)\]]', '', text)
        if latin.strip() and not NON_LATIN.search(latin):
            text = latin
    # A Japanese subtitle after a readable title (FIRST LUCK -初めての幸運-): only the readable title is said; the long
    # romaji garbled the end of the line
    main = re.sub(r'\s*(?:-[^-]*-|[(\[（][^)\]）]*[)\]）]|\s-\s.*)\s*$', '', text)
    if main != text and re.search('[A-Za-z]', main) and not JAPANESE.search(main) and JAPANESE.search(text[len(main):]):
        text = main
    text = DROP_SUFFIX.sub('', DROP_PAREN.sub('', text))
    return _calm_caps(plain(text)).strip(' -')


def artists(raw):
    """The separate artists in a tag: 'A;B', 'A, B', 'A feat. B' -> ['A', 'B']. Names that contain a comma
    (Tyler, The Creator; Earth, Wind & Fire) stay whole."""
    text = (raw or '').strip()
    if not text:
        return []
    if text.lower() in JOINED_NAMES:
        return [text]
    # A credit in brackets ("Goro Majima(Hidenari Ugaki)") is not said
    text = re.sub(r'\s*[(\[（][^)\]）]*[)\]）]', '', text).strip() or text
    parts = []
    for chunk in re.split(r'\s*;\s*|\s+/\s+', text):
        for piece in FEAT.split(chunk):
            names = [n.strip() for n in piece.split(',') if n.strip()]
            for name in names:
                if parts and name.lower().startswith('the ') and len(names) > 1:
                    parts[-1] = parts[-1] + ', ' + name
                else:
                    parts.append(name)
    seen, out = set(), []
    for name in parts:
        if name.lower() not in seen:
            seen.add(name.lower())
            out.append(name)
    return out


KANJI_NAME = re.compile(r'^[一-鿿]{4}$')
# Names whose kanji the converter reads wrong, as they are known in English.
KNOWN_NAMES = {'高中正義': 'Masayoshi Takanaka', '東北新幹線': 'Tohoku Shinkansen', '竹内まりや': 'Mariya Takeuchi',
               '大貫妙子': 'Taeko Onuki', '松原正樹': 'Masaki Matsubara'}


def _person(name):
    """A known name as it is said in English; a four-kanji name as given name then family name, the way English
    listings write it: 山下達郎 -> Tatsuro Yamashita."""
    if name in KNOWN_NAMES:
        return KNOWN_NAMES[name]
    if KANJI_NAME.match(name):
        return _romaji(name[2:]) + ' ' + _romaji(name[:2])
    return name


def artist(raw):
    """The artists as said on air: 'A', 'A and B', 'A, B, and C', or 'A, B, and more'."""
    names = [n for n in (_calm_caps(plain(_person(name))).replace(' & ', ' and ') for name in artists(raw)) if n]
    if len(names) <= 1:
        return names[0] if names else ''
    if len(names) == 2:
        return f'{names[0]} and {names[1]}'
    if len(names) == 3:
        return f'{names[0]}, {names[1]}, and {names[2]}'
    return f'{names[0]}, {names[1]}, and more'


def first_artist(raw):
    names = artists(raw)
    return names[0].lower() if names else ''
