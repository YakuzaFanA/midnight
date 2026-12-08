import os

import art
import feelings
import covers
import bpm
import library
import likes
import lyrics
from datafile import data_dir, online
from ingest import ingest
from store import Store


SCAN_BATCH = 120


def sync(store, plays_path, analyze=bpm.estimate_file, roots=()):
    """Imports new plays and likes, adds songs from the music folders, then measures tempos and finds covers for a batch of songs.

    A big library fills in over several runs. Returns (plays added, tempos found)."""
    added = ingest(store, plays_path)
    likes.ingest(store, os.path.join(os.path.dirname(plays_path), 'likes.jsonl'))
    library.scan(store, roots)
    likes.apply_hearts(store, os.path.join(os.path.dirname(plays_path), 'likes.txt'))
    found = len(bpm.scan(store, analyze, limit=SCAN_BATCH))
    art.scan(store, os.path.join(os.path.dirname(plays_path), 'art'), limit=SCAN_BATCH)
    return added, found


def main():
    import export

    folder = data_dir()
    roots_file = os.path.join(folder, library.ROOTS_FILE)
    if not os.path.exists(roots_file):
        with open(roots_file, 'w', encoding='utf-8') as f:
            f.write('# One music folder per line. The engine adds every song it finds in them.\n')
            f.write(os.path.join(os.path.expanduser('~'), 'Music') + '\n')
    store = Store(os.path.join(folder, 'taste.db'))
    try:
        added, found = sync(store, os.path.join(folder, 'plays.jsonl'), roots=library.read_roots(folder))
    finally:
        store.close()
    export.export_all(folder)
    if online():
        lyrics.spawn_fill()
        covers.spawn_fill()
        feelings.spawn_fill()
    print(f'Midnight: {added} new plays, {found} tempos measured, home.tsv written')


if __name__ == '__main__':
    main()
