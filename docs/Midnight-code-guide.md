# Midnight: how the code works

Midnight is one music player in three parts: a Windows app (C++), a Python engine that learns your taste, and an Android app (Kotlin). The desktop app and the phone app share ideas, not code.

## Folders

| Folder | What is in it |
|---|---|
| `app/` | The standalone Windows app: window, audio, playlist and player state |
| `plugin/` | The screen (`ui_view.*`), the glue to the player (`ui_aimp.*`), file reading and saving (`ui_files.cpp`), Discord status |
| `engine/` | Python: taste scoring, mixes, lyrics, covers, tempo, phone sync, DJ voice |
| `android/` | The phone app |
| `installer/` | `pack.py` builds the zip and the Setup exe; `midnight.iss` is the installer script |
| `tools/`, `theme-picker/`, `skin/` | Voice tuning tools, a theme picker page, an old AIMP skin |
| `vendor/` | Third-party libraries (BASS audio, the AIMP SDK headers). Never edited in place |

## The desktop app

**It was written for AIMP first.** Midnight began as an AIMP plugin. When it became its own app, the plugin code was kept, and `app/player.*` now supplies the same interfaces AIMP used to (player, playlists, queue). So `plugin/ui_aimp.cpp` runs unchanged, with or without AIMP.

**Window** (`app/main.cpp`): one window with one canvas that fills it. It also handles start with Windows, single-instance (a second launch finds the first window), and the media keys (`media_controls.cpp`).

**Audio** (`app/audio.cpp`): plays through BASS. Shared output is the normal path. Exclusive mode is tried first when it is turned on; if the device refuses the format, it falls back to shared and writes why into `exclusive.log` in the data folder. Every Audio method runs on the UI thread; BASS's own threads only post messages back to it.

**Player** (`app/player.*`): the playlist, queue, shuffle and repeat. It remembers its state between runs in `app_state.tsv`.

**Screen** (`plugin/ui_view.cpp`, the biggest file): the whole interface is drawn by hand with GDI+, no widget toolkit.
- One `View` class holds all state: current page, scroll, selection, open panels.
- One `Painter` struct draws a frame. `Paint()` clears hit lists, lays out the panels, then draws top bar, sidebar, main page and bottom bar.
- Everything clickable is added with `AddHit(rect, ...)` while drawing. A click walks the hit list from the top and runs the matching `Nav` action. Because the hits are made while painting, what you see is exactly what you can click.
- Pages: Home, Search, Playlist, Liked, Album, Artist, DJ, Settings, Visualizer, Phone sync. `Go(page, ...)` changes page and keeps back/forward history.
- Motion is plain fades and slides (`kPageAnimMs`, ease-out). With animations off, nothing animates.
- The font is Figtree, loaded from `app/fonts`.
- On the Visualizer page, a playlist or search opens inside the Your Library panel (with an X to close it) instead of leaving the page.

**Glue** (`plugin/ui_aimp.cpp`): turns clicks into actions (play, queue, save), starts the Python engine as hidden background processes, reads the data files, and paints the visualizer picture straight to the window from a timer.

**Files** (`plugin/ui_files.cpp`): playlists, likes, music folders and lyric offsets. New files are written next to the old one and swapped in, so a power cut leaves one whole copy.

**Tests:**
- `plugin\build.bat` builds the plugin and `test_ui.exe`. `test_ui` draws pages to PNGs and checks clicks, navigation and animation with a fake clock.
- `app\test_player.bat` runs the player with a stubbed audio layer and fixed-seed random actions.
- `app\test_audio.bat` tests the audio layer.
- `installer\test_pack.py` checks the packaging.

## The engine (Python)

The app starts `engine/sync.py` in the background. One run does this, in order:

1. `ingest` imports new plays from `plays.jsonl`, `likes` imports hearts.
2. `library.scan` adds songs from the music folders.
3. `bpm` measures tempos and `art` finds covers, one batch at a time, so a big library fills in over several runs.
4. `export` writes `home.tsv`, the file the screen reads (playlists and tracks).
5. If online lookups are on: `lyrics`, `covers` and `feelings` run slowly in the background.

Everything is stored in `taste.db` (`store.py`) and in small files in the data folder.

**Taste** (`taste.py`, `autolists.py`): scores each song from how much you listened, how recently, skips and likes. It builds the 13 moods, Daily Mixes and Smart Shuffle. Mood fit also looks at tempo and at what the lyrics are about. Smart Shuffle spreads artists, avoids big tempo and genre jumps, and drops songs you keep skipping.

**Lyrics** (`lyrics.py`): tags first, then LRCLIB (only artist, title, album and length are sent). Timed lyrics are saved as `.lrc`, plain ones as `.txt`, and `lyrics/index.tsv` points each song at its file. The screen adds a 0.2 s lead and a saved per-song offset (`lyrics_offsets.tsv`).

**Covers** (`covers.py`, `art.py`): embedded art, then folder art, then web covers (iTunes, MusicBrainz). Web covers also feed the Discord status.

**Phone sync** (`phone_sync.py`): a short-lived server on your home network. The phone types a code once; later syncs just work. It stops after too many wrong codes.

**DJ** (`dj.py`, `djlines.py`, `djfacts.py`, `musicfacts.py`, `djcache.py`, `voice_base.py` and the voice servers): picks a song order, writes a short line from true facts (your plays, release year, tempo), and speaks it with a local voice. Lines are prepared ahead of time so the DJ never waits. Nothing is made up: a line only uses a fact that is in the data.

**Privacy rule:** only artist, album, song title (and length for lyrics) ever leave the PC, only to iTunes, MusicBrainz, LRCLIB and Wikipedia. With online lookups off, no network request is made.

## Data folder

`%APPDATA%\Midnight` (or the folder in `MIDNIGHT_DIR`). Main files:

- `home.tsv`: playlists and tracks the screen reads
- `plays.jsonl`, `likes.jsonl`, `likes.txt`: your history
- `taste.db`: the engine's database
- `lyrics\`, `lyrics_offsets.tsv`: lyric files and your timing fixes
- `art\`, `covers.json`, `covers.tsv`: covers
- `app_state.tsv`: what the player remembers
- `dj_*`, `music_facts.json`, `feelings.json`: DJ and song facts
- `exclusive.log`: why exclusive mode did or did not work
- `phone_sync_*`: phone sync keys and state

## The Android app

Kotlin and Compose, in `android/app/src/main/java/app/midnight/player/`:

- `scan/`: finds songs through the system folder picker (no storage permission) and reads tags
- `data/`: library, models, backup and restore
- `taste/`: the same ideas as the desktop engine, written in Kotlin (taste scores, moods, mixes, smart shuffle, lyrics, playlist suggestions)
- `playback/`: the playback service and the connection the screens use
- `net/`: the online lookups
- `ui/`: screens, theme, covers, audio output picker

The desktop and the phone keep the same behaviour, but each is built on its own. Features are not mirrored on purpose.

## Building and shipping

- `app\build.bat` builds `Midnight.exe` and copies the BASS DLLs and fonts next to it.
- `installer\pack.py <version>` builds `Midnight-Portable.zip` and `MidnightSetup.exe`, and checks that no personal data is inside.

## Rules the code follows

Written in `DESIGN.md` and the project's working rules: no neon or glow, no AI art (icons come from open sets), plain motion, saved files stay readable by older builds, and a change is done only when it has been run and seen working.
