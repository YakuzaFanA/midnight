# Midnight Linux Port Plan

## Architecture

| Component | Linux implementation |
| --- | --- |
| Windowing & painting | Qt 6 Widgets (`win_window.cpp`, `gdiplus.h`) drives the event loop, top-level/mini windows, HiDPI/input mapping, and `QPainter` rendering on `QImage`. |
| Player & tags | Shared `app/player.cpp` manages playlists, queue, and `app_state.tsv`; tag worker probes metadata via `ffprobe`. |
| Audio | `linux/audio.cpp` plays through the BASS library (`libbass.so` plus add-ons for flac, opus, aac/m4a, alac, wavpack and ape) in a child process. BASSmix resamples and downmixes each track. The visualizer uses the rendered audio. FFmpeg measures untagged tracks in the background. |
| Engine & IPC | `win_process.cpp` runs jobs in `libmidnight_taste.so`, keeps the DJ and fallback on Python 3, and connects Discord Rich Presence over Unix sockets. |
| Packaging | `linux/package.sh` builds `midnight_<version>_amd64.deb` with `/usr/bin/midnight`, libraries in `/usr/lib/midnight`, Python and fonts in `/usr/share/midnight`, desktop entry, icon, and licence notices. |

## Status

Working:
- Library loading, search, playlists, queue, likes, lyrics display, and `Home`/`Visualizer` (tunnel + bars) rendering.
- Audio playback, pause/resume, seek, volume, output device switching, and real-time spectrum/waveform.
- Gapless handoff and crossfade, DJ voice playback, ReplayGain and measured loudness, parametric EQ, auto and manual preamp, and peak limiting.
- Optional 24-bit dither on processed audio in the shared floating-point mix. The system handles the final device format.
- About the artist on the artist page and in Now Playing.
- Library sync (`sync.py`) and tag probing (`ffprobe`), plus `--fixture`, `--test-click`, `--test-audio`, `--test-library`, `--test-host`, `--make-sample`.

Needs desktop verification:
- MPRIS media keys and song card, and XDG start on login.
- Spectrum levels from the three BASS windows on rendered samples.

Not implemented:
- Nothing from the list so far.

Tried on real hardware:
- Phone sync with a phone, and exclusive output (direct ALSA) has been tried on one USB adapter; `bash linux/test-exclusive.sh` checks it with a faked sound card.
