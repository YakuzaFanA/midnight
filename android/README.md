# Midnight for Android

A standalone music player for Android (minSdk 29, target 36) with the Midnight look of the desktop skin and a
Spotify-style layout: Home, Search and Your Library tabs, a mini player, and a full-screen Now Playing with synced
lyrics. There is no DJ voice on Android.

## Build

Needs JDK 21 and the Android SDK (platform 37.1, build-tools 36.1). `local.properties` points at the SDK.

```
./gradlew assembleDebug        # app/build/outputs/apk/debug/app-debug.apk
./gradlew testDebugUnitTest    # tag reader, lyrics, moods, Daily Mixes
```

## Install on the phone

Copy `app-debug.apk` to the phone and open it (allow "Install unknown apps" for your file manager once), or with
USB debugging on: `adb install -r app/build/outputs/apk/debug/app-debug.apk`.

## How it works

- **Folders:** Your Library or Home, gear icon, Add folder. The app scans again every time it opens, and on Scan now.
  Tags and embedded covers come from the files (FLAC Vorbis comments and PICTURE blocks, ID3v2, MP4 atoms).
- **Online lookups** (both can be turned off on the folders screen) send only artist, album and song title:
  covers from iTunes Search, then MusicBrainz / Cover Art Archive; lyrics from LRCLIB.
- **Mixes:** mood mixes and Daily Mixes are ported from `engine/taste.py` and `engine/autolists.py`. Plays under
  2 seconds are ignored; skips count against a song; Heartbreak and Love Songs read the lyrics.
- **Playback:** Media3 ExoPlayer in a MediaSessionService, so the notification, lock screen and headset buttons work.

Icon: moon-stars (duotone) from Phosphor Icons, MIT license (`PHOSPHOR_LICENSE.txt`).
