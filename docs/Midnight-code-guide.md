# Midnight: how the code works

Midnight is a music player in two parts: the app (C++) and an engine that learns your taste. The engine is Rust on Windows and Linux. `linux/` holds an early Linux port of the app. The phone app is not in this repo. The engine has the PC side of phone sync.

## Folders

| Folder | What is in it |
|---|---|
| `app/` | The standalone Windows app: window, audio, playlist and player state |
| `plugin/` | The screen (`ui_view.h` and the sources in `ui_sources.bat`), the glue to the player (`ui_host.*`), file reading and saving (`ui_files.cpp`), Discord status |
| `rust/` | The engine, built as `midnight_taste.dll` (`libmidnight_taste.so` on Linux). See `rust/README.md` |
| `engine/` | The older Python engine, used when the Rust library is missing, plus the DJ voice |
| `installer/` | `pack.py` builds the zip and the Setup exe; `midnight.iss` is the installer script |
| `linux/` | The Linux port. It reuses `app/` and `plugin/` through small patch files and adds its own window (`win_window.cpp`, Qt 6), audio (`audio.cpp` and `bassio.cpp`, BASS in a child process), and `package.sh`, which builds the `.deb`. See `linux/NOTES.md` |
| `vendor/` | Third-party libraries (BASS audio). Never edited in place |

## The desktop app

Midnight began as a plugin for another player. I removed that layer, so `app/player.*` now gives `plugin/ui_host.cpp` the player, playlists and queue directly (through `plugin/host_api.h`).

**Window** (`app/main.cpp`): one window with one canvas that fills it. It also handles start with Windows, single-instance (a second launch finds the first window), and the media keys (`media_controls.cpp`).

**Audio** (`app/audio.cpp`): plays through BASS. Shared output is the normal path. With exclusive mode on, Midnight tries it first. If the device refuses the format, Midnight falls back to shared and writes why into `exclusive.log` in the data folder. Every Audio method runs on the UI thread. BASS's own threads only post messages back to it.

**Sound processing:** `app/loudness.h` reads ReplayGain tags and keeps measured results. `app/audio_band.h` holds the equalizer filters, which the screen also uses, so the drawn curve matches what plays.

**Player** (`app/player.*`): the playlist, queue, shuffle and repeat. It remembers its state between runs in `app_state.tsv`.

**Screen**

Midnight draws the interface with GDI+. Start in `plugin/ui_view.cpp` for frame layout and `plugin/ui_view.h` for state.
- One `View` class holds all state: current page, scroll, selection, open panels.
- One `Painter` struct draws a frame. `Paint()` clears hit lists, lays out the panels, then draws top bar, sidebar, main page and bottom bar.
- While drawing, the painter adds everything clickable with `AddHit(rect, ...)`. A click walks the hit list from the top and runs the matching `Nav` action. Because painting makes the hits, what you see is what you can click.
- `Go(page, ...)` in `ui_navigation.cpp` changes page and keeps back/forward history.
- Motion is plain fades and slides (`kPageAnimMs`, ease-out). With animations off, nothing animates.
- The font is Figtree, loaded from `app/fonts`.
- On the Visualizer page, a playlist or search opens inside the Your Library panel (with an X to close it) instead of leaving the page.

The app, player tests, UI tests and stress tests share the list of view sources in `plugin/ui_sources.bat`. Add new view files there once. The following files are all in `plugin/`.

| When changing | Start here |
|---|---|
| Shared drawing methods, colors and icons | `ui_painter.h`, `ui_components.cpp`, `ui_internal.h`, `ui_icons.h` |
| Mouse and keyboard input, menus and navigation | `ui_input.cpp`, `ui_menus.cpp`, `ui_navigation.cpp` |
| Library data, likes and playlist edits | `ui_library.cpp` |
| Home, search, browse tiles and the sidebar | `ui_home.cpp`, `ui_browse.cpp`, `ui_sidebar.cpp` |
| Playlist, album, artist and liked song pages | `ui_playlists.cpp` |
| Playback bar, mini-player controls, side panels and queue | `ui_playback.cpp`, `ui_panels.cpp` |
| Lyrics, DJ, smart shuffle and visualizer | `ui_lyrics.cpp`, `ui_dj.cpp`, `ui_shuffle.cpp`, `ui_visualizer.cpp` |
| Settings, listening stats and phone sync | `ui_settings.cpp`, `ui_stats.cpp`, `ui_phone_sync.cpp` |

**Glue** (`plugin/ui_host.cpp`): turns clicks into actions (play, queue, save), starts the engine jobs, reads the data files, and paints the visualizer picture straight to the window from a timer. `launch_rust.h` runs the engine jobs inside the app. Without the DLL, the app starts them as hidden Python processes.

**Files** (`plugin/ui_files.cpp`): playlists, likes, music folders and lyric offsets. Midnight writes each new file next to the old one and then swaps it in, so a power cut leaves one whole copy.

**Tests:**
- `plugin\build.bat` builds the plugin and `test_ui.exe`. `test_ui` draws pages to PNGs and checks clicks, navigation and animation with a fake clock.
- `app\test_player.bat` runs the player with a stubbed audio layer and fixed-seed random actions.
- `app\test_audio.bat` tests the audio layer. On Linux, `midnight --test-audio [file]` does the same, and `linux/build.sh` builds the port.
- `installer\test_pack.py` checks the packaging.

## The engine

This section names the Python files. The app runs the Rust file of the same name in `rust/src/`, and the Python only when the library is missing. The mixes have moved on in Rust, so the two no longer match there.

The app starts `engine/sync.py` in the background. One run does this, in order:

1. `ingest` imports new plays from `plays.jsonl`, `likes` imports hearts.
2. `library.scan` adds songs from the music folders.
3. `bpm` measures tempos and `art` finds covers, one batch at a time, so a big library fills in over several runs.
4. `export` writes `home.tsv`, the file the screen reads (playlists and tracks).
5. If online lookups are on: `lyrics`, `covers` and `feelings` run slowly in the background.

The engine keeps its data in `taste.db` (`store.py`) and in small files in the data folder.

**Taste** (`taste.py`, `autolists.py`): scores each song from how much you listened, how recently, skips and likes. It builds the 13 moods, Daily Mixes and Smart Shuffle. Mood fit also looks at tempo and at what the lyrics are about. Smart Shuffle spreads artists, avoids big tempo and genre jumps, and drops songs you keep skipping.

**Lyrics** (`lyrics.py`): tags first, then LRCLIB (only artist, title, album and length are sent). Timed lyrics are saved as `.lrc`, plain ones as `.txt`, and `lyrics/index.tsv` points each song at its file. The screen adds a 0.2 s lead and a saved per-song offset (`lyrics_offsets.tsv`).

**Covers** (`covers.py`, `art.py`): embedded art, then folder art, then web covers (iTunes, MusicBrainz). Web covers also feed the Discord status.

**Phone sync** (`phone_sync.py`): a short-lived server on your home network. You type a code on the phone once, and later syncs skip it. It stops after too many wrong codes.

**DJ** (`dj.py`, `djlines.py`, `djfacts.py`, `musicfacts.py`, `djcache.py`, `voice_base.py` and the voice servers): picks a song order, writes a short line from true facts (your plays, release year, tempo), and speaks it with a local voice. It prepares lines ahead of time so playback does not wait for them. A line only uses facts from your data. The Windows download does not include the DJ yet.

**Privacy rule:** online lookups send only an artist, album or song title (plus the length for lyrics) to iTunes, MusicBrainz, the Cover Art Archive, LRCLIB, Wikipedia, Wikidata and Discogs. For the artist page, Midnight may also read the artist's own website. With lookups off, it makes no network request of its own. ListenBrainz scrobbling is separate and off until you add your token.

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

## Building and shipping

- `app\build.bat` builds `Midnight.exe` and copies the BASS DLLs and fonts next to it.
- `installer\pack.py <version>` builds the engine DLL, `Midnight-Portable.zip` and `MidnightSetup.exe`, and checks that no personal data is inside. In the download, the DLLs and FFmpeg sit in `bin\` and the licenses in `licenses\`.

## Rules the code follows

`DESIGN.md` and the project's working rules set these: no neon or glow, no AI art (icons come from open sets), plain motion, saved files stay readable by older builds, and a change is done only after someone has run it and seen it work.
