# Midnight on Linux

Start after the Dec 20, 2026 Windows release. Port the standalone player with Qt 6 Widgets and keep BASS for the first Linux build. The standalone app already hosts the AIMP plugin behind its own Win32 window and AIMP service implementations, so replacing the window alone leaves the AIMP dependency in place. [Standalone host and entry point](../app/main.cpp#L258-L296), [plugin startup](../app/main.cpp#L449-L517).

| File | Windows markers / total lines | What needs attention |
| --- | ---: | --- |
| [plugin/ui_view.cpp](../plugin/ui_view.cpp) | 396 / 9,745 | Image caches at 132–142, avatar conversion at 1565–1590, Painter at 5411–9287, mini-player and GDI frame output at 9484–9745 |
| [plugin/ui_view.h](../plugin/ui_view.h) | 239 / 1,243 | Win32 header at 5, RECT layout at 372–390, HDC and POINT at 528–532 |
| [plugin/ui_aimp.cpp](../plugin/ui_aimp.cpp) | 270 / 3,842 | COM picker at 77, waveOut at 152–232, child processes at 388–601, topmost mini-window at 717–842, drop/input at 2602–2868 |
| [plugin/plugin.cpp](../plugin/plugin.cpp) | 28 / 295 | AIMP message hook and plugin at 50–72, DLL export at 289 |
| [plugin/ui_files.cpp](../plugin/ui_files.cpp) | 9 / 440 | Atomic replacement at 21, Windows sort at 64, path normalization and import at 166–206 |
| [plugin/discord_presence.cpp](../plugin/discord_presence.cpp) | 8 / 226 | Pipe cancellation at 109, pipe discovery and frame I/O at 124–169 |
| [app/main.cpp](../app/main.cpp) | 160 / 519 | Window messages at 136–255, AIMP service adapters from 258, Registry at 379/408, entry and instance detection at 449–517 |
| [app/audio.cpp](../app/audio.cpp) | 90 / 868 | WASAPI loader at 82–120 and output negotiation at 418–500, window events at 286/411, shared BASS startup at 528–553 |
| [app/player.cpp](../app/player.cpp) | 94 / 1,052 | AIMP interfaces throughout, COM shell tags at 117–151/466–489, Win32 dispatch at 484/533 |
| [app/media_controls.cpp](../app/media_controls.cpp), [app/bundle.h](../app/bundle.h), [plugin/data_dir.h](../plugin/data_dir.h) | 14 / 78, 4 / 48, 5 / 42 | WinRT media controls at 20–73, Windows runtime layout at 12–46, roaming data and migration at 7–41 |
| [engine/phone_sync.py](../engine/phone_sync.py) | 5 / 756 | PowerShell certificate at 67–99, guarded Windows branches at 311–327 and 715–719 |
| [installer/pack.py](../installer/pack.py) | 10 / 119 | Windows runtime archives at 20–21, staging at 57–83, ZIP and Inno outputs at 99–115 |
| [plugin/test_ui.cpp](../plugin/test_ui.cpp), [app/test_player.cpp](../app/test_player.cpp) | 379 / 5,478, 40 / 498 | GDI screenshot and pixel helpers at 91–125, fake audio and Win32 tag gates at 10–65 |

The table counts physical lines and lines matching this case-insensitive scan, skipping lines starting with `//` or `#` except includes. Counts are a lower-resolution guide to coupling. They miss things like backslash paths and can count portable BASS code using `DWORD`. The anchors show where the work is. Painter spans 3,877 lines, about 40% of its file, including page layout and drawing logic worth retaining.

```text
windows\.h|gdiplus|winrt|\b(?:\w*WASAPI\w*|IAIMP\w+|HWND|HDC|HBITMAP|HRESULT|WINAPI|DWORD|RECT|POINT|WM_\w+|VK_\w+|APPDATA|CREATE_NO_WINDOW|SystemRoot|\w+(?:File|Window|Process)\w*W|Graphics|GraphicsPath|SolidBrush|LinearGradientBrush|StringFormat)\b|\.(?:exe|dll|iss)\b
```

## 1. Screen · 8–12 working days

Use a small drawing interface over **QPainter on QImage**, with a QWidget to present it. Share view state, page layout, hit testing and drawing recipes. Keep a GDI+ implementation for Windows. Qt covers path geometry, image codecs and text layout in the same stack as windowing. Cairo + Pango can cover paths and text with similar semantics and would also need image loading and a host such as GTK or SDL. SDL3's renderer covers basic geometry and textures, so pair it with a 2D and text stack for this UI. Skia covers the primitive set, with separate window and text integration. Qt has the fewest seams to build here. [Qt painting], [Cairo], [Pango], [SDL], [Skia].

- **Geometry and paint.** Solid/alpha and linear-gradient fills, rectangles, ellipses, polygons and rounded paths. Strokes use lines, polylines, arcs, ellipses and paths, with rounded caps and joins. Paths use lines, cubic Béziers, arcs, closed figures and alternate fill for cutouts. Preserve save/restore, rectangle and path clips, transforms, and smoothing. [RoundPath](../plugin/ui_view.cpp#L391), [icons and gradients](../plugin/ui_view.cpp#L5649-L5890), [even-odd path](../plugin/ui_view.cpp#L8534).
- **Text.** Load the bundled Figtree faces. Match measured widths and baselines, centered and near alignment, single-line ellipsis, wrapping, carets and timed lyrics. Use QFontMetricsF/QTextLayout and check the hit boxes with the actual font metrics. [Font and text helpers](../plugin/ui_view.cpp#L5389-L5503), [lyrics layout](../plugin/ui_view.cpp#L8878-L8990).
- **Images and frame output.** Preserve cropped and scaled cover blits, interpolation, transparent premultiplied caches, shadows and thumbnail softening. Port the browse tile scanline blend and lyrics' color sampling. Include avatar decode/crop/PNG save, mini-player, visualizer and the outer frame/transition compositing, which live outside Painter. [Image helpers](../plugin/ui_view.cpp#L5504-L5687), [tile blend](../plugin/ui_view.cpp#L6463-L6638), [lyrics sample](../plugin/ui_view.cpp#L8778-L8805), [avatar](../plugin/ui_view.cpp#L1565-L1590), [frame paths](../plugin/ui_view.cpp#L9317-L9745).

## 2. Window and input · 5–8 days

Use Qt's native Wayland and X11/xcb backends. Map mouse press/release/motion/double-click, wheel angle and smooth scroll deltas, keyboard shortcuts, drag reorder and file URL drops to existing View actions. Use a styled QLineEdit for search so IME composition, committed Unicode, selection and paste work. Use logical coordinates for both hit testing and paint, and allocate image buffers at the device pixel ratio. Test 100%, fractional scale and moving across screens. [Current event path](../app/main.cpp#L136-L203), [file drop and input](../plugin/ui_aimp.cpp#L2602-L2868), [Qt Widgets], [Qt platforms], [Qt high DPI].

Request keep-above on X11 via the window-manager hint. On native Wayland use a regular mini window and allow desktop-provided pinning where available. Standard xdg-shell has no client-requested keep-above equivalent. Treat compositor-specific extensions as optional and test GNOME and KDE before promising behavior. [Current topmost mini-player](../plugin/ui_aimp.cpp#L717-L842), [X11 window hints], [Wayland xdg-shell].

## 3. Audio · 4–6 days shared, 4–7 more for direct ALSA

**Keep BASS, BASSmix, BASSloud and BASSFLAC.** As checked Dec 7, 2026, Un4seen lists Linux downloads for BASS 2.4.18.3, BASSmix 2.4.13.1, BASSloud 2.4 and BASSFLAC 2.4.6.1. Its manual lists x86, x86-64, armhf and aarch64 for BASS. ZIP contents and binary versions are unverified. BASSWASAPI is Windows-only. Start with BASS on the desktop's shared route through ALSA, with routing to PipeWire where configured. Replace the window-message callback, use UTF-8 filenames and load the Linux FLAC plugin. Audit codecs that Windows supplies through Media Foundation, especially AAC/WMA, before claiming format parity. [BASS downloads], [Linux ZIP], [BASS manual], [BASS stream formats].

The current code decodes float PCM and uses BASSmix for resampling/downmixing. BASSloud scans integrated loudness and peak on a second decoder for the app's gain ramp. The app itself preloads the next song, joins streams in its output callback, applies an equal-power crossfade, runs its ten-band EQ and feeds spectrum/waveform. Keep that code for shared playback. The WASAPI path checks source format, has a direct read and handles device change and shared fallback. If direct output is needed, add opt-in ALSA `hw:` with exact format/rate negotiation, busy/unplug fallback and measured output. PipeWire's `node.exclusive` requests an exclusive link from the session manager. Hardware ownership and bit-perfect output through that path are unverified. [Decoder and mixer](../app/audio.cpp#L123-L218), [EQ and output callback](../app/audio.cpp#L224-L401), [exclusive negotiation](../app/audio.cpp#L418-L500), [ALSA PCM plugins], [PipeWire properties].

If BASS licensing blocks distribution, prototype **GStreamer** first (10–16 more days estimated for parity). Its playback handoff, mixer and EQ are useful, but sample-timed fades, Midnight's integrated loudness/peak gain and visualization taps need custom work. **miniaudio** is a good lower-level PCM replacement that can reuse the fade and EQ code. Budget new codec coverage, resampling/downmix and loudness analysis, and verify gapless boundaries. **libmpv** offers decoding, gapless options, ReplayGain and audio filters. Its player API would still need a design for two-song overlap, equivalent loudness and feeding visualizations. Parity with any replacement is unmeasured. [GStreamer playback], [GStreamer mixer], [GStreamer ReplayGain], [GStreamer EQ], [miniaudio], [mpv].

## 4. Desktop and engine · 6–9 days

- Export `org.mpris.MediaPlayer2.midnight` on the session bus with QtDBus. Route Play/Pause/Next/Previous/Seek through existing player actions and publish playback state, metadata and a cover URI for desktop media keys and the now-playing card. Replace Registry login startup with an opt-in XDG autostart entry. Replace `FindWindowW` with a per-profile QLockFile plus local activation IPC to ask the first process to raise its window. Wayland activation remains compositor-controlled. [Windows media controls](../app/media_controls.cpp#L20-L73), [Windows startup](../app/main.cpp#L379-L410), [instance handling](../app/main.cpp#L449-L456), [MPRIS], [XDG autostart], [Qt locking], [Wayland activation].
- Run the selected Python executable with argument lists via QProcess, setting working directory and `MIDNIGHT_DIR`. Keep scan coalescing, phone stdin/stdout and child cleanup. Use the same data root for C++ and Python, initially `${XDG_DATA_HOME:-$HOME/.local/share}/midnight` with the existing override. Use native filesystem paths and preserve case on case-sensitive volumes. Check stale Windows paths in saved libraries with explicit root remapping and keep same-directory atomic writes. Probe tags through ffprobe in place of the Windows property store. Audit DJ voice helpers and route WAV playback through shared audio before claiming parity. [Child processes](../plugin/ui_aimp.cpp#L388-L455), [data root](../engine/datafile.py#L7-L9), [path keys](../plugin/ui_files.cpp#L166-L205), [tag backends](../app/player.cpp#L117-L151), [engine tag probe](../engine/library.py#L84), [DJ audio](../plugin/ui_aimp.cpp#L152-L232), [Qt processes], [XDG data].
- Keep Discord framing and use a Unix socket client with partial-read/write handling and timeouts. Try the documented `discord-ipc-N` runtime/temp paths. Native and sandboxed Discord combinations are untested. Replace the phone-sync PowerShell generator with OpenSSL or a packaged certificate library. Keep a persisted private PEM (mode 0600), atomic creation, the existing SHA-256 certificate fingerprint and TLS 1.2 minimum. Test first pairing, reuse after restart and reconnection over a real LAN. The Python append path already has a POSIX branch. [Discord transport](../plugin/discord_presence.cpp#L102-L169), [phone TLS](../engine/phone_sync.py#L67-L110), [POSIX append](../engine/phone_sync.py#L300-L335), [Discord RPC], [OpenSSL].

## 5. Packaging · 3–5 days for tarball, 2–4 per additional format

Ship a **tar.gz for one x86-64 distro baseline** first. Stage the ELF binary, permitted shared libraries, Qt xcb/Wayland plugins, fonts, icons, desktop entry, engine and notices. Use distro Python 3, FFmpeg and ffprobe for the first tarball and look them up explicitly. For a self-contained AppImage, stage a pinned Linux CPython with stdlib, SQLite and SSL modules and a verified LGPL FFmpeg/ffprobe pair. Resolve from the bundle, build against the oldest supported baseline, and test on clean distros. AppImage leaves music access to the user's normal filesystem permissions. [Python Windows embeddable package], [FFmpeg terms], [AppImage].

Flatpak adds a managed runtime and filesystem isolation. Use its runtime Python if suitable, stage missing media tools, and test persistent portal-picked directories with the engine's recursive scanner. Use read-only Music access if needed, with explicit grants for additional drives. Check audio socket, the MPRIS bus name, phone-sync networking and Discord socket visibility. Add a Linux staging entry to `pack.py` for ELF/.so files, Linux assets, executable modes and tar/app output. Reuse checksum pinning, engine file exclusions and the personal-data check. Remove Linux's dependence on `python313._pth`, Windows bundle discovery, `ffprobe.exe` lookup and Inno Setup. [Windows staging](../installer/pack.py#L24-L115), [runtime discovery](../app/bundle.h#L9-L46), [probe lookup](../engine/library.py#L14-L24), [Flatpak permissions].

## 6. Testing · 4–6 days

Build Linux test targets alongside the app. In `test_ui`, keep the existing fixtures, hit tests and pixel assertions. Replace DIB/GDI+ PNG and generated-image fixtures with QImage and run the deterministic suite with `QT_QPA_PLATFORM=offscreen`. Pin fonts, locale and scale, and review Linux baselines with tolerance for text rasterization. In `test_player`, keep the fake audio and queue/shuffle/repeat/session checks, move Win32 tag gates to standard synchronization and remove the window/message-pump dependency via the new event callback. Use temporary profiles and generated media. [UI screenshot and pixel helpers](../plugin/test_ui.cpp#L91-L151), [player fake](../app/test_player.cpp#L10-L65), [player assertions](../app/test_player.cpp#L333-L494).

Run these on a Linux CI runner, with an Xvfb/xcb job for window event integration and a session bus for MPRIS. Include the existing Python phone-sync and library tests. Use a native Wayland compositor in a VM for IME, drag/drop, scaling and mini-player checks. WSL2/WSLg serves as a developer smoke test. Confirm device switching, direct ALSA and output parity on real Linux audio hardware. Port the generated audio fixtures and shared-stream checks and keep the WASAPI cases on Windows. [Phone tests](../engine/test_phone_sync.py), [library tests](../engine/test_library.py), [audio harness](../app/test_audio.cpp#L44), [WASAPI cases](../app/test_audio.cpp#L513), [Xvfb], [WSLg], [Qt platforms].

## 7. Licensing · 1–2 days for a release audit

Midnight can license its own source under MIT. A root MIT license file was not present in this checkout. Un4seen's terms allow free BASS use by non-commercial entities earning no money from the product, including sales or ads. Commercial licensing is per platform and covers the licensee's own end-user products. BASS stays proprietary. Confirm the owner's bundle and downstream redistribution rights with Un4seen before publishing and let source builders obtain their Linux SDK separately. A BASS-free backend is the route to downstream builds without those restrictions. [BASS licensing], [BASS manual].

Dynamically link LGPLv3 Qt modules, ship notices and the required corresponding Qt source or compliant offer, and allow library replacement. Audit the actual plugins in the package. Keep Python's PSF notices, Figtree's OFL and Phosphor's MIT notice. For bundled FFmpeg audit the exact configuration and provide corresponding source and notices. If switching audio, audit GStreamer plugins and their external libraries, or use an explicitly LGPL build of libmpv (upstream's default is GPL). [Qt LGPL], [Python license], [FFmpeg terms], [GStreamer licensing], [mpv license], [Figtree OFL](../app/fonts/OFL.txt), [Phosphor license](../assets/icon/PHOSPHOR_LICENSE.txt).

## 8. Milestones after the Windows release

Estimates are working days for one developer and overlap the component estimates above. The initial tarball path is **33–51 days**, excluding direct ALSA, additional package formats and a replacement audio engine.

| Milestone | Days | Acceptance and main risk |
| --- | ---: | --- |
| One Linux page and one song | 5–8 | First, on Windows extract neutral geometry/time/path types, paint and audio-event boundaries and a narrow host interface for playback and actions. Keep existing GDI+/Win32/AIMP adapters and run Windows tests before adding Qt/BASS. A real Qt window draws one existing page and plays one local song. AIMP types leaking into shared state could slow the cut. |
| Shared UI and player | 10–15 | Port remaining pages, search, mini-player, queue and session restore. Compare screenshots and input behavior on both Linux window systems. Font metrics, drag semantics and case-sensitive library paths are the main risks. |
| Playback and desktop engine | 7–11 | Verify shared crossfade, gapless, EQ, gain, output switching, MPRIS, autostart and scan/import. Check format coverage and optional voice/visualizer features before promising parity. |
| Phone sync and integration tests | 6–9 | Verify TLS pairing, sync and restart on a LAN, native Discord presence, and both Linux window backends. Permissions, socket discovery and compositor behavior may vary. |
| Tarball and release checks | 5–8 | Clear redistribution terms and run the packaged build and its helpers on clean Linux installs. Check Windows regressions again. Runtime compatibility and dependency notices are release gates. |

This is source research. Linux builds, screenshots, audio output, codec parity, desktop integration, Android pairing and package contents were not measured.

## Sources

- Drawing and windowing — [Qt painting], [Qt Widgets], [Qt platforms], [Qt high DPI], [Cairo], [Pango], [Skia], [SDL], [X11 window hints], [Wayland xdg-shell], [Wayland activation]
- Audio — [BASS downloads], [Linux ZIP], [BASS manual], [BASS stream formats], [ALSA PCM plugins], [PipeWire properties], [miniaudio], [GStreamer playback], [GStreamer mixer], [GStreamer ReplayGain], [GStreamer EQ], [mpv]
- Desktop — [MPRIS], [XDG autostart], [XDG data], [Qt processes], [Qt locking], [Discord RPC], [OpenSSL]
- Packaging, testing and terms — [AppImage], [Flatpak permissions], [Python Windows embeddable package], [FFmpeg terms], [Xvfb], [WSLg], [BASS licensing], [Qt LGPL], [Python license], [GStreamer licensing], [mpv license]

[Qt painting]: https://doc.qt.io/qt-6/qpainter.html
[Qt Widgets]: https://doc.qt.io/qt-6/qwidget.html
[Qt platforms]: https://doc.qt.io/qt-6/qpa.html
[Qt high DPI]: https://doc.qt.io/qt-6/highdpi.html
[Cairo]: https://www.cairographics.org/manual/
[Pango]: https://docs.gtk.org/Pango/class.Layout.html
[Skia]: https://api.skia.org/classSkCanvas.html
[SDL]: https://wiki.libsdl.org/SDL3/CategoryRender
[X11 window hints]: https://specifications.freedesktop.org/wm/latest/ar01s05.html
[Wayland xdg-shell]: https://github.com/wayland-mirror/wayland-protocols/blob/main/stable/xdg-shell/xdg-shell.xml
[Wayland activation]: https://github.com/wayland-mirror/wayland-protocols/blob/main/staging/xdg-activation/xdg-activation-v1.xml
[BASS downloads]: https://www.un4seen.com/bass.html
[Linux ZIP]: https://www.un4seen.com/files/bass24-linux.zip
[BASS manual]: https://www.un4seen.com/doc/bass/bass.html
[BASS stream formats]: https://www.un4seen.com/doc/bass/BASS_StreamCreateFile.html
[BASS licensing]: https://www.un4seen.com/bass.html#license
[ALSA PCM plugins]: https://www.alsa-project.org/alsa-doc/alsa-lib/pcm_plugins.html
[PipeWire properties]: https://docs.pipewire.org/page_man_pipewire-props_7.html
[miniaudio]: https://miniaud.io/docs/manual/index.html
[GStreamer playback]: https://gstreamer.freedesktop.org/documentation/playback/playbin.html
[GStreamer mixer]: https://gstreamer.freedesktop.org/documentation/audiomixer/audiomixer.html
[GStreamer ReplayGain]: https://gstreamer.freedesktop.org/documentation/replaygain/index.html
[GStreamer EQ]: https://gstreamer.freedesktop.org/documentation/equalizer/index.html
[mpv]: https://mpv.io/manual/stable/
[MPRIS]: https://specifications.freedesktop.org/mpris/latest/
[XDG autostart]: https://specifications.freedesktop.org/autostart/latest/
[XDG data]: https://specifications.freedesktop.org/basedir/latest/
[Qt processes]: https://doc.qt.io/qt-6/qprocess.html
[Qt locking]: https://doc.qt.io/qt-6/qlockfile.html
[Discord RPC]: https://docs.discord.com/developers/topics/rpc#ipc-transport
[OpenSSL]: https://docs.openssl.org/3.5/man1/openssl-req/
[AppImage]: https://docs.appimage.org/reference/best-practices.html
[Flatpak permissions]: https://docs.flatpak.org/en/latest/sandbox-permissions.html
[Python Windows embeddable package]: https://docs.python.org/3/using/windows.html#the-embeddable-package
[FFmpeg terms]: https://ffmpeg.org/legal.html
[Xvfb]: https://www.x.org/releases/X11R7.6-RC1/doc/xorg-docs/ReleaseNotes.pdf#page=3
[WSLg]: https://learn.microsoft.com/en-us/windows/wsl/tutorials/gui-apps
[Qt LGPL]: https://www.qt.io/development/open-source-lgpl-obligations
[Python license]: https://docs.python.org/3/license.html
[GStreamer licensing]: https://gstreamer.freedesktop.org/documentation/frequently-asked-questions/general.html
[mpv license]: https://github.com/mpv-player/mpv/blob/master/Copyright
