# Midnight

A music player inspired by the Spotify desktop player. It only plays songs you already have on your PC. Midnight has many features, including learning your favorite songs, making playlists and daily mixes, a visualizer, and Discord Rich Presence. It runs on Windows, and there is an early Linux build. More below.

![Midnight home screen](docs/img/home.png)

## What it does

- Plays your own files (FLAC, MP3 and more) through BASS. On Windows, exclusive mode (bit-perfect WASAPI) is in Settings and off by default.
- Daily Mixes, mood mixes, On Repeat, Discover and Smart Shuffle, made from what you play, skip and like.
- Full-screen synced lyrics, from tags, `.lrc` files or LRCLIB.
- A visualizer page that moves with the music.
- An "About the artist" card with a few facts and a short introduction.
- Sound settings on Windows: ReplayGain volume levelling, a preamp, a parametric equalizer, a limiter and dither.
- Your own accent and background colors from a color wheel (Windows).
- A listening stats page (week, month, year, all time) and optional scrobbling to ListenBrainz.
- Discord Rich Presence, which shows what you're playing (a setting turns it off).
- A small always-on-top mini-player.
- A DJ that introduces songs from facts in your own history (off at first; speaking needs a local voice setup).
- Phone sync with the Android app over your home network (Windows only for now).

![Full-screen lyrics](docs/img/lyrics.png)

![Listening stats by week, month, year and all time](docs/img/stats.png)

[![The visualizer. Click to watch the video.](docs/img/visualizer.png)](docs/img/visualizer.mp4)

## Why I made Midnight
Honestly, it first started as an AIMP plugin to just get that Spotify look and feel, but then slowly turned into its own thing. I vibe-coded it and I'll admit that, but I made sure to test everything before even considering a public release, and I debugged and tested every time. Hopefully whoever reads this can get past that and give it a try.

## Download

Midnight 1.0.2 is on the [releases page](../../releases/latest).

**Windows:** get `MidnightSetup.exe` or `Midnight-Portable.zip` from the [latest release](../../releases/latest). It needs 64-bit Windows 10 or 11. The download includes Python and FFmpeg.

**Linux (early):** get `Midnight-1.0.1-linux-amd64.deb` from the [latest release](../../releases/latest) and install it:

```
sudo apt install ./Midnight-1.0.1-linux-amd64.deb
```

It needs a 64-bit system with glibc 2.38 or newer (Ubuntu 24.04 or newer, Linux Mint 22 or Debian 13). I have only tested it in a Linux Mint 22 VM and Ubuntu 24.04 under WSL, not on real hardware yet. Known gaps: phone sync, crossfade, gapless playback, the equalizer, volume levelling and exclusive output don't work on Linux yet. The new sound settings and colors in 1.0.2 are Windows only, and the Linux `.deb` is still the 1.0.1 build. The release notes list everything.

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
| `engine/` | Python: taste, mixes, lyrics, covers, sync, DJ |
| `installer/` | Builds the Setup exe and the zip |
| `linux/` | The Linux port: Qt 6 window, BASS audio, and the `.deb` packaging |

## Building from source

You need Visual Studio's C++ tools and the BASS libraries from [un4seen.com](https://www.un4seen.com) in `vendor/bass`. Then run `app\build.bat`. Tests: `plugin\build.bat` (UI), `app\test_player.bat`, `app\test_audio.bat`, and `python -m unittest` in `engine/`. For Linux, see [linux/NOTES.md](linux/NOTES.md): it needs Qt 6, the AIMP SDK headers and the Linux BASS libraries in `linux/bass`.

## License

Midnight's own code is under the [MIT license](LICENSE). The parts made by other people (BASS, FFmpeg, Python, Phosphor Icons, Figtree) keep their own licenses, listed in [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt). BASS is not in this repo and is free only for non-commercial use. The Linux `.deb` includes the BASS libraries for Linux (with the BASS license text), under the same non-commercial terms.

The Windows download also includes [pykakasi](https://codeberg.org/miurahr/pykakasi), which the DJ uses to say Japanese names. The Linux `.deb` does not include it. pykakasi is under the GPL-3.0-or-later license. Its license text ships with it in `python\site-packages\_licenses`, and its source is the Python files beside it and at the link above. It runs only inside the bundled Python engine, which Midnight starts as a separate program, so the GPL covers pykakasi itself and not the rest of the download. Each part keeps its own license: Midnight's own code is MIT, BASS and its add-ons stay under Un4seen's non-commercial terms (neither MIT nor the GPL covers them), and the other parts are listed in [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt).

## Credits

BASS, its format add-ons and BASS WASAPI (un4seen, free for non-commercial use), FFmpeg, Python, Phosphor Icons, and the Figtree font (SIL Open Font License). Full list in [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt).
