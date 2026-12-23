# How Midnight works

Here is how Midnight scores songs and builds mixes. Everything here runs on your PC. Nothing gets sent anywhere unless you turn on online lookups.

## What it's built with

- The Windows app is C++ with Win32 and GDI+ for the screen, and BASS for the audio.
- The Linux version uses the same screen code on top of Qt 6, and BASS for the audio too. It plays through BASS in a separate process, so a stuck sound server can't freeze the window.
- The engine keeps your library and play history in a local SQLite file. It is written in Rust.
- The recommendations are just scoring rules that run on your computer. There's no model deciding what you hear.

## How it learns what you like

It ignores plays under 2 seconds. For everything else, how long you listened sets the points:

| What you did | Points |
|---|---|
| Skipped before 10 seconds | -1.0 |
| Skipped at 10 seconds or later, but before 30 seconds | -0.5 |
| Played at least 30 seconds, but under 80% | +0.4 |
| Played at least 30 seconds and at least 80%, or finished a song shorter than 30 seconds | +1.0 |

A few extra rules:

- If a play has no duration (unknown or zero), it scores 0. For songs under 30 seconds, a skip means you stopped before the end.
- If you skip a song within 40 seconds of the next or previous play, and both plays were under 30 seconds, the skip only counts a quarter. That usually means you are flipping through songs.
- Plays fade over time. The weight of a play halves every 15 days. The first 24 hours get a boost that starts at 50% and drops to zero.
- If you fully listen to a song and your last full listen of it was within 7 days, it gets 50% extra weight. A full listen is a +1.0 play from the table.
- If a song caught your eye while you were browsing, it gets 50% extra weight, as long as it scored positive and started within 40 seconds of your last browsing play. Midnight can tell from the playback timing.

## Likes

- A heart counts like a 5-star rating, which is worth 8 points. Hearts you sync from your phone count too, and unliking clears the rating.
- Play points can go from -5 to +5. The positive cap halves every 15 days since you last played the song, so old favorites slowly lose their play boost. Hearts keep their rating points.
- If your last 3 counted plays of a song were skips, and the latest was within 14 days, the song keeps only 20% of its positive score. Skips while you're browsing between different songs don't count toward that streak.

## How a song gets scored

- Midnight turns the song's points into a number from -1 to 1, then uses weighted averages for the artist and the genre.
- An artist you like can get a depth bonus from recent listening across their songs. Copies of the same song only count once.
- The base score is 60% the song, 25% the artist and 15% the genre.
- A heart adds 0.25 (unless the song is in a skip cooldown). Songs with no play or rating score add 0.1. A song can get up to 0.08 for matching moods you tend to play at that hour.
- It adds a little randomness when picking. With fewer than 20 plays, genre and tempo also help guide the picks.

## Moods (13)

- A mood you saved yourself always wins. Otherwise a song gets 0.6 for matching the genre and 0.4 for a tempo in range, and it needs 0.6 to qualify. If the tempo is known and outside the range, that usually rules the song out.
- Heartbreak can use the lyrics, saved song facts or title clues, and it can override tempo. Love Songs and Romance use lyric or song-fact clues too. Love Songs allows a slightly faster tempo when it finds a love theme.
- Energetic can include fast songs that don't match a genre. Acoustic versions are kept out of Energetic and Workout.

## The mixes it makes

This describes the source in this repo. The 1.0.3 download still has the older artist-based Daily Mixes.

- **Mood mixes** hold up to 40 songs. They aim for 40% favorites and 20% exploring. They never take more than 2 songs from one artist, so a mood with few artists makes a shorter mix.
- **Daily Mixes** are six themes: Fresh (not heard in a week), New (played twice or less), Sad, Feel Good, Energy and Surprise (all random). Each holds up to 32 songs, a few of them picked at random, with at most 6 from one artist. The last day's songs go to the back of the line, and a song you skipped sits out for 5 days. They get rebuilt when the date changes.
- **On Repeat** ranks the positive plays from the last 30 days. Full listens count for more than partial ones.
- **Repeat Rewind** ranks songs you played a lot more than 30 days ago, and leaves out anything already in On Repeat.
- **Discover** starts with songs you haven't played by artists or genres you like. If it needs more, it adds songs you played once more than 30 days ago in genres you like.
- **DJ** picks up to 30 songs: 40% favorites, 30% fitting the time of day and 30% discovery.

A song (or another copy of it) is in only one of On Repeat, Repeat Rewind, Discover and the Daily Mixes, picked in that order. Mood mixes can share songs.

## Smart Shuffle

Smart Shuffle adds a suggestion after every third song in a playlist, as long as it has picks. In a playlist with fewer than three songs, it puts picks at the end. It's off while the DJ is playing.

A pick needs an artist, genre or mood in common with the playlist. It gets +100 for a heart, +40 for showing up in a list named or subtitled like On Repeat or Favorites, +12 for a shared artist, +8 per shared genre and +4 for a shared mood. It also gets +0.5 for each list it appears in, up to five. Your library and DJ lists don't count toward that last bonus.

## Other behavior

- When it orders a mix, it spreads artists out and tries to avoid big jumps in tempo and genre.
- If the same song shows up more than once, made lists pick one copy. They prefer the liked copy, then the most played one, then FLAC.
- It uses folder names and tags to spot game rips, and file names and titles to spot vocal-remover stems. Those tracks stay out of made lists.

## Mini-player

The arrows icon in the playback bar, next to the volume slider, is **Open Mini-Player**. It hides the main window and opens a small one that stays on top, with the cover, the song info, and play, pause, skip and seek. The restore button brings the main window back.

## Exclusive mode

**Exclusive mode** is off by default.

On Linux it's new and has been tried on one USB adapter: pick a hardware (ALSA) output in Connect, and Midnight opens it directly at the song's own rate, or resamples to a rate the card takes. Crossfade, volume levelling, the preamp and the EQ pause while it's on, and the desktop's volume control doesn't reach the card. If the card can't be opened, that song plays through shared output, and pausing gives the card back. With exclusive mode off, a chosen card plays through PipeWire or PulseAudio, so the desktop's volume works on it.

The rest of this section is about Windows. Turn it on in Settings to use WASAPI exclusive output, which skips the Windows mixer. Crossfade, volume levelling, the preamp and the EQ pause while it's on. If your device takes none of the usual rates, Midnight plays that song through shared output.

Some devices only take one rate. For example, my USB audio device only offers 48 kHz. When a song's own rate isn't accepted, Midnight resamples it to a rate the device does take (the same family first, like 88.2 kHz for a 44.1 kHz song, then 48 kHz) and stays in exclusive mode. Only if no rate fits does the song play through shared output.

## Sound settings

Windows only, under **Settings**, then **DSP**:

- **Normalize volume** plays songs at the same level using ReplayGain.
- **Preamp** turns everything up or down. **Auto-Preamp** turns it down by the equalizer's biggest boost so nothing clips.
- **Equalizer** is parametric: drag the points on the curve or add your own, up to 20.
- A limiter catches anything that would clip.
- **Dither** applies in exclusive mode on 16 or 24-bit devices, only when the sound was changed. On Linux, processed sound is also dithered in shared output.

## Colors

Windows only. Under **Settings**, then **General**, pick your own accent and background on a color wheel. **Reset** goes back to the default.

## About the artist

With Online lookups on, the artist page and the Now Playing view show where an artist is from, when they started and a short introduction. It comes from English Wikipedia, else the artist's own website, else Discogs, and says which. Only the artist's name is sent to the lookup services; an artist's website is one MusicBrainz lists. An artist none of them knows just shows the song count.

## Folder covers

If every song in a folder has the same album tag, Midnight can use `cover.jpg`, `cover.png`, `folder.jpg` or `folder.png` as the cover. Art embedded in a song wins over that. With Online lookups on, it can also look up missing covers on the web. If the album finds nothing (common with compilations), it tries the song title.

## Phone sync

Phone sync works on Windows and Linux. Click **Sync phone** on Home and put your PC and phone on the same local network. On the phone, open Midnight, then **Settings**, then **Phone sync**, and type in the code from the PC the first time. After that, tap **Sync** on the phone while the PC is ready. It can move music files, playlists, hearts and play history.

## Visualizer

Open **Visualizer** from the menu. It shows pictures and bars that move with the music. **Visualizer sync** adjusts the timing so it lines up, and the **Visualizer** switch in Settings turns it off. You can open a playlist or search while it's running, and it shows in the Your Library panel on the left without closing the visualizer.

## Lyrics

Click the microphone icon next to the playback controls for full-screen lyrics. Click it again or press Esc to go back. A `.lrc` or `.txt` file next to the song comes first. Otherwise Midnight can find lyrics in the song's tags, or look them up on LRCLIB when Online lookups is on. Timed lyrics follow the song, and plain ones you scroll yourself.

## DJ voice

The DJ introduces the first song, then talks every two or three songs in its set. By default it picks lines from a local bank, and it can use your listening history and song facts. A separate local voice setup records the lines before playback. If a line's audio is missing, the DJ just skips that intro. The Windows downloads do not include the DJ yet. Its code is in the repo.
