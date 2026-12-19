import os

import art
import artistinfo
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


def _windows_music_folder():
    """Windows' known Music folder via SHGetKnownFolderPath(FOLDERID_Music), or None."""
    if os.name != 'nt':
        return None
    import ctypes
    from ctypes import wintypes

    class _GUID(ctypes.Structure):
        _fields_ = [
            ('Data1', ctypes.c_uint32),
            ('Data2', ctypes.c_uint16),
            ('Data3', ctypes.c_uint16),
            ('Data4', ctypes.c_ubyte * 8),
        ]

    # FOLDERID_Music = {4BD8D571-6D19-48D3-BE97-422220080E43}
    folder_id = _GUID(0x4BD8D571, 0x6D19, 0x48D3, (ctypes.c_ubyte * 8)(0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43))
    sh_get = ctypes.WinDLL('shell32').SHGetKnownFolderPath
    sh_get.argtypes = [ctypes.POINTER(_GUID), wintypes.DWORD, wintypes.HANDLE, ctypes.POINTER(ctypes.c_void_p)]
    sh_get.restype = ctypes.c_long
    co_free = ctypes.WinDLL('ole32').CoTaskMemFree
    co_free.argtypes = [ctypes.c_void_p]
    co_free.restype = None
    ptr = ctypes.c_void_p()
    try:
        if sh_get(ctypes.byref(folder_id), 0, None, ctypes.byref(ptr)) != 0 or not ptr.value:
            return None
        return ctypes.wstring_at(ptr.value) or None
    finally:
        if ptr.value:
            co_free(ptr)


def default_music_folder():
    try:
        folder = _windows_music_folder()
        if folder:
            return folder
    except OSError:
        pass
    return os.path.join(os.path.expanduser('~'), 'Music')


def main():
    import export

    folder = data_dir()
    roots_file = os.path.join(folder, library.ROOTS_FILE)
    if not os.path.exists(roots_file):
        with open(roots_file, 'w', encoding='utf-8') as f:
            f.write('# One music folder per line. The engine adds every song it finds in them.\n')
            f.write(default_music_folder() + '\n')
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
        artistinfo.spawn_fill()
    print(f'Midnight: {added} new plays, {found} tempos measured, home.tsv written')


if __name__ == '__main__':
    main()
