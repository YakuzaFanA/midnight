"""Names that mean the same thing: an album with and without a remaster note, one artist written two ways."""
import os
import re
import unicodedata
from collections import defaultdict

from taste import artist_key

ALIASES = 'artist_aliases.tsv'   # the owner's own merges: two names a line, separated by a tab
MIN_ALBUM_TRACKS = 4             # an album needs this many songs before its spellings are trusted to be one artist

# (2020 Remastered), [Deluxe Edition], (+1; 2018 Remaster), (1984): notes in brackets about the release, not the album
_NOTE = re.compile(r'\s*[\(\[][^)\]]*?(?:remaster|deluxe|expanded|anniversary|edition|bonus|mono|stereo|\b(?:19|20)\d\d\b)[^)\]]*[\)\]]',
                   re.I)
_NATIVE = re.compile(r'[぀-ヿ㐀-鿿가-힯]')


def album_key(album):
    """The album compared without case, spacing or release notes, so the 2020 remaster counts as the album."""
    name = unicodedata.normalize('NFKC', album or '')
    return ' '.join(_NOTE.sub('', name).split()).lower()


def _owner_merges(data_dir):
    merges = {}
    try:
        with open(os.path.join(data_dir, ALIASES), encoding='utf-8') as f:
            for line in f:
                names = [artist_key({'artist': n}) for n in line.rstrip('\r\n').split('\t')]
                if len(names) >= 2 and all(names):
                    for other in names[1:]:
                        merges[other] = names[0]
    except OSError:
        pass
    return merges


def artist_aliases(tracks, data_dir=None):
    """Maps an artist key to the key it counts as. Two ways to merge: the owner's artist_aliases.tsv, and one album
    that holds the same artist in native script and in Latin letters (山下達郎 and Tatsuro Yamashita on one album)."""
    merged = _owner_merges(data_dir) if data_dir else {}
    albums = defaultdict(lambda: defaultdict(int))
    for t in tracks:
        name, album = artist_key(t), album_key(t.get('album'))
        if name and album:
            albums[album][name] += 1
    for names in albums.values():
        native = [n for n in names if _NATIVE.search(n)]
        latin = [n for n in names if not _NATIVE.search(n)]
        if len(native) == 1 and len(latin) == 1 and sum(names.values()) >= MIN_ALBUM_TRACKS:
            merged.setdefault(native[0], latin[0])
    return {k: _resolve(merged, k) for k in merged}


def _resolve(merged, key):
    seen = set()
    while key in merged and key not in seen:   # a chain (a to b, b to c) ends at the last name; a loop stops
        seen.add(key)
        key = merged[key]
    return key
