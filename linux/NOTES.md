# Midnight on Linux

Native Linux build using Qt 6 (`Qt6Widgets`, `Qt6Multimedia`) and the BASS audio library over shared `app/` and `plugin/` sources via patches in `linux/`.

## Build

On Ubuntu 24.04 use `dpkg-dev` (for packaging), `build-essential`, `pkg-config`, `patch`, `qt6-base-dev`, `qt6-multimedia-dev`, `python3`, `ffmpeg`, and `pulseaudio-utils` (`pactl` finds a chosen card in PipeWire or PulseAudio; without it the card is opened directly), plus the Windows build SDK path in `AIMP_SDK_CPP`. BASS is not in the repo: download `bass24-linux.zip` and the flac, opus, aac, wv, ape and alac add-ons from https://www.un4seen.com (free for non-commercial use) and copy `bass.h` and the x86_64 `.so` files into `linux/bass/`:

```bash
AIMP_SDK_CPP=/path/to/sdk/Sources/Cpp bash linux/build.sh
```

Use the x86_64 [BASSmix archive](https://www.un4seen.com/files/bassmix24-linux.zip) for resampling and channel mixing. Copy `bassmix.h`, `libbassmix.so` and `bassmix.txt` into the same `linux/bass/` directory. Packaging also needs `bass.txt`. These third-party files stay outside Git.

The build also needs Rust and Cargo on PATH, and uses Qt DBus and moc from Qt 6 base. It reads the UI list from `plugin/ui_sources.bat` and applies patches only to copies in `linux/out/`. Keep the scripts and patches LF-only.

Output binary: `linux/out/midnight`. To build a `.deb` into `linux/dist/`:

```bash
bash linux/package.sh
```

The default amd64 package is `linux/dist/midnight_1.0.3_amd64.deb`. Packaging imports every staged Python module with an isolated data directory, includes both DJ banks and pronunciation data, and requires dpkg-shlibdeps to resolve the linked libraries. The optional voice servers and their reference audio stay out.

## Runtime and checks

- Data directory defaults to `$XDG_DATA_HOME/Midnight` or `~/.local/share/Midnight` (override with `MIDNIGHT_DATA`).
- Midnight loads `libmidnight_taste.so` beside the executable or in `../lib/midnight`. Without it, Python handles the jobs and the phone button stays hidden because the Python certificate generator requires Windows.
- The DJ always uses Python 3. Script discovery checks `../../engine` relative to the binary, `../share/midnight`, and `/usr/share/midnight`, writing `engine_path.txt` on first run unless a valid one already exists.
- Figtree fonts load from `fonts/` beside the binary or `/usr/share/midnight/fonts/`.
- Self-tests (offscreen and generated audio/sample data):
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --make-sample /tmp/midnight-sample`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-library`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-host`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-click`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-audio`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --fixture linux/out/Home.png`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-audio /path/to/clip.flac` also checks the supplied clip through end of playback.
  - `bash linux/test-exclusive.sh` checks exclusive output with a faked sound card on a private D-Bus (needs `dbus-run-session` and `ffmpeg`; run `linux/build.sh` first).
  - `bash linux/test-audio-stall.sh` checks a refused connection and a blocked PulseAudio call without a sound card.

`--test-audio` checks rendered samples for crossfades, edits to the queue, gapless playback, EQ, manual and automatic preamp, limiting, dither, ReplayGain and DJ voice. `--test-library` checks the artist card before and after a local `artists.tsv` appears. No online lookup is needed.

BASS runs in a child process. If the output disappears or playback stops advancing for three seconds, Midnight pauses and logs an error to stderr. Press Play to reconnect from the last reported position.

Offscreen rendering still needs a working sound server for playback. To check the package without installing it, run from the repository root with a new profile.

```bash
scratch=$(mktemp -d)
dpkg-deb -x linux/dist/midnight_1.0.3_amd64.deb "$scratch"
export MIDNIGHT_DATA="$scratch/profile" MIDNIGHT_DIR="$scratch/profile" QT_QPA_PLATFORM=offscreen
mkdir "$MIDNIGHT_DIR"
ldd "$scratch/usr/bin/midnight"
"$scratch/usr/bin/midnight" --test-audio
"$scratch/usr/bin/midnight" --fixture "$scratch/Home.png"
```

For local monitor checks, capture the sink's monitor with `parec --latency-msec=10 --raw --format=s16le --rate=44100 --channels=2` into the ignored `linux/recordings/` directory. The generated tone comes before the supplied clip. A virtual sink checks audio before the desktop or speakers. See [PORT_PLAN.md](PORT_PLAN.md) for desktop integration gaps.
