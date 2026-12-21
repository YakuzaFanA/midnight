# For AI coding agents working on Midnight

Short rules for a tool that writes code here, and for the person driving it. If a `RULES.md` exists in your checkout, read it too:
it holds the maintainer's own working rules.

## What Midnight is, and stays

Midnight is a local music player: it plays the music files you already have on your PC, with a Spotify-desktop look, and learns your taste on your own machine. Everything runs and stays on the PC; online features are optional and off by default.

Changes that alter that purpose are not taken from a contributor or an agent, however well made, unless the maintainer asks for them in the issue first. That covers:

- streaming from, or downloading music off, online services, or anything that needs an account to play your own files;
- telemetry, analytics, crash reporting, ads or sponsored content;
- sending your library, plays or likes anywhere without the user turning that on;
- turning the app into a store, a social network or a different kind of tool.

If a task seems to need one of these, stop and ask. Only the maintainer edits this section.

## Before you write anything

1. **Look for existing work.** Search the code and the history for the same feature or fix before starting.
2. **Find the cause before the fix.** Reproduce the problem or measure it, and say what the cause was. A change that only hides the symptom is not taken.
3. **Find every user of the code you change** (callers, tests, the Android copy of the engine) and check they still work.

## Layout

| Folder | What it is |
|---|---|
| `app/` | The Windows app: window, audio (BASS), player |
| `plugin/` | The screen (`ui_view.h` and the `ui_*.cpp` files in `ui_sources.bat`, grouped by feature; the map is in `docs/Midnight-code-guide.md`) and its host code (`ui_host.*`, `ui_files.cpp`); C++ with GDI+ |
| `rust/` | The Windows engine (`midnight_taste.dll`); keep its results the same as `engine/` (check with `rust/compare/`) |
| `engine/` | Python: the same engine for Linux, plus the DJ. Standard library, plus pykakasi if it is installed |
| `installer/` | Builds the Setup exe and the portable zip (`pack.py`) |
| `docs/` | How it works |

The Android app is not in this repo. It is written in Kotlin and does not use `engine/`. Linux and the DJ do, so keep it working and keep `rust/` matching it.

## Build and test

```
app\build.bat
plugin\build.bat
plugin\build\test_ui.exe <an empty folder>
app\test_player.bat
app\test_audio.bat
cd engine && python -B -m unittest discover -p "test_*.py"
```

- **Close Midnight first**, or the build cannot replace its exe.
- **Never test on real data.** Set `MIDNIGHT_DIR=<empty folder>` so the app and the engine use a copy, not `%APPDATA%\Midnight`.
- A bug fix comes with a test that fails without the fix and passes with it. Never weaken, skip or delete a test to make it pass.
- Audio checks use real songs, not only generated tones.

## The code

- **Fit the code around it.** Look at how a similar feature is done and reuse it.
- **Comments say why**, in one line. No narrating comments.
- **Saved data stays compatible.** Playlists, likes, plays, settings and backups written by an older build must still load. Write files through the helpers in `engine/datafile.py` (atomic, locked); a damaged file is moved aside, never overwritten.
- **Nothing waits on the interface thread.** Disk, network and engine calls run in the background.
- **One logical change per commit.** No unrelated reformatting or cleanup; report it instead.
- **Do not edit `vendor/`.** Libraries (BASS) stay as they are.

## Look and privacy (never broken)

- **No AI slop in the interface:** no neon, glow, decorative gradients, sparkle icons, emoji or bouncy motion. The look is Spotify desktop on a dark navy palette with one accent color. `DESIGN.md` has the details.
- **No AI-made art.** Icons and images come from open-source sets made by people (Phosphor icons, Figtree font), with their license credited in `installer/THIRD-PARTY.txt`.
- **Online lookups are off by default** and send only an artist, album or song title (plus a song's length for lyrics) to iTunes, MusicBrainz and Cover Art Archive, LRCLIB, Wikipedia and Wikidata, Discogs and the artist's own website (public addresses only). With lookups off, Midnight makes no network requests of its own. HTTPS only. No user text ever becomes part of a file path.
- **The two other outgoing features** are ListenBrainz scrobbling (off until the user adds a token, and also off when lookups are off) and Discord Rich Presence (off by default, talks only to the local Discord app). Any new outgoing feature must be named in the README's Privacy section.
- **New features that change behavior start off** and get their own switch in Settings.
- **No new dependency** without asking first. Anything bundled into the download needs a license that allows it, listed in `THIRD-PARTY.txt`.

## Commits and pull requests

- **Short, plain commit titles** that say what changed for the person using the program ("Seeks no longer count as listening"), not "fix review comments".
- **Say what you tried and what you did not.** "Builds and the tests pass" is not "works": if you never ran it in the real app, write that.
- Do not commit personal data: your name, email, local paths, tokens or your music library.
