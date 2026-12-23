# Midnight

A music player inspired by the Spotify desktop player. It only plays songs you already have on your PC. Midnight has many features, including learning your favorite songs, making playlists and daily mixes, a visualizer, and Discord Rich Presence. It runs on Windows, and there is an early Linux build. More below.

![Midnight home screen](docs/img/home.png)

## What it does

- Plays your own files (FLAC, MP3 and more) through BASS. On Windows, exclusive mode (bit-perfect WASAPI) is in Settings and off by default. The Linux source has an exclusive mode too (ALSA), not yet in the Linux download.
- Daily Mixes, mood mixes, On Repeat, Discover and Smart Shuffle, made from what you play, skip and like.
- Full-screen synced lyrics, from tags, `.lrc` files or LRCLIB.
- A visualizer page that moves with the music.
- An "About the artist" card with a few facts and a short introduction.
- Sound settings on Windows: ReplayGain volume levelling, a preamp, a parametric equalizer, a limiter and dither.
- Your own accent and background colors from a color wheel (Windows).
- A listening stats page (week, month, year, all time) and optional scrobbling to ListenBrainz.
- Discord Rich Presence, which shows what you're playing (a setting turns it off).
- A small always-on-top mini-player.
- A DJ that introduces songs from facts in your own history. It is not in the download yet; you can run it from source with a local voice setup.
- Phone sync with the Android app over your home network (Windows and Linux).

![Full-screen lyrics](docs/img/lyrics.png)

![Listening stats by week, month, year and all time](docs/img/stats.png)

[![The visualizer. Click to watch the video.](docs/img/visualizer.png)](docs/img/visualizer.mp4)

## Why I made Midnight
Honestly, it first started as an AIMP plugin to just get that Spotify look and feel, but then slowly turned into its own thing. I vibe-coded it and I'll admit that, but I made sure to test everything before even considering a public release, and I debugged and tested every time. Hopefully whoever reads this can get past that and give it a try.

## Download

Midnight 1.0.3 is on the [releases page](../../releases/latest).

**Windows:** get `MidnightSetup.exe` or `Midnight-Portable.zip` from the [latest release](../../releases/latest). It needs 64-bit Windows 10 or 11. The download includes FFmpeg.

**Android:** get `Midnight-1.0.3-android.apk` from the [latest release](../../releases/latest), open it on your phone and allow installing from that source. It can sync with the Windows app over your home network.

**Linux (early):** get `Midnight-1.0.3-linux-amd64.deb` from the [latest release](../../releases/latest) and install it:

```
sudo apt install ./Midnight-1.0.3-linux-amd64.deb
```

It needs a 64-bit system with glibc 2.39 or newer (Ubuntu 24.04 or newer, Linux Mint 22 or Debian 13). The 1.0.3 `.deb` was rebuilt on December 22: it fixes the crackling, uses the Rust engine and adds start on login and media keys. It adds phone sync too, which has since worked with my phone in a build from the current source. I tested this Linux code on real hardware with a Linux Mint live boot. If you installed 1.0.3 before that, add `--reinstall` to the command above. Exclusive output is in the source but not in that download yet.

## Privacy

Everything runs on your PC, and your library, plays and likes stay there. Midnight has no accounts, ads or tracking.

- **Online lookups** are off by default. When you turn them on, Midnight sends only an artist, album or song title (and the song's length for lyrics) to iTunes, MusicBrainz and the Cover Art Archive, LRCLIB, Wikipedia, Wikidata and Discogs. For the artist page it may also read the artist's own website, as listed on MusicBrainz. With lookups off, it makes no network requests of its own.
- **ListenBrainz scrobbling** is off until you paste your own token in Settings. Then each play (artist, song, album and when you listened) goes to ListenBrainz. It also stops when online lookups are off.
- **Discord Rich Presence** is off by default. When on, it only does something while the Discord app is running. It tells Discord's app the song, artist, progress and cover so your profile can show what you're playing. Turn it on or off in Settings.

## How it works

See [docs/Midnight-how-it-works.md](docs/Midnight-how-it-works.md) for the scoring rules and [docs/Midnight-code-guide.md](docs/Midnight-code-guide.md) for the code.

## Folders

| Folder | What is in it |
|---|---|
| `app/` | The Windows app: window, audio, player |
| `plugin/` | The screen and the code around it |
| `rust/` | The engine: library, taste, mixes, lyrics, covers, sync, scrobbling, phone sync |
| `engine/` | Python: the DJ, and the fallback when the Rust engine is missing |
| `installer/` | Builds the Setup exe and the zip |
| `linux/` | The Linux port: Qt 6 window, BASS audio, and the `.deb` packaging |

## Building from source

You need Visual Studio's C++ tools and the BASS libraries from [un4seen.com](https://www.un4seen.com) in `vendor/bass`. Then run `app\build.bat`. The engine DLL needs Rust: run `cargo build --release` in `rust/` and put `midnight_taste.dll` beside `Midnight.exe` (without it the app runs the Python engine). Tests: `plugin\build.bat` (UI), `app\test_player.bat`, `app\test_audio.bat`, and `python -m unittest` in `engine/`. For Linux, see [linux/NOTES.md](linux/NOTES.md): it needs Qt 6, the AIMP SDK headers and the Linux BASS libraries in `linux/bass`.

## License

Midnight's own code is under the [MIT license](LICENSE). The parts made by other people (BASS, FFmpeg, the Rust libraries, Phosphor Icons, Figtree) keep their own licenses, listed in [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt). BASS is not in this repo and is free only for non-commercial use. The Linux `.deb` includes the BASS libraries for Linux (with the BASS license text), under the same non-commercial terms.

## Credits

BASS, its format add-ons and BASS WASAPI (un4seen, free for non-commercial use), FFmpeg, the Rust libraries, Python (Linux), Phosphor Icons, and the Figtree font (SIL Open Font License). Full list in [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt).
