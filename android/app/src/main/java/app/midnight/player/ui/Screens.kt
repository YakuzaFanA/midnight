package app.midnight.player.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.gestures.scrollBy
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.*
import androidx.compose.material.icons.outlined.*
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.Sort
import androidx.compose.material.icons.automirrored.rounded.ViewList
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.DragHandle
import androidx.compose.material.icons.rounded.Equalizer
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.GridView
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Lyrics
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.PlaylistRemove
import androidx.compose.material.icons.rounded.Public
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.Shuffle
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.material3.TextFieldDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import app.midnight.player.data.Backup
import app.midnight.player.data.BackupException
import app.midnight.player.taste.Moods
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.text.DateFormat
import java.util.Date

// ---------------- Search ----------------

@Composable
fun SearchScreen() {
    val s = rememberLibraryState()
    val nav = LocalNav.current
    val player = LocalPlayer.current
    val state by player.state.collectAsState()
    var query by rememberSaveable { mutableStateOf("") }
    val q = query.trim().lowercase()
    val results = remember(q, s.tracks) {
        if (q.isEmpty()) emptyList() else s.tracks.filter {
            it.title.lowercase().contains(q) || it.artist.lowercase().contains(q) || it.album.lowercase().contains(q) || it.genre.lowercase().contains(q)
        }.take(200)
    }
    Column(Modifier.fillMaxSize().background(Mid.Ink)) {
        PageHeader("Search")
        TextField(
            query, { query = it }, Modifier.padding(horizontal = 16.dp).fillMaxWidth(),
            placeholder = { Text("What do you want to listen to?", color = Mid.Soot.copy(alpha = 0.6f)) },
            leadingIcon = { Icon(Icons.Rounded.Search, null, tint = Mid.Soot) },
            trailingIcon = { if (query.isNotEmpty()) IconButton({ query = "" }) { Icon(Icons.Rounded.Close, "Clear search", tint = Mid.Soot) } },
            singleLine = true, shape = RoundedCornerShape(6.dp),
            colors = TextFieldDefaults.colors(
                focusedContainerColor = Mid.Bone, unfocusedContainerColor = Mid.Bone, focusedTextColor = Mid.Soot, unfocusedTextColor = Mid.Soot,
                focusedIndicatorColor = Color.Transparent, unfocusedIndicatorColor = Color.Transparent, cursorColor = Mid.Soot,
            ),
        )
        if (q.isEmpty()) {
            val moods = s.mixes.filter { it.kind == "mood" }
            val genres = remember(s.tracks) {
                s.tracks.flatMap { Moods.trackGenres(it.genre) }.groupingBy { it }.eachCount().entries
                    .sortedByDescending { it.value }.take(12).map { it.key }
            }
            val moodCovers = remember(moods, s.tracks) {
                val byId = s.tracks.associateBy { it.id }
                val used = HashSet<String>()
                moods.associate { m ->
                    val covers = m.trackIds.mapNotNull { byId[it]?.cover }
                    val pick = covers.firstOrNull { it !in used } ?: covers.firstOrNull()
                    if (pick != null) used += pick
                    m.id to pick
                }
            }
            val genreCovers = remember(genres, s.tracks) {
                val used = HashSet<String>()
                genres.associateWith { g ->
                    val covers = s.tracks.filter { it.cover != null && g in Moods.trackGenres(it.genre) }.mapNotNull { it.cover }
                    val pick = covers.firstOrNull { it !in used } ?: covers.firstOrNull()
                    if (pick != null) used += pick
                    pick
                }
            }
            LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(top = 8.dp, bottom = BottomRoom)) {
                if (moods.isNotEmpty()) {
                    item { Text("Browse all", Modifier.padding(horizontal = 16.dp, vertical = 12.dp), color = Mid.Bone, fontSize = 16.sp, fontWeight = FontWeight.Bold) }
                    items(moods.chunked(2), key = { row -> row.joinToString(",") { it.id } }) { row ->
                        Row(
                            Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(bottom = 12.dp),
                            horizontalArrangement = Arrangement.spacedBy(12.dp),
                        ) {
                            row.forEach { m ->
                                Box(Modifier.weight(1f)) {
                                    BrowseTile(m.name.removeSuffix(" Mix"), m.id, m.mood, moodCovers[m.id]) {
                                        nav.open(Route.Detail("mix:${m.id}"))
                                    }
                                }
                            }
                            if (row.size == 1) Spacer(Modifier.weight(1f))
                        }
                    }
                }
                if (genres.isNotEmpty()) {
                    item {
                        Text(
                            "Discover something new",
                            Modifier.padding(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 12.dp),
                            color = Mid.Bone,
                            fontSize = 18.sp,
                            fontWeight = FontWeight.Bold,
                        )
                    }
                    item {
                        LazyRow(contentPadding = PaddingValues(horizontal = 16.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                            items(genres, key = { it }) { g ->
                                GenreReelCard(g.replaceFirstChar { it.uppercase() }, g, genreCovers[g]) { query = g }
                            }
                        }
                    }
                }
            }
        } else if (results.isEmpty()) {
            Text("No songs match \"$query\". Try an artist, album or genre.", Modifier.padding(16.dp), color = Mid.Mist)
        } else {
            LazyColumn(contentPadding = PaddingValues(top = 8.dp, bottom = BottomRoom)) {
                items(results, key = { it.id }) { t ->
                    TrackRow(t, t.id == state.currentId, { player.play(results.map { it.id }, results.indexOf(t), "track:${t.id}") })
                }
            }
        }
    }
}

@Composable
private fun BrowseTile(title: String, seed: String, mood: String?, cover: String?, onClick: () -> Unit) {
    val (light, dark) = Mid.pairFor(seed, mood)
    Box(Modifier.fillMaxWidth().height(96.dp).clip(RoundedCornerShape(8.dp)).background(Brush.linearGradient(listOf(light, dark))).clickable(onClick = onClick)) {
        Text(title, Modifier.padding(12.dp), color = Mid.Bone, fontSize = 16.sp, fontWeight = FontWeight.Bold)
        if (cover != null) Cover(cover, seed, Modifier.align(Alignment.BottomEnd).offset(x = 16.dp, y = 4.dp).rotate(25f).size(64.dp).shadow(6.dp, RoundedCornerShape(4.dp)), 4.dp, maxPx = 128)
    }
}

@Composable
private fun GenreReelCard(label: String, seed: String, cover: String?, onClick: () -> Unit) {
    Box(
        Modifier
            .width(120.dp)
            .aspectRatio(9f / 16f)
            .clip(RoundedCornerShape(8.dp))
            .clickable(onClick = onClick),
    ) {
        Cover(cover, seed, Modifier.fillMaxSize(), 0.dp, maxPx = 400)
        Box(
            Modifier.fillMaxSize().background(
                Brush.verticalGradient(
                    0.45f to Color.Transparent,
                    0.78f to Mid.Shadow.copy(alpha = 0.72f),
                    1f to Mid.Shadow.copy(alpha = 0.94f),
                ),
            ),
        )
        Text(
            label,
            Modifier.align(Alignment.BottomStart).padding(12.dp),
            color = Mid.Bone,
            fontSize = 15.sp,
            fontWeight = FontWeight.Bold,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

// ---------------- Your Library ----------------

@Composable
fun LibraryScreen() {
    val s = rememberLibraryState()
    val nav = LocalNav.current
    val player = LocalPlayer.current
    val state by player.state.collectAsState()
    var filter by rememberSaveable { mutableStateOf("Playlists") }
    var recentsFirst by rememberSaveable { mutableStateOf(true) }
    var grid by rememberSaveable { mutableStateOf(false) }
    var searching by rememberSaveable { mutableStateOf(false) }
    var query by rememberSaveable { mutableStateOf("") }
    Column(Modifier.fillMaxSize().background(Mid.Ink)) {
        PageHeader("Your Library") {
            IconButton({ searching = !searching; if (!searching) query = "" }) { Icon(Icons.Outlined.Search, "Search in Your Library", tint = Mid.Bone) }
            IconButton({ nav.createOpen = true }) { Icon(Icons.Outlined.Add, "Create playlist", tint = Mid.Bone) }
        }
        if (searching) {
            TextField(
                query, { query = it }, Modifier.padding(horizontal = 16.dp, vertical = 4.dp).fillMaxWidth(),
                placeholder = { Text("Search in Your Library", color = Mid.Mist) }, singleLine = true, shape = RoundedCornerShape(6.dp),
                leadingIcon = { Icon(Icons.Rounded.Search, null, tint = Mid.Mist) },
                trailingIcon = { if (query.isNotEmpty()) IconButton({ query = "" }) { Icon(Icons.Rounded.Close, "Clear search", tint = Mid.Mist) } },
                colors = TextFieldDefaults.colors(
                    focusedContainerColor = Mid.Dusk, unfocusedContainerColor = Mid.Dusk, focusedTextColor = Mid.Bone, unfocusedTextColor = Mid.Bone,
                    focusedIndicatorColor = Color.Transparent, unfocusedIndicatorColor = Color.Transparent, cursorColor = Mid.Bone,
                ),
            )
        }
        LazyRow(contentPadding = PaddingValues(horizontal = 16.dp, vertical = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            items(listOf("Playlists", "Albums", "Artists")) { f ->
                FilterChip(filter == f, { filter = f }, { Text(f, fontSize = 14.sp) }, shape = RoundedCornerShape(16.dp),
                    colors = FilterChipDefaults.filterChipColors(containerColor = Mid.Dusk, labelColor = Mid.Bone, selectedContainerColor = Mid.Harbor, selectedLabelColor = Mid.Bone),
                    border = null)
            }
        }
        Row(Modifier.fillMaxWidth().padding(start = 8.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Row(Modifier.clip(RoundedCornerShape(6.dp)).clickable { recentsFirst = !recentsFirst }.padding(horizontal = 8.dp, vertical = 10.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.AutoMirrored.Rounded.Sort, null, tint = Mid.Bone, modifier = Modifier.size(18.dp))
                Text(if (recentsFirst) "Recents" else "Alphabetical", Modifier.padding(start = 8.dp), color = Mid.Bone, fontSize = 14.sp, fontWeight = FontWeight.Bold)
            }
            Spacer(Modifier.weight(1f))
            IconButton({ grid = !grid }) {
                Icon(if (grid) Icons.AutoMirrored.Rounded.ViewList else Icons.Rounded.GridView, if (grid) "Show as list" else "Show as grid", tint = Mid.Bone)
            }
        }
        val all: List<SongList> = when (filter) {
            "Artists" -> s.tracks.map { it.artistName }.filter { it.isNotBlank() }.distinct().sortedBy { it.lowercase() }.mapNotNull { s.resolve("artist:$it") }
            "Albums" -> s.tracks.map { it.album to it.artistName }.filter { it.first.isNotBlank() }.distinct().sortedBy { it.first.lowercase() }
                .mapNotNull { s.resolve("album:${it.first}|${it.second}") }
            else -> listOfNotNull(s.resolve("liked")) + s.playlists.mapNotNull { s.resolve("playlist:${it.id}") } + s.mixes.mapNotNull { s.resolve("mix:${it.id}") }
        }
        val q = query.trim().lowercase()
        val filtered = if (q.isEmpty()) all else all.filter { it.title.lowercase().contains(q) || it.subtitle.lowercase().contains(q) }
        val rank = s.recent.withIndex().associate { it.value to it.index }
        val rows = if (recentsFirst) filtered.sortedBy { rank[it.key] ?: Int.MAX_VALUE } else filtered.sortedBy { it.title.lowercase() }
        val playingKey = s.recent.firstOrNull()?.takeIf { state.currentId != null }
        if (rows.isEmpty()) {
            Text(if (q.isNotEmpty()) "Nothing in Your Library matches \"$query\"." else "Nothing here yet. Add a music folder in Settings, then scan.",
                Modifier.padding(16.dp), color = Mid.Mist)
        } else if (grid) {
            LazyVerticalGrid(GridCells.Fixed(3), contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = BottomRoom),
                horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                items(rows, key = { it.key }) { l ->
                    Column(Modifier.clickable { nav.open(Route.Detail(l.key)) }) {
                        LibraryCover(l, Modifier.fillMaxWidth().aspectRatio(1f))
                        Text(l.title, Modifier.padding(top = 6.dp), color = if (l.key == playingKey) Mid.HarborLit else Mid.Bone, fontSize = 13.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    }
                }
            }
        } else {
            LazyColumn(contentPadding = PaddingValues(bottom = BottomRoom)) {
                items(rows, key = { it.key }) { l ->
                    Row(Modifier.fillMaxWidth().clickable { nav.open(Route.Detail(l.key)) }.padding(horizontal = 16.dp, vertical = 7.dp), verticalAlignment = Alignment.CenterVertically) {
                        LibraryCover(l, Modifier.size(68.dp))
                        Column(Modifier.padding(start = 14.dp)) {
                            Text(l.title, color = if (l.key == playingKey) Mid.HarborLit else Mid.Bone, fontSize = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Spacer(Modifier.height(2.dp))
                            val kind = when (l.key.substringBefore(':')) { "playlist", "liked" -> "Playlist"; "mix" -> "Mix"; "album" -> "Album"; "artist" -> "Artist"; else -> "" }
                            val detail = when {
                                l.key.startsWith("album:") -> l.subtitle
                                l.ids.size == 1 -> "1 song"
                                else -> "${l.ids.size} songs"
                            }
                            Text(listOf(kind, detail).filter { it.isNotBlank() }.joinToString(" • "), color = Mid.Mist, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun LibraryCover(l: SongList, modifier: Modifier) {
    when {
        l.key == "liked" -> LikedCover(modifier)
        l.key.startsWith("mix:") || l.key.startsWith("playlist:") -> QuadCover(l.covers, l.title, modifier, 4.dp, l.mood, maxPx = 200)
        l.key.startsWith("artist:") -> Cover(l.covers.firstOrNull(), l.title, modifier.clip(CircleShape), 0.dp, maxPx = 200)
        else -> Cover(l.covers.firstOrNull(), l.title, modifier, 4.dp, maxPx = 200)
    }
}

// ---------------- Settings (Spotify layout: two tiles, then icon rows) ----------------

@Composable
internal fun SettingsTopBar(title: String, onBack: () -> Unit) {
    Box(Modifier.fillMaxWidth().background(Mid.Slate).statusBarsPadding().height(60.dp)) {
        IconButton(onBack, Modifier.align(Alignment.CenterStart).padding(start = 4.dp)) {
            Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back", tint = Mid.Bone)
        }
        Text(title, Modifier.align(Alignment.Center), color = Mid.Bone, fontSize = 18.sp, fontWeight = FontWeight.Bold)
    }
}

@Composable
internal fun midnightSwitchColors() = SwitchDefaults.colors(
    checkedTrackColor = Mid.Harbor,
    checkedThumbColor = Mid.Bone,
    uncheckedTrackColor = Mid.Dusk,
    uncheckedThumbColor = Mid.Mist,
)

@Composable
fun SettingsScreen() {
    val library = LocalLibrary.current
    val nav = LocalNav.current
    val folders by library.folders.collectAsState()
    val scan by library.scan.collectAsState()
    val settings by library.settings.collectAsState()
    val tracks by library.tracks.collectAsState()
    val songCount = if (scan.running && scan.found > 0) scan.found else tracks.size
    val context = LocalContext.current
    var backupMessage by remember { mutableStateOf<String?>(null) }
    val saveBackup = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri: Uri? ->
        if (uri != null) library.scope.launch {
            backupMessage = try {
                withContext(Dispatchers.IO) {
                    val text = library.exportBackup()
                    (context.contentResolver.openOutputStream(uri, "wt") ?: error("The file could not be opened")).use { it.write(text.toByteArray()) }
                    library.backupSummary()
                }
            } catch (e: Exception) { "The backup could not be saved: ${e.message ?: "unknown error"}" }
        }
    }
    val openBackup = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) library.scope.launch {
            backupMessage = try {
                withContext(Dispatchers.IO) {
                    val text = (context.contentResolver.openInputStream(uri) ?: error("The file could not be opened")).use { String(it.readBytes()) }
                    library.importBackup(text)
                }
            } catch (e: BackupException) { e.message } catch (e: Exception) { "The backup could not be restored: ${e.message ?: "unknown error"}" }
        }
    }
    LazyColumn(Modifier.fillMaxSize().background(Mid.Ink), contentPadding = PaddingValues(bottom = BottomRoom)) {
        item {
            SettingsTopBar("Settings") { nav.back() }
            Text("Midnight", Modifier.fillMaxWidth().padding(top = 24.dp), color = Mid.Bone, fontSize = 20.sp, fontWeight = FontWeight.Bold, textAlign = TextAlign.Center)
            Text(
                "$songCount ${if (songCount == 1) "song" else "songs"} in ${folders.size} ${if (folders.size == 1) "folder" else "folders"}",
                Modifier.fillMaxWidth().padding(top = 4.dp),
                color = Mid.Mist,
                fontSize = 14.sp,
                textAlign = TextAlign.Center,
            )
            Row(Modifier.padding(16.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                SettingsTile(
                    Icons.Outlined.Refresh,
                    if (scan.running) "Scanning…" else "Scan now",
                    if (scan.running) scan.message else if (scan.lastScan > 0) "Last " + DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(scan.lastScan)) else "Not scanned yet",
                    Modifier.weight(1f),
                    enabled = folders.isNotEmpty() && !scan.running,
                ) { library.scanNow() }
                val online = settings.onlineCovers || settings.onlineLyrics
                SettingsTile(Icons.Outlined.Public, "Online lookups", if (online) "On" else "Off", Modifier.weight(1f)) {
                    library.setSettings(settings.copy(onlineCovers = !online, onlineLyrics = !online))
                }
            }
        }
        item {
            SettingsRow(Icons.Outlined.Tune, "Playback", "Gapless playback • Crossfade • Autoplay") { nav.open(Route.Playback) }
            SettingsRow(
                Icons.Outlined.Equalizer,
                "Equalizer",
                listOf(if (settings.eqEnabled) "On" else "Off", settings.eqPreset).joinToString(" • "),
            ) { nav.open(Route.Equalizer) }
            SettingsRow(Icons.Outlined.Folder, "Music folders", folders.joinToString(" • ") { it.name }.ifBlank { "Add the folders your music is in" }) { nav.open(Route.Folders) }
            SettingsRow(Icons.Outlined.Backup, "Back up your library", "Likes, playlists, play history and settings in one file you keep") {
                saveBackup.launch(Backup.fileName(java.time.LocalDate.now()))
            }
            SettingsRow(Icons.Outlined.Restore, "Restore from a backup", "Adds to what is on this phone; nothing is removed") {
                openBackup.launch(arrayOf("application/json", "application/octet-stream", "text/plain"))
            }
            backupMessage?.let { Text(it, Modifier.padding(horizontal = 16.dp, vertical = 8.dp), color = Mid.Bone, fontSize = 14.sp) }
            SettingsRow(Icons.Outlined.Image, "Find missing covers", "iTunes • MusicBrainz / Cover Art Archive", toggle = settings.onlineCovers) {
                library.setSettings(settings.copy(onlineCovers = !settings.onlineCovers))
            }
            SettingsRow(Icons.Outlined.Lyrics, "Find lyrics", "LRCLIB • synced lyrics scroll with the song", toggle = settings.onlineLyrics) {
                library.setSettings(settings.copy(onlineLyrics = !settings.onlineLyrics))
            }
            Text(
                "Online lookups send only the artist, album and song title. Nothing else leaves your phone.",
                Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
                color = Mid.Mist,
                fontSize = 13.sp,
            )
            SettingsRow(Icons.Outlined.Info, "About", "Midnight 1.0 • icon: Phosphor moon-stars (MIT)") {}
        }
    }
}

@Composable
private fun SettingsTile(icon: ImageVector, title: String, detail: String, modifier: Modifier, enabled: Boolean = true, onClick: () -> Unit) {
    Column(
        modifier.clip(RoundedCornerShape(10.dp)).background(Mid.Dusk).clickable(enabled = enabled, onClick = onClick).padding(vertical = 18.dp, horizontal = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Icon(icon, null, tint = Mid.Bone, modifier = Modifier.size(24.dp))
        Text(title, Modifier.padding(top = 8.dp), color = Mid.Bone, fontSize = 15.sp, maxLines = 1)
        Text(detail, color = Mid.Mist, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun SettingsRow(icon: ImageVector, title: String, detail: String, toggle: Boolean? = null, onClick: () -> Unit) {
    Row(Modifier.fillMaxWidth().clickable(onClick = onClick).padding(horizontal = 16.dp, vertical = 14.dp), verticalAlignment = Alignment.CenterVertically) {
        Icon(icon, null, tint = Mid.Bone, modifier = Modifier.size(24.dp))
        Column(Modifier.weight(1f).padding(horizontal = 18.dp)) {
            Text(title, color = Mid.Bone, fontSize = 18.sp)
            Text(detail, color = Mid.Mist, fontSize = 14.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
        if (toggle != null) Switch(toggle, { onClick() }, colors = midnightSwitchColors())
    }
}

// ---------------- A list of songs (mix, playlist, album, artist, Liked Songs) ----------------

@Composable
fun DetailScreen(key: String) {
    val s = rememberLibraryState()
    val nav = LocalNav.current
    val player = LocalPlayer.current
    val library = LocalLibrary.current
    val state by player.state.collectAsState()
    val list = s.resolve(key)
    if (list == null) {
        Column(Modifier.fillMaxSize().background(Mid.Ink)) {
            IconButton({ nav.back() }, Modifier.statusBarsPadding()) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back", tint = Mid.Bone) }
            Text("This list is gone. It may have been deleted, or its songs were removed from the scan.", Modifier.padding(16.dp), color = Mid.Mist)
        }
        return
    }
    val byId = remember(s.tracks) { s.tracks.associateBy { it.id } }
    val songs = list.ids.mapNotNull { byId[it] }
    val tint by produceState<Color?>(null, list.covers.firstOrNull()) { value = list.covers.firstOrNull()?.let { CoverCache.tint(it) } }
    val top = tint?.let { darken(it, 0.8f) } ?: Mid.pairFor(list.title, list.mood).second
    val listState = rememberLazyListState()
    LazyColumn(Modifier.fillMaxSize().background(Mid.Ink).imePadding(), state = listState, contentPadding = PaddingValues(bottom = BottomRoom)) {
        item {
            Column(Modifier.fillMaxWidth().background(Brush.verticalGradient(listOf(top, Mid.Ink))).statusBarsPadding()) {
                IconButton({ nav.back() }) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back", tint = Mid.Bone) }
                Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                    val m = Modifier.size(220.dp).shadow(18.dp, RoundedCornerShape(10.dp))
                    when {
                        key == "liked" -> LikedCover(m)
                        key.startsWith("album:") || key.startsWith("track:") -> Cover(list.covers.firstOrNull(), list.title, m, 10.dp, maxPx = 640)
                        else -> QuadCover(list.covers, list.title, m, 10.dp, list.mood, maxPx = 640)
                    }
                }
                val kind = when {
                    list.mood != null -> Moods.label(list.mood)
                    key.startsWith("mix:") -> "Made for you"
                    key.startsWith("playlist:") || key == "liked" -> "Playlist"
                    key.startsWith("album:") -> "Album"
                    key.startsWith("artist:") -> "Artist"
                    else -> ""
                }
                if (kind.isNotEmpty()) Text(kind, Modifier.padding(start = 16.dp, end = 16.dp, top = 20.dp), color = Mid.Bone, fontSize = 12.sp, fontWeight = FontWeight.Bold)
                Text(list.title, Modifier.padding(horizontal = 16.dp).padding(top = if (kind.isEmpty()) 20.dp else 2.dp), color = Mid.Bone, fontSize = 32.sp, lineHeight = 36.sp, fontWeight = FontWeight.Bold)
                val sub = listOfNotNull(
                    list.subtitle.takeIf { it.isNotBlank() && !it.endsWith(" songs") && !key.startsWith("artist:") },
                    "${songs.size} songs",
                ).joinToString(" · ")
                Text(sub, Modifier.padding(horizontal = 16.dp, vertical = 4.dp), color = Mid.Mist, fontSize = 13.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    if (key.startsWith("playlist:")) {
                        OutlinedButton({ nav.open(Route.EditPlaylist(key.substringAfter(':'))) }) { Text("Edit", color = Mid.Bone) }
                    }
                    Spacer(Modifier.weight(1f))
                    IconButton({ player.play(songs.map { it.id }, 0, key, shuffle = true) }, enabled = songs.isNotEmpty()) {
                        Icon(Icons.Rounded.Shuffle, "Shuffle play", tint = Mid.Bone, modifier = Modifier.size(28.dp))
                    }
                    val recent by library.recent.collectAsState()
                    val thisPlaying = state.isPlaying && recent.firstOrNull() == key && songs.any { it.id == state.currentId }
                    Box(
                        Modifier.size(56.dp).clip(CircleShape).background(Mid.Ember)
                            .clickable(enabled = songs.isNotEmpty()) { if (thisPlaying) player.toggle() else player.play(songs.map { it.id }, 0, key) },
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(if (thisPlaying) Icons.Rounded.Pause else Icons.Rounded.PlayArrow, if (thisPlaying) "Pause" else "Play ${list.title}", tint = Mid.Soot, modifier = Modifier.size(34.dp))
                    }
                }
            }
        }
        if (songs.isEmpty()) item {
            Text(if (key.startsWith("playlist:")) "This playlist is empty. Find songs to add below." else if (key == "liked") "Songs you like show up here. Tap the heart on a song." else "No songs.",
                Modifier.padding(16.dp), color = Mid.Mist)
        }
        items(songs, key = { it.id }) { t ->
            TrackRow(t, t.id == state.currentId, { player.play(songs.map { it.id }, songs.indexOf(t), key) },
                extraMenu = if (key.startsWith("playlist:")) { close ->
                    DropdownMenuItem(
                        { Text("Remove from this playlist") },
                        { library.removeFromPlaylist(key.substringAfter(':'), t.id); close() },
                        leadingIcon = { Icon(Icons.Outlined.PlaylistRemove, null) },
                    )
                } else null)
        }
        if (key.startsWith("playlist:")) addSongsSection(key.substringAfter(':'), songs.map { it.id }, state.currentId, listState)
    }
}

/** Below a playlist, as in Spotify: a search box to find songs to add, and while it is empty, Recommended songs. */
private fun androidx.compose.foundation.lazy.LazyListScope.addSongsSection(playlistId: String, listIds: List<String>, currentId: String?, listState: androidx.compose.foundation.lazy.LazyListState) {
    item(key = "add-songs") {
        val library = LocalLibrary.current
        val tracks by library.tracks.collectAsState()
        val plays by library.plays.collectAsState()
        val liked by library.liked.collectAsState()
        val scope = androidx.compose.runtime.rememberCoroutineScope()
        var query by rememberSaveable { mutableStateOf("") }
        var seed by rememberSaveable { mutableStateOf(System.currentTimeMillis()) }
        val q = query.trim().lowercase()
        val inList = listIds.toSet()
        val found = remember(q, tracks, inList) {
            if (q.isEmpty()) emptyList() else tracks.filter {
                it.id !in inList && (it.title.lowercase().contains(q) || it.artist.lowercase().contains(q) || it.album.lowercase().contains(q))
            }.take(30)
        }
        val recommended by produceState(emptyList<app.midnight.player.data.Track>(), listIds, seed, tracks) {
            value = withContext(Dispatchers.Default) {
                val taste = app.midnight.player.taste.Taste(tracks, plays, System.currentTimeMillis() / 1000, liked.toSet())
                app.midnight.player.taste.PlaylistSuggestions.suggest(taste, listIds, 10, seed, java.time.LocalTime.now().hour)
                    .mapNotNull { taste.byId[it] }
            }
        }
        Column(Modifier.padding(top = 24.dp)) {
            TextField(
                query, { query = it },
                // the box goes to the top of the screen so its results show above the keyboard
                Modifier.padding(horizontal = 16.dp).fillMaxWidth().onFocusChanged {
                    if (it.isFocused) scope.launch { listState.animateScrollToItem(listState.layoutInfo.totalItemsCount - 1) }
                },
                placeholder = { Text("Find songs to add", color = Mid.Mist) },
                leadingIcon = { Icon(Icons.Rounded.Search, null, tint = Mid.Mist) },
                trailingIcon = { if (query.isNotEmpty()) IconButton({ query = "" }) { Icon(Icons.Rounded.Close, "Clear", tint = Mid.Mist) } },
                singleLine = true, shape = RoundedCornerShape(6.dp),
                colors = TextFieldDefaults.colors(
                    focusedContainerColor = Mid.Dusk, unfocusedContainerColor = Mid.Dusk, focusedTextColor = Mid.Bone, unfocusedTextColor = Mid.Bone,
                    focusedIndicatorColor = Color.Transparent, unfocusedIndicatorColor = Color.Transparent, cursorColor = Mid.Bone,
                ),
            )
            if (q.isNotEmpty()) {
                if (found.isEmpty()) Text("No songs match \"$query\".", Modifier.padding(16.dp), color = Mid.Mist)
                found.forEach { AddSongRow(it, it.id == currentId) { library.addToPlaylist(playlistId, it.id) } }
            } else if (recommended.isNotEmpty()) {
                Row(Modifier.fillMaxWidth().padding(start = 16.dp, top = 20.dp), verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text("Recommended songs", color = Mid.Bone, fontSize = 18.sp, fontWeight = FontWeight.Bold)
                        Text("Based on what's in this playlist", color = Mid.Mist, fontSize = 13.sp)
                    }
                    TextButton({ seed = System.currentTimeMillis() }) { Text("Refresh", color = Mid.Bone) }
                }
                recommended.forEach { AddSongRow(it, it.id == currentId) { library.addToPlaylist(playlistId, it.id) } }
            }
        }
    }
}

@Composable
private fun AddSongRow(t: app.midnight.player.data.Track, playing: Boolean, onAdd: () -> Unit) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Cover(t.cover, t.album.ifBlank { t.title }, Modifier.size(48.dp), 4.dp, maxPx = 128)
        Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
            Text(t.title, color = if (playing) Mid.HarborLit else Mid.Bone, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(t.displayArtist, color = Mid.Mist, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        IconButton(onAdd) { Icon(Icons.Outlined.AddCircleOutline, "Add ${t.title} to this playlist", tint = Mid.Bone) }
    }
}

// ---------------- Edit Playlist ----------------

internal data class DragItemSlot(val id: String, val index: Int, val offset: Int, val size: Int)

internal data class DragSwapStep(val targetId: String, val slotShift: Float)

internal fun moveTrackId(ids: List<String>, fromId: String, toId: String): List<String> {
    if (fromId == toId) return ids
    val from = ids.indexOf(fromId)
    val to = ids.indexOf(toId)
    if (from < 0 || to < 0) return ids
    return ids.toMutableList().apply { add(to, removeAt(from)) }
}

internal fun findDragSwapStep(slots: List<DragItemSlot>, draggedId: String, dragOffsetY: Float): DragSwapStep? {
    val currentPos = slots.indexOfFirst { it.id == draggedId }
    if (currentPos < 0) return null
    val current = slots[currentPos]
    val visualTop = current.offset + dragOffsetY
    val visualBottom = visualTop + current.size
    if (dragOffsetY > 0f && currentPos + 1 < slots.size) {
        val next = slots[currentPos + 1]
        if (visualBottom > next.offset + next.size / 2f) {
            return DragSwapStep(next.id, (next.offset + next.size - current.size - current.offset).toFloat())
        }
    }
    if (dragOffsetY < 0f && currentPos - 1 >= 0) {
        val prev = slots[currentPos - 1]
        if (visualTop < prev.offset + prev.size / 2f) {
            return DragSwapStep(prev.id, (prev.offset - current.offset).toFloat())
        }
    }
    return null
}

private fun loadUriBitmap(context: Context, uri: Uri, maxPx: Int): Bitmap? = try {
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
    if (bounds.outWidth <= 0) return null
    var sample = 1
    while (bounds.outWidth / (sample * 2) >= maxPx) sample *= 2
    val opts = BitmapFactory.Options().apply { inSampleSize = sample }
    context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) }
} catch (_: Exception) {
    null
}

@Composable
fun EditPlaylistScreen(id: String) {
    val s = rememberLibraryState()
    val nav = LocalNav.current
    val library = LocalLibrary.current
    val context = LocalContext.current
    val density = LocalDensity.current
    val haptic = LocalHapticFeedback.current
    val playlist = s.playlists.firstOrNull { it.id == id }
    if (playlist == null) {
        Column(Modifier.fillMaxSize().background(Mid.Ink)) {
            SettingsTopBar("Edit playlist") { nav.back() }
            Text("This playlist is gone.", Modifier.padding(16.dp), color = Mid.Mist)
        }
        return
    }

    var draftName by remember(id) { mutableStateOf(playlist.name) }
    var draftTrackIds by remember(id) { mutableStateOf(playlist.trackIds) }
    var pendingCoverUri by remember(id) { mutableStateOf<Uri?>(null) }
    var clearCover by remember(id) { mutableStateOf(false) }

    val byId = remember(s.tracks) { s.tracks.associateBy { it.id } }
    val songs = remember(draftTrackIds, byId) { draftTrackIds.mapNotNull { byId[it] } }
    val songCovers = remember(songs) { songs.mapNotNull { it.cover }.distinct().take(4).ifEmpty { listOf(null) } }
    val hasCustomCover = pendingCoverUri != null || (!clearCover && !playlist.cover.isNullOrEmpty())

    val previewBmp by produceState<Bitmap?>(null, pendingCoverUri) {
        value = pendingCoverUri?.let { uri -> withContext(Dispatchers.IO) { loadUriBitmap(context, uri, 640) } }
    }
    val pickImage = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri: Uri? ->
        if (uri != null) {
            pendingCoverUri = uri
            clearCover = false
        }
    }

    val listState = rememberLazyListState()
    var draggedId by remember(id) { mutableStateOf<String?>(null) }
    var dragOffsetY by remember(id) { mutableFloatStateOf(0f) }

    fun applyDragSwap() {
        val activeId = draggedId ?: return
        val visibleSongs = listState.layoutInfo.visibleItemsInfo.mapNotNull { info ->
            val key = info.key as? String ?: return@mapNotNull null
            if (!key.startsWith("song:")) return@mapNotNull null
            DragItemSlot(key.removePrefix("song:"), info.index, info.offset, info.size)
        }
        val visibleIds = visibleSongs.map { it.id }
        val visibleSet = visibleIds.toSet()
        // Wait for layout to reflect any prior swap before reading item offsets again.
        if (visibleIds != draftTrackIds.filter { it in visibleSet }) return
        val step = findDragSwapStep(visibleSongs, activeId, dragOffsetY) ?: return
        val currentSlot = visibleSongs.first { it.id == activeId }
        val targetSlot = visibleSongs.first { it.id == step.targetId }
        val anchorIdx = listState.firstVisibleItemIndex
        val anchorOffset = listState.firstVisibleItemScrollOffset
        draftTrackIds = moveTrackId(draftTrackIds, activeId, step.targetId)
        if (currentSlot.index == anchorIdx || targetSlot.index == anchorIdx) {
            listState.requestScrollToItem(anchorIdx, anchorOffset)
        }
        dragOffsetY -= step.slotShift
    }

    val edgePx = with(density) { 48.dp.toPx() }
    val bottomCoverPx = with(density) { 160.dp.toPx() }
    val maxStepPx = with(density) { 14.dp.toPx() }
    LaunchedEffect(draggedId) {
        val activeId = draggedId ?: return@LaunchedEffect
        while (draggedId == activeId) {
            val info = listState.layoutInfo
            val slot = info.visibleItemsInfo.firstOrNull { it.key == "song:$activeId" }
            if (slot != null) {
                val visualTop = slot.offset + dragOffsetY
                val visualBottom = visualTop + slot.size
                val topLimit = info.viewportStartOffset + edgePx
                val bottomLimit = (info.viewportEndOffset - bottomCoverPx - edgePx).coerceAtLeast(topLimit + 1f)
                val delta = when {
                    visualTop < topLimit && listState.canScrollBackward ->
                        -((topLimit - visualTop) / edgePx).coerceIn(0.15f, 1f) * maxStepPx
                    visualBottom > bottomLimit && listState.canScrollForward ->
                        ((visualBottom - bottomLimit) / edgePx).coerceIn(0.15f, 1f) * maxStepPx
                    else -> 0f
                }
                if (delta != 0f) {
                    val consumed = listState.scrollBy(delta)
                    if (consumed != 0f) {
                        dragOffsetY += consumed
                        applyDragSwap()
                    }
                }
            }
            delay(16L)
        }
    }

    val cleanName = draftName.trim()
    val canSave = cleanName.isNotEmpty()

    Column(Modifier.fillMaxSize().background(Mid.Ink)) {
        Box(Modifier.fillMaxWidth().background(Mid.Slate).statusBarsPadding().height(60.dp)) {
            IconButton({ nav.back() }, Modifier.align(Alignment.CenterStart).padding(start = 4.dp)) {
                Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back", tint = Mid.Bone)
            }
            Text("Edit playlist", Modifier.align(Alignment.Center), color = Mid.Bone, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            TextButton(
                onClick = {
                    if (cleanName != playlist.name) library.renamePlaylist(id, cleanName)
                    if (draftTrackIds != playlist.trackIds) library.setPlaylistTracks(id, draftTrackIds)
                    when {
                        pendingCoverUri != null -> library.setPlaylistCover(id, pendingCoverUri)
                        clearCover && playlist.cover != null -> library.setPlaylistCover(id, null)
                    }
                    nav.back()
                },
                enabled = canSave,
                modifier = Modifier.align(Alignment.CenterEnd).padding(end = 4.dp),
            ) {
                Text("Save", color = if (canSave) Mid.Ember else Mid.Mist.copy(alpha = 0.4f), fontSize = 15.sp, fontWeight = FontWeight.Bold)
            }
        }

        LazyColumn(
            modifier = Modifier.weight(1f).fillMaxWidth().imePadding(),
            state = listState,
            contentPadding = PaddingValues(bottom = BottomRoom),
        ) {
            item(key = "__header__") {
                Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 20.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                    val launchPicker = { pickImage.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }
                    Box(
                        Modifier.size(168.dp).clip(RoundedCornerShape(10.dp)).clickable(onClick = launchPicker),
                    ) {
                        val bmp = previewBmp
                        when {
                            bmp != null -> Image(bmp.asImageBitmap(), "Playlist cover", Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
                            !clearCover && !playlist.cover.isNullOrEmpty() -> Cover(playlist.cover, draftName, Modifier.fillMaxSize(), 0.dp, maxPx = 640)
                            else -> QuadCover(songCovers, draftName, Modifier.fillMaxSize(), 0.dp, maxPx = 640)
                        }
                    }
                    Spacer(Modifier.height(10.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                        TextButton(launchPicker) {
                            Text("Change image", color = Mid.Bone, fontSize = 14.sp, fontWeight = FontWeight.Medium)
                        }
                        if (hasCustomCover) {
                            TextButton({ pendingCoverUri = null; clearCover = true }) {
                                Text("Remove image", color = Mid.Mist, fontSize = 14.sp)
                            }
                        }
                    }
                    Spacer(Modifier.height(12.dp))
                    TextField(
                        value = draftName,
                        onValueChange = { draftName = it },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("Playlist name", color = Mid.Mist) },
                        singleLine = true,
                        shape = RoundedCornerShape(6.dp),
                        colors = TextFieldDefaults.colors(
                            focusedContainerColor = Mid.Dusk,
                            unfocusedContainerColor = Mid.Dusk,
                            focusedTextColor = Mid.Bone,
                            unfocusedTextColor = Mid.Bone,
                            focusedIndicatorColor = Mid.HarborLit,
                            unfocusedIndicatorColor = Color.Transparent,
                            cursorColor = Mid.Bone,
                        ),
                    )
                }
            }

            if (songs.isEmpty()) {
                item(key = "__empty__") {
                    Text("No songs in this playlist.", Modifier.padding(horizontal = 16.dp, vertical = 8.dp), color = Mid.Mist, fontSize = 14.sp)
                }
            } else {
                items(songs, key = { "song:${it.id}" }) { track ->
                    val isDragging = draggedId == track.id
                    Row(
                        modifier = (if (!isDragging) Modifier.animateItem() else Modifier)
                            .zIndex(if (isDragging) 1f else 0f)
                            .graphicsLayer { translationY = if (isDragging) dragOffsetY else 0f }
                            .fillMaxWidth()
                            .background(if (isDragging) Mid.Moonlit else Color.Transparent)
                            .padding(start = 4.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        IconButton(
                            onClick = { if (draggedId == null) draftTrackIds = draftTrackIds.filterNot { it == track.id } },
                        ) {
                            Icon(Icons.Outlined.RemoveCircleOutline, "Remove ${track.title}", tint = Mid.Mist)
                        }
                        Cover(track.cover, track.album.ifBlank { track.title }, Modifier.size(48.dp), 4.dp, maxPx = 128)
                        Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
                            Text(track.title, color = Mid.Bone, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text(track.displayArtist, color = Mid.Mist, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        Box(
                            Modifier
                                .size(48.dp)
                                .semantics { contentDescription = "Reorder ${track.title}" }
                                .pointerInput(track.id) {
                                    detectDragGesturesAfterLongPress(
                                        onDragStart = {
                                            haptic.performHapticFeedback(HapticFeedbackType.LongPress)
                                            draggedId = track.id
                                            dragOffsetY = 0f
                                        },
                                        onDragEnd = {
                                            draggedId = null
                                            dragOffsetY = 0f
                                        },
                                        onDragCancel = {
                                            draggedId = null
                                            dragOffsetY = 0f
                                        },
                                        onDrag = { change, dragAmount ->
                                            change.consume()
                                            dragOffsetY += dragAmount.y
                                            applyDragSwap()
                                        },
                                    )
                                },
                            contentAlignment = Alignment.Center,
                        ) {
                            Icon(Icons.Rounded.DragHandle, null, tint = if (isDragging) Mid.Bone else Mid.Mist)
                        }
                    }
                }
            }

            item(key = "__delete__") {
                Box(Modifier.fillMaxWidth().padding(top = 24.dp, bottom = 16.dp), contentAlignment = Alignment.Center) {
                    OutlinedButton({
                        library.deletePlaylist(id)
                        nav.back()
                        if (nav.current == Route.Detail("playlist:$id")) nav.back()
                    }) {
                        Text("Delete playlist", color = Mid.Mist)
                    }
                }
            }
        }
    }
}

// ---------------- Music folders and scan ----------------

@Composable
fun FoldersScreen() {
    val library = LocalLibrary.current
    val nav = LocalNav.current
    val folders by library.folders.collectAsState()
    val scan by library.scan.collectAsState()
    val settings by library.settings.collectAsState()
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? -> uri?.let { library.addFolder(it) } }
    LazyColumn(Modifier.fillMaxSize().background(Mid.Ink), contentPadding = PaddingValues(bottom = BottomRoom)) {
        item {
            Row(Modifier.statusBarsPadding().padding(top = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                IconButton({ nav.back() }) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back", tint = Mid.Bone) }
                Text("Music folders", color = Mid.Bone, fontSize = 22.sp, fontWeight = FontWeight.Bold)
            }
            Text("Midnight plays the music in these folders. It reads each file's title, artist, album, genre and cover, and scans again every time the app opens.",
                Modifier.padding(horizontal = 16.dp, vertical = 8.dp), color = Mid.Mist, fontSize = 14.sp)
        }
        item { FolderAccessPrompt(Modifier.padding(horizontal = 16.dp, vertical = 8.dp)) }
        if (folders.isEmpty()) item { Text("No folders yet. Add the folder your music is in, for example Music or Download.", Modifier.padding(16.dp), color = Mid.Bone) }
        items(folders, key = { it.uri }) { f ->
            Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp).clip(RoundedCornerShape(10.dp)).background(Mid.Dusk).padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Outlined.Folder, null, tint = Mid.Harbor, modifier = Modifier.size(24.dp))
                Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
                    Text(f.name, color = Mid.Bone, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(Uri.decode(f.uri.substringAfterLast('/')).substringAfter(':').ifBlank { "Phone storage" }, color = Mid.Mist, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                IconButton({ library.removeFolder(f) }) { Icon(Icons.Rounded.Close, "Remove ${f.name}", tint = Mid.Mist) }
            }
        }
        item {
            Row(Modifier.padding(16.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedButton({ pick.launch(null) }) { Icon(Icons.Rounded.Add, null, tint = Mid.Bone); Text(" Add folder", color = Mid.Bone) }
                Button({ library.scanNow() }, enabled = folders.isNotEmpty() && !scan.running,
                    colors = ButtonDefaults.buttonColors(containerColor = Mid.Ember, contentColor = Mid.Soot)) { Text("Scan now", fontWeight = FontWeight.Bold) }
            }
            Row(Modifier.padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
                if (scan.running) CircularProgressIndicator(Modifier.size(18.dp).padding(end = 4.dp), color = Mid.Bone, strokeWidth = 2.dp)
                Text(
                    buildString {
                        append(scan.message.ifBlank { if (scan.lastScan > 0) "" else "Not scanned yet" })
                        if (!scan.running && scan.lastScan > 0) append(if (isNotEmpty()) " · " else "").append("Last scan ").append(DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(scan.lastScan)))
                    },
                    Modifier.padding(start = 6.dp), color = Mid.Mist, fontSize = 13.sp,
                )
            }
            Text("Online lookups", Modifier.padding(start = 16.dp, top = 28.dp, bottom = 4.dp), color = Mid.Bone, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            Text("Only the artist, album and song title are sent. Nothing else leaves your phone.", Modifier.padding(horizontal = 16.dp), color = Mid.Mist, fontSize = 13.sp)
            SettingSwitch("Find missing covers", "iTunes, then MusicBrainz / Cover Art Archive, for songs with no cover in the file", settings.onlineCovers) {
                library.setSettings(settings.copy(onlineCovers = it))
            }
            SettingSwitch("Find lyrics", "LRCLIB, for songs with no lyrics in the file. Synced lyrics scroll with the song.", settings.onlineLyrics) {
                library.setSettings(settings.copy(onlineLyrics = it))
            }
        }
    }
}

@Composable
internal fun SettingSwitch(title: String, detail: String, value: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().clickable { onChange(!value) }.padding(horizontal = 16.dp, vertical = 12.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
            Text(title, color = Mid.Bone, fontSize = 16.sp)
            Text(detail, color = Mid.Mist, fontSize = 13.sp)
        }
        Switch(value, onChange, colors = midnightSwitchColors())
    }
}


/**
 * Shown when Android no longer lets Midnight read a chosen folder (access revoked, folder moved or deleted).
 * Choosing the folder again restores the grant; Remove drops it from the list.
 */
@Composable
fun FolderAccessPrompt(modifier: Modifier = Modifier) {
    val library = LocalLibrary.current
    val lost by library.lostFolders.collectAsState()
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        uri?.let { library.addFolder(it) }
    }
    if (lost.isEmpty()) return
    Column(modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(Mid.Dusk).padding(16.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Outlined.FolderOff, null, tint = Mid.Bone, modifier = Modifier.size(24.dp))
            Text(
                if (lost.size == 1) "Midnight can't open \"${lost.first().name}\" any more" else "Midnight can't open ${lost.size} of your music folders any more",
                Modifier.padding(start = 12.dp), color = Mid.Bone, fontSize = 15.sp, fontWeight = FontWeight.Bold,
            )
        }
        Text(
            "Access was turned off, or the folder was moved. Choose it again to keep playing its songs.",
            Modifier.padding(top = 6.dp), color = Mid.Mist, fontSize = 13.sp,
        )
        Row(Modifier.padding(top = 12.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Button({ pick.launch(lost.first().uri.let { Uri.parse(it) }) }, colors = ButtonDefaults.buttonColors(containerColor = Mid.Bone, contentColor = Mid.Ink)) {
                Text("Choose folder again", fontWeight = FontWeight.Bold)
            }
            OutlinedButton({ lost.forEach { library.removeFolder(it) } }) { Text("Remove", color = Mid.Bone) }
        }
    }
}
