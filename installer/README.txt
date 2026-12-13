Midnight

A music player for the songs on your PC. It needs x64-compatible Windows.

Run MidnightSetup.exe to install. To remove it later, use Installed apps in
Windows Settings.

Portable: unzip the whole thing into a folder you can write to, then run
Midnight.exe. It keeps its saved stuff in the "data" folder next to it.

The download includes Python and FFmpeg.

The DJ is off by default and is still a work in progress. Its voice needs a
separate local setup that is not ready for other computers yet, so for now it
only shows its screen and written lines. Turn it on in Settings if you want to
try it.

It plays the songs in your Music folder. Use "Add music" on Home for other
folders or individual songs. Midnight processes covers and tempo in batches.

Exclusive mode in Settings uses WASAPI and starts off.
Open Mini-Player (the arrows icon in the playback bar) for playback controls that stay on top.

Online lookups
"Online lookups" starts off on a fresh copy. Turn it on in Settings to let
Midnight look up missing covers, lyrics and song facts. Lookups use song
details such as artist, album, title and length. They contact iTunes,
MusicBrainz, Cover Art Archive, LRCLIB and Wikipedia.

AI keys
Online AI use needs Online lookups, a service you choose and its key.
MIDNIGHT_AI_PROVIDER selects a service for text. The DJ uses its own lines by
default. MIDNIGHT_TTS_PROVIDER=gemini opts into Gemini speech. These services
receive song details or DJ lines, depending on the feature.

Midnight can also show "Listening to Midnight" in Discord. That starts off on
a fresh copy. Turn it on in Settings.
