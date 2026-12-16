# Midnight Linux Port Plan

## Architecture

| Component | Linux implementation |
| --- | --- |
| Windowing & painting | Qt 6 Widgets (`win_window.cpp`, `gdiplus.h`) drives the event loop, top-level/mini windows, HiDPI/input mapping, and `QPainter` rendering on `QImage`. |
| Player & tags | Shared `app/player.cpp` manages playlists, queue, and `app_state.tsv`; tag worker probes metadata via `ffprobe`. |
| Audio | `linux/audio.cpp` plays through the BASS library (`libbass.so` plus add-ons for flac, opus, aac/m4a, alac, wavpack and ape) in a child process. Shared playback uses 44.1 kHz stereo. Direct ALSA playback uses the source rate. BASSmix converts the rate or channel layout when needed. The waveform and FFT use the same mixed, equalized samples sent to the output. |
| Engine & IPC | `win_process.cpp` launches `python3` via `QProcess` (`sync.py`, `lyrics.py`, `dj.py`, `phone_sync.py`) and connects Discord Rich Presence over Unix sockets. |
| Packaging | `linux/package.sh` builds `midnight_<version>_amd64.deb` with `/usr/bin/midnight`, `/usr/share/midnight` (Python engine + Figtree fonts), desktop entry, icon, and copyright notices. |

## Status

Working:
- Library loading, search, playlists, queue, likes, lyrics display, and `Home`/`Visualizer` (tunnel + bars) rendering.
- Gapless playback, optional equal-power crossfade, and ten-band EQ.
- Optional direct output through BASS on ALSA hardware devices, with shared fallback.
- Audio playback, pause/resume, seek, volume, output device switching, and real-time spectrum/waveform.
- Library sync (`sync.py`) and tag probing (`ffprobe`), plus `--fixture`, `--test-click`, `--test-audio`, `--test-library`, `--test-host`, `--make-sample`.

Not done:
- Loudness levelling
- Hardware verification of exclusive access and bit-perfect output
- Global desktop media keys (MPRIS; foreground media keys are wired)
- projectM presets, launch-on-sign-in, and Linux TLS cert generation for phone sync (currently requires an existing `phone_sync.pem`)
