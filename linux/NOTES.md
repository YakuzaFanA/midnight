# Midnight on Linux

Native Linux build using Qt 6 (`Qt6Widgets`, `Qt6Multimedia`) and the BASS audio library over shared `app/` and `plugin/` sources via patches in `linux/`.

## Build

On Ubuntu 24.04 use `dpkg-dev` (for packaging), `build-essential`, `pkg-config`, `patch`, `qt6-base-dev`, `qt6-multimedia-dev`, `python3`, and `ffmpeg`, plus the Windows build SDK path in `AIMP_SDK_CPP`. BASS is not in the repo: download `bass24-linux.zip`, `bassmix24-linux.zip` and the flac, opus, aac, wv, ape and alac add-ons from https://www.un4seen.com (free for non-commercial use) and copy `bass.h`, `bassmix.h`, `bass.txt`, `bassmix.txt` and the x86_64 `.so` files into `linux/bass/`:

```bash
AIMP_SDK_CPP=/path/to/sdk/Sources/Cpp bash linux/build.sh
```

The build reads the UI list from `plugin/ui_sources.bat`, adds the same album-name helper as the desktop build and applies patches only to copies in `linux/out/`. The Qt window uses the shared desktop host. Qt handles Unicode album keys, Figtree, painting and file dialogs. The engine runs with system Python 3. Keep the scripts and patches LF-only.

Output binary: `linux/out/midnight`. To build a `.deb` into `linux/dist/`:

```bash
bash linux/package.sh
```

The default amd64 package is `linux/dist/midnight_1.3.0_amd64.deb`. Packaging imports every staged Python module with an isolated data directory, includes both DJ banks and pronunciation data, and requires dpkg-shlibdeps to resolve the linked libraries. The optional voice servers and their reference audio stay out.

## Exclusive output

Choose an ALSA hardware device in **Connect**, then turn on **Exclusive mode** in **Settings**. The switch starts off. The default route, PulseAudio and PipeWire stay shared. If no hardware devices appear, check that ALSA exposes the sound card to the app.

Midnight requests stereo at the song's sample rate from BASS for the selected `hw:` device. It checks the actual mix rate, channel count and `BASS_DEVICE_DMIX` flag before reporting direct playback. When the device is busy, opens through dmix, negotiates a different format or fails to start, Midnight tries shared playback. Pause and Stop release direct access. Resume tries again from the saved position.

Direct playback bypasses the EQ and crossfade. Matching stereo streams skip BASSmix. Tracks at the same rate can join without a gap. Changing rates reopens the device and may introduce a pause. Volume remains adjustable. A lower volume, channel conversion or the device's own processing can change samples. Hardware that mixes multiple clients may still allow other applications to play.

For a hardware check, play a stereo lossless recording at 100% volume. Check the active PCM's `hw_params` under `/proc/asound/` for the rate and format, then verify a second direct client cannot open that PCM until playback pauses. Confirm bit accuracy separately with digital loopback. The automated tests simulate device negotiation and cannot establish those hardware properties.

## Runtime and checks

- Data directory defaults to `$XDG_DATA_HOME/Midnight` or `~/.local/share/Midnight` (override with `MIDNIGHT_DATA`).
- Engine discovery checks `../../engine` relative to the binary, `../share/midnight`, and `/usr/share/midnight`, writing `engine_path.txt` on first run unless a valid one already exists.
- Figtree fonts load from `fonts/` beside the binary or `/usr/share/midnight/fonts/`.
- Run tests with a fresh profile. Set `export MIDNIGHT_DIR=$(mktemp -d)` and then `export MIDNIGHT_DATA="$MIDNIGHT_DIR"`.
- Self-tests (offscreen and generated audio/sample data):
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --make-sample /tmp/midnight-sample`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-library`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-host`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-click`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-audio`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --fixture linux/out/Home.png`
  - `QT_QPA_PLATFORM=offscreen linux/out/midnight --test-audio /path/to/clip.flac` checks a queued handoff after a paused seek and plays the supplied clip to the end. Use a real song at a different sample rate from the 44.1 kHz tones.
  - `bash linux/test-exclusive.sh /path/to/clip.flac` uses the built audio objects, BASS no-sound playback and simulated ALSA device responses to check rate changes, EQ and crossfade bypass, pause, resume, device switching and shared fallback.
  - `bash linux/test-audio-stall.sh` checks a refused connection and a blocked PulseAudio call without a sound card.

With Crossfade off, the next decoder continues in the same output stream. With Crossfade on, the overlap is capped at half of either song. The equalizer uses the shared peaking filters and reserves headroom for boosts. The audio test measures both tones during the fade, checks the samples across a gapless join and verifies the 1 kHz cut and bypass.

BASS runs in a child process. If the output disappears or playback stops advancing for three seconds, Midnight pauses and logs an error to stderr. Press Play to reconnect from the last reported position.

Offscreen rendering still needs a working sound server for playback. To check the package without installing it, run from the repository root with a new profile.

```bash
scratch=$(mktemp -d)
dpkg-deb -x linux/dist/midnight_1.3.0_amd64.deb "$scratch"
export MIDNIGHT_DATA="$scratch/profile" MIDNIGHT_DIR="$scratch/profile" QT_QPA_PLATFORM=offscreen
mkdir "$MIDNIGHT_DIR"
ldd "$scratch/usr/bin/midnight"
"$scratch/usr/bin/midnight" --test-audio
"$scratch/usr/bin/midnight" --fixture "$scratch/Home.png"
```

For local monitor checks, capture the sink's monitor with `parec --latency-msec=10 --raw --format=s16le --rate=44100 --channels=2` into the ignored `linux/recordings/` directory. The generated tone comes before the supplied clip. A virtual sink checks audio before the desktop or speakers. The Windows-only playback options and desktop integration gaps are listed in [PORT_PLAN.md](PORT_PLAN.md).
