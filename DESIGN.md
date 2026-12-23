# Midnight — Design direction

Applies to the Midnight window (`plugin/ui_view.cpp`, `ui_view.h` and the `plugin/ui_*.cpp` files listed in `plugin/ui_sources.bat`) and its `theme.json`. Read it with `RULES.md` before touching any UI.

**Source of direction.** Mood, cover style and layered surfaces come from the owner's answers: *cool and nocturnal*, *clear hierarchy*, *no clutter*. Desktop ergonomics pair a familiar music-player workspace (`Your Library` left rail, top navigation & search bar, central editorial shelves, collapsible right rail, and bottom playback bar) with Midnight's cool nocturnal palette.

**Design Read.** Midnight: a calm desktop music player built for long listening sessions on Ink and Night slate, with Ember reserved strictly for active playback and live controls.
**Dials: ENERGY 2 / RHYTHM 2 / MOTION 1.** Plain 150–250 ms fades and slides when enabled; zero neon, zero bounce, zero glow.

---

## Identity: "late-night drive"

A dark blue-grey room lit calmly without decorative highlights or glow halos. Neutral Ink anchors the window ground and top/bottom transport chrome, while Night slate 8px-radius panels hold the library, center stage, and active side view. Warm Ember (`#E8765C`) marks playable content buttons, progress, liked hearts, active toggles, and live output controls. Everything else stays cool, matte, and legible.

## Palette

Two cores plus one accent (R-29). Neutrals do not count. These are the defaults: since 1.0.2 the listener can pick their own accent and background in Settings.

| Role | Name | Hex | Used for |
|---|---|---|---|
| Ground (L0) | Ink | `#080D1F` | Window background, top bar, bottom bar, gaps between panels |
| Panel (L1) | Night slate | `#0F1730` | Left library panel, center main panel, collapsible right panel |
| Raised (L2) | Dusk | `#18224A` | Shortcut tiles, inactive chips, hover rows, cards on hover, menus |
| Floating (L3) | Moonlit | `#222F5E` | Hover highlight accents |
| Text | Bone | `#E8E4DA` | Titles, track names, active filter chips, bottom play/pause button |
| Secondary text | Mist | `#9AA3B5` | Artists, albums, genres, table headers, subtitles, timestamps |
| Core 2 | Harbor teal | `#3E7C86` | Subtle default header tint, avatar tint, recommended row tags, drag indicators |
| Accent | Ember | `#E8765C` | Content play buttons, DJ action button, progress fill, active track & playlist titles, liked hearts, active bar toggles & dots, active Connect device & strip, Settings switches |
| Text on accent | Soot | `#1A0E0B` | Glyphs and text drawn on Ember |
| Sound bars | Steel | `#6F86A6` | The small spectrum in the bottom bar (`Theme.bars`) |

Contrast (R-25), measured against the panel `#0F1730`: Bone is above 13:1, Mist about 7:1. Ember on Soot is about 6.4:1. Ember is strictly reserved for primary play controls on content, playback progress, liked hearts, active state markers, active output selection, and Settings switches. It does not appear on passive chrome, avatar circles, or decorative halos.

**Cover colors are not rainbow.** Playlist covers do not pick any hue from a name. Each cover takes one pair from the cover set below, chosen by the name's hash, so every cover belongs to the same family as the room.

| Pair | Light end | Dark end |
|---|---|---|
| Harbor | `#4C8F9A` | `#16303A` |
| Dusk violet | `#6A68A8` | `#1E1C3E` |
| Ember | `#C8664F` | `#3A1A1A` |
| Moss | `#5F8F72` | `#14281F` |
| Plum | `#8A5B86` | `#2A1730` |
| Steel | `#6F86A6` | `#1C283C` |
| Sand | `#B49866` | `#3A2E1A` |
| Rose clay | `#B8727E` | `#33181F` |

Moods map to fixed pairs so a mood always looks the same: Calm = Harbor, Energetic = Ember, Focus = Steel, Late night = Dusk violet. Liked Songs maps to Dusk violet with a centered Bone heart glyph. Anything else uses the hash.

## Depth and shading

Layered through surface steppings (`#080D1F` Ink ground -> `#0F1730` Night slate panels -> `#18224A` Dusk controls/popups) rather than stacked shadows or glossy rims.

- **Window ground (Ink `#080D1F`):** Holds the top navigation bar and bottom playback bar directly without panel cards or drop shadows.
- **Panels (Night slate `#0F1730`, 8px radius):** Left `Your Library` panel, Center main panel, and collapsible Right panel float cleanly over Ink separated by 8px gutters.
- **No glow:** Zero outer halos, glow rings, or pulsing rims anywhere (`R-13`).
- **No decorative gloss:** Covers show artwork (single cover, split pair, or 2x2 mosaic) blended only with cover-family washes, without glossy white overlays.
- **Page-top tints:** Only covers, mood tiles, and soft vertical bands at the top of pages (`Home`, `Playlist`, `Mix`, `Album`, `Artist`, `DJ`, `Lyrics`) use gradients. Everything else uses flat fills (`R-01`).

## Shape & icons

- **8px** for major panels (`Your Library`, main view, right panel), overlay menus, and hover cards
- **6px** for shelf covers, mood tiles, shortcut tiles, track rows, and collection hero covers
- **4px** for compact 40px-48px row/bar covers and tag pills
- **Pill / Circle** for the top search bar, `+ Create` pill, filter chips, round Home button, play buttons, circular artist covers, and circular profile avatar

All glyphs belong to a single unified 24px vector stroke family (`1.75px` round caps/joins). Outlines are the default; filled glyphs are used strictly for playback controls (`Play`, `Prev`, `Next`) and active/current toggle states (liked hearts, active `Home`, active `DJ` headphones, active `Lyrics` mic, active `Queue`, active `Sleep`, right panel indicator stripe).

## Typography

Figtree is the only family (open source, SIL OFL; Regular and Bold files in `app/fonts`, loaded from `fonts\` next to the exe). If those files are missing the window falls back to Segoe UI, which ships with Windows.

| Use | Size | Weight |
|---|---|---|
| Collection hero title | 44px (32px narrow) | Bold |
| Page title (`Settings`, `DJ`) | 28px | Bold |
| Shelf heading | 24px | Bold |
| Section/Panel header, Track view title | 15.5px-18px | Bold |
| Card, shortcut tile, library title | 14px | Bold |
| Track title | 14px | Regular |
| Subtitles, 2-line mix artists, column headers (`Title`, `Album`, `Genre`) | 13px | Regular Mist (column kind labels Bold) |
| Seek/queue subtext | 11.5px-12px | Regular Mist |

Sentence case is used consistently (`Liked Songs` proper title, `#`, `Title`, `Album`, `Genre`, `Show all`, `Show less`, `Your Library`). No uppercase tracking headers (`R-06`).

## Layout (RHYTHM 2)

Four regions inside a single frameless window over `#080D1F` Ink:

- **Top bar (52px on Ink ground):** Left `"⋯"` app menu, Back `<`, Forward `>`; centered circular Home button and pill search bar (`"What do you want to play?"`) with a thin vertical divider and Browse icon at the right end; circular profile avatar at right.
- **Left panel (`Your Library`, 268px-288px expanded, 72px icon rail below 960px or when collapsed):** Header `"Your Library"` with collapse button and `"+ Create"` pill; filter chips (`Playlists`, `Albums`, `Artists`, `Mixes`); inline search button + `"Recents"` / `"Alphabetical"` sort control; 64px rows with 48px covers (circular for artists) and concise Mist subtitles (`"Playlist • 12 songs"`, `"Album • Kingo Hamada"`, `"Mix"`, `"Artist"`). `Liked Songs` stays pinned first, followed by `DJ`, `Your songs`, user playlists, and mixes.
- **Center main panel (`8px` radius, Night slate + soft top tint):**
  - **Home:** Top filter chips (`All`, `Music`) plus quick `Add songs` / `Add folder` pills; compact 48px shortcut grid; followed by shelves (`Made for you`, `Moods` blended two-cover tiles, `Recently played`, `Jump back in`), each with 24px bold heading and right-aligned clickable `"Show all"` / `"Show less"`. Cards show square `6px`-radius covers, bold title, and 2-line Mist subtitles (`"Artist A, Artist B and more"`), lightening subtly in place on hover while revealing a bottom-right Ember play button.
  - **Search:** Empty query displays `"Browse all"` mood tiles; active query shows matching `Songs`, `Artists`, and `Albums`.
  - **Playlist / Mix / Album / Artist:** Hero header (`180px` cover or `2x2` mosaic for mixes, kind label, large title, Mist `"N songs, X hr Y min"`), action row (`56px` Ember play, shuffle, heart, `"⋯"` menu, plus `Add songs` / `Add folder` pills where editable), and 56px track table (`# / Title / Album / Genre / <clock>`) with currently playing track number and title in Ember plus per-row heart actions.
- **Collapsible right panel (`272px-320px`, `8px` radius, toggled from bottom bar):** Reused across four views, each with a `52px` header and close `X`:
  - **Now Playing view:** Active list title, large cover, song title + clickable artist + Ember heart button, DJ speaking caption card (when active), `"About the artist"` card (factual library song count, opens Artist page), and `"Next in queue"` preview with `"Open queue"` link.
  - **Queue:** `"Now playing"` row in Ember, `"Next in queue"` (with `"Clear queue"`, drag-to-reorder, row menu, and remove X), and `"Next from ..."` upcoming tracks.
  - **Lyrics:** Soft cover-tinted wash, track header, `"Earlier"` / offset / `"Later"` timing controls, wrapped synced or plain lyrics with click-to-seek and active-line alpha fading.
  - **Connect:** `"Connect"` title + close `X`, highlighted current device card with Ember icon/label, and `"Select another device"` selectable output list.
- **Bottom bar (80px on Ink ground + 22px strip when external output active):** Left track cover + title/artist + Ember heart; center shuffle/prev/round Bone play-pause/next/repeat over `4px` Ember progress seek bar with timestamps, and (own app only) a small Steel spectrum with falling Bone caps standing on each end of it; right icon group ordered `sleep timer, lyrics, queue, connect, now-playing view, volume`; `"Playing on ..."` Ember output strip below when using a non-default device.

## Motion

Plain transitions only, all within `150–250 ms` (`200 ms` page fade/10px rise, `200 ms` right-panel fade, `200 ms` lyric scroll & line alpha fade, `250 ms` DJ top tint blend) and skipped completely when `Animations` is disabled (`MOTION 1`). Zero bouncy scales, zero hover `3px` card lifts, zero heart pop scaling, zero play-button expansion, and zero pulsing/halo rings.

## States (R-27)

List and search views show concise factual empty states using real counts and library status. No fake listeners, no invented play counts, no emoji.

The Linux build has its own defaults, a soft pink version set in `linux/theme_linux.patch`.

## theme.json mapping

`theme.json` keys map to this direction like so:

`bg` = Ink, `surface` = Night slate, `surface2` = Dusk, `text` = Bone, `subtext` = Mist, `accent` = Ember, `accentText` = Soot. Radius default 10 in JSON config; panel surfaces render at 8px. Core 2 (Harbor teal `#3E7C86`) and the cover set are fixed by the design, not by the color wheel.

## DJ screen

- **Entry and layout:** `DJ` lives as a row in `Your Library` (near the top in `All` and `Mixes`), plus a shortcut tile and card in Home (`Made for you` when `All` chip is selected). Opening it navigates the center panel to the `DJ` screen while keeping the Top Bar navigation (`Back`/`Forward`), Left Library, Right Panel, and Bottom Bar intact.
- **DJ cover & controls:** Shows a clean cover (`8px` radius; track artwork when playing, or DJ cover when idle) framed by a solid `2px` Ember outline while speaking (no multi-layer glow halos and no expanding ripple rings), title/artist below, a flat circular Ember DJ headphones button (hover lightens cleanly without growing/glowing), and an adjacent Dusk `Off` button when enabled.
- **States:** While preparing its initial intro before ready, DJ entries read `"DJ loading"` and are dimmed/disabled; clicking starts intro-then-play with broadcast ducking and `dj_voice.wav` / SAPI fallback cleanly separated in the audio layer.
- **Skipping & background worker behavior:** Unchanged (`dj.py`, 4s talk window, 10-track lookahead, `dj_off` state, shuffle save/restore, `dj_sessions.json` fresh set per start).
