# Midnight: how it works

## Built with
- The Windows app uses C++, Win32 and GDI+ for the interface, and BASS for audio.
- The Python engine stores the library and play history in a local SQLite file.
- Recommendations use scoring rules that run on your PC.

## What it learns from
The engine ignores plays under 2 seconds. For the rest, the base points depend on how long you listened.

| What you did | Points |
|---|---|
| Skipped before 10 seconds | -1.0 |
| Skipped at 10 seconds or later, before 30 seconds | -0.5 |
| Played at least 30 seconds and under 80% | +0.4 |
| Played at least 30 seconds and at least 80%, or finished a song shorter than 30 seconds | +1.0 |

- Plays with unknown or zero duration score 0. For a song shorter than 30 seconds, a skip means stopping before the end.
- A skip counts a quarter when it starts within 40 seconds of the next or previous play and both plays last under 30 seconds.
- Play weight halves every 15 days. The first 24 hours also get a boost that starts at 50% and drops to zero.
- A full listen gets 50% extra weight if the previous full listen of the same song was within 7 days. A full listen is a play worth +1.0 in the table.
- A song that caught your eye gets 50% extra weight if it scores positive points and starts within 40 seconds of the last browsing play. Midnight uses playback timing to spot this.

## Likes
- A heart counts as a 5-star rating, worth 8 points. Hearts synced from a phone count too. Unliking clears the rating.
- Play points run from -5 to +5 at most. The positive cap halves every 15 days since the last play, so old favorites lose their play boost. Hearts keep their rating points.
- If the last 3 counted plays were skips and the latest was within 14 days, the song keeps only 20% of its positive affinity. Browsing skips between different songs are left out of the streak.

## Song score
- Midnight maps song points to a range of -1 to 1, then uses weighted averages for artists and genres.
- An artist with a positive average can get a depth bonus from recent listening across their songs. Copies of the same song count once for depth.
- The base score is 60% song affinity, 25% artist affinity and 15% genre affinity.
- A heart adds 0.25 outside a skip cooldown. Songs with no play or rating score add 0.1. A song can get up to 0.08 for matching moods you play at that hour.
- Midnight adds a little randomness when picking songs. With fewer than 20 plays, genre and tempo also help guide the picks.

## Moods (13)
- A saved mood takes priority. The usual match adds 0.6 for genre and 0.4 for a tempo in range. A song needs 0.6 to qualify, and a known tempo outside the range usually rules it out.
- Heartbreak can use lyrics, saved song facts or title clues and can override tempo. Love Songs and Romance use lyric or song-fact clues too. Love Songs allows a slightly faster tempo when it finds a love theme.
- Energetic can include fast songs without a matching genre. Acoustic versions are ruled out of Energetic and Workout.

## Made lists
- **Mood mixes** have up to 40 songs. They aim for 40% favorites and 20% exploration. They can relax the 3-song artist cap when few artists fit.
- **Daily Mixes** group artists you play in the same session. Genre mixes can fill spare slots, up to 6 mixes total. Midnight rebuilds the lists when the date changes.
- **On Repeat** ranks positive plays from the last 30 days, with full listens worth more than partial ones.
- **Repeat Rewind** ranks songs you played repeatedly more than 30 days ago and leaves out On Repeat songs.
- **Discover** starts with unplayed songs by artists or in genres you like. If it needs more, it can add songs you played once more than 30 days ago in genres you like.
- **DJ** picks up to 30 songs and aims for 40% favorites, 30% suited to the time of day and 30% discovery.

## Smart Shuffle
Smart Shuffle adds a suggestion after every third playlist song while picks are available. It can put picks at the end of a playlist with fewer than three songs. It is off during DJ playback.

A pick needs an artist, genre or mood in common with the playlist. It gets +100 for a heart, +40 for appearing in a list named or subtitled like On Repeat or Favorites, +12 for a shared artist, +8 per shared genre and +4 for a shared mood. It also gets +0.5 per list appearance, up to five appearances. Library and DJ lists do not count toward that last bonus.

## Housekeeping
- Midnight spreads artists out and tries to avoid big jumps in tempo and genre when ordering mixes.
- Made lists pick one copy when tracks match as the same song. They prefer liked copies, then the most played, then FLAC.
- Midnight uses folder names and tags to spot game rips, and file names and titles to spot vocal-remover stems. It leaves those tracks out of made lists.

## Mini-player

Use **Open Mini-Player** in the playback bar, the arrows icon next to the volume slider. It hides the main window and opens a small window that stays on top. It shows the cover and song info, with play, pause, skip and seek controls. Use the restore button to get the main window back.

## Exclusive mode

**Exclusive mode (bit-perfect)** is off by default. Turn it on in Settings to use WASAPI exclusive output. With a supported stereo format, playback is bit-perfect at 100% volume. Crossfade, volume levelling and EQ pause while exclusive output is active. If the device refuses the format, Midnight plays the song through shared output. Some devices only take one rate, so for example a USB audio device that only offers 48 kHz can't play 44.1 kHz songs in exclusive mode.

## Folder covers

If the songs in a folder all have the same album tag, Midnight can use `cover.jpg`, `cover.png`, `folder.jpg` or `folder.png`. Art embedded in a song takes priority. With Online lookups on, Midnight can look for missing covers on the web.

## Phone sync

Click **Sync phone** on Home and put the PC and phone on the same local network. In Midnight on your phone, open **Settings**, then **Phone sync**, and enter the code from the PC the first time. After pairing, tap **Sync** on the phone while the PC is ready. Sync can transfer music files, playlists, hearts and play history.

## Visualizer

Open **Visualizer** from the menu. The page shows pictures and bars that move with the music. **Visualizer sync** adjusts the timing, and the **Visualizer** switch in Settings turns it off.

## Lyrics

Click the microphone icon by the playback controls to open full-screen lyrics. Click it again or press Esc to go back. A matching `.lrc` or `.txt` file beside the song takes priority. Midnight can also find lyrics in song tags or look them up on LRCLIB when Online lookups is on. Timed lyrics follow playback. Plain lyrics scroll by hand.

## DJ voice

The DJ introduces the opening song, then speaks every two or three songs in its set. It picks lines from a local bank by default and can use listening history and song facts. A separate local voice setup records the lines ahead of playback. The DJ skips an intro if its audio is missing. The installer and portable download leave the DJ off on first run and omit the local voice setup.
