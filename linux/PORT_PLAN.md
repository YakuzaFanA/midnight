# Midnight Linux Port Plan

## Architecture

| Component | Linux implementation |
| --- | --- |
| Windowing & painting | Qt 6 Widgets (`win_window.cpp`, `gdiplus.h`) drives the event loop, top-level/mini windows, HiDPI/input mapping, and `QPainter` rendering on `QImage`. |
| Player & tags | Shared `app/player.cpp` manages playlists, queue, and `app_state.tsv`; tag worker probes metadata via `ffprobe`. |
| Audio | `linux/audio.cpp` plays through the BASS library (`libbass.so` plus add-ons for flac, opus, aac/m4a, alac, wavpack and ape) in a child process. BASSmix resamples and downmixes each track. The visualizer uses the rendered audio. FFmpeg measures untagged tracks in the background. |
| Engine & IPC | `win_process.cpp` launches `python3` via `QProcess` (`sync.py`, `lyrics.py`, `dj.py`, `artistinfo.py`) and connects Discord Rich Presence over Unix sockets. |
| Packaging | `linux/package.sh` builds `midnight_<version>_amd64.deb` with `/usr/bin/midnight`, `/usr/share/midnight` (Python engine + Figtree fonts), desktop entry, icon, and copyright notices. |

## Status

Working:
- Library loading, search, playlists, queue, likes, lyrics display, and `Home`/`Visualizer` (tunnel + bars) rendering.
- Audio playback, pause/resume, seek, volume, output device switching, and real-time spectrum/waveform.
- Gapless handoff and crossfade, DJ voice playback, ReplayGain and measured loudness, parametric EQ, auto and manual preamp, and peak limiting.
- Optional 24-bit dither on processed audio in the shared floating-point mix. The system handles the final device format.
- About the artist on the artist page and in Now Playing.
- Library sync (`sync.py`) and tag probing (`ffprobe`), plus `--fixture`, `--test-click`, `--test-audio`, `--test-library`, `--test-host`, `--make-sample`.

Not done:
- Exclusive / bit-perfect output
- Global desktop media keys (MPRIS; foreground media keys are wired)
- Launch on sign-in and phone sync. Linux hides both controls until it can support them.
