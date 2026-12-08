package app.midnight.player.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Favorite
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.midnight.player.data.Mix
import app.midnight.player.data.Playlist
import app.midnight.player.data.Track
import app.midnight.player.taste.Moods

/** What a list key ("mix:...", "playlist:...", "liked", "album:...", "artist:...") stands for. */
data class SongList(val key: String, val title: String, val subtitle: String, val ids: List<String>, val covers: List<String?>, val mood: String? = null)

fun resolveList(key: String, tracks: List<Track>, mixes: List<Mix>, playlists: List<Playlist>, liked: List<String>): SongList? {
    val byId = tracks.associateBy { it.id }
    fun covers(ids: List<String>) = ids.mapNotNull { byId[it]?.cover }.distinct().take(8).ifEmpty { listOf(null) }
    val k = key.substringBefore(':')
    val v = key.substringAfter(':', "")
    return when (k) {
        "mix" -> mixes.firstOrNull { it.id == v }?.let { SongList(key, it.name, it.subtitle, it.trackIds, covers(it.trackIds), it.mood) }
        "playlist" -> playlists.firstOrNull { it.id == v }?.let {
            SongList(key, it.name, "${it.trackIds.size} songs", it.trackIds, it.cover?.takeIf { c -> c.isNotEmpty() }?.let(::listOf) ?: covers(it.trackIds))
        }
        "liked" -> SongList(key, "Liked Songs", "${liked.size} songs", liked.filter { it in byId }, listOf(null))
        "album" -> {
            val album = v.substringBefore('|'); val artist = v.substringAfter('|', "")
            val ids = tracks.filter { it.album == album && (artist.isEmpty() || it.artistName == artist) }.map { it.id }
            if (ids.isEmpty()) null else SongList(key, album.ifBlank { "Unknown album" }, artist, ids, covers(ids))
        }
        "artist" -> {
            val ids = tracks.filter { it.artistName.equals(v, true) }.map { it.id }
            if (ids.isEmpty()) null else SongList(key, v, "Artist · ${ids.size} songs", ids, covers(ids))
        }
        "track" -> byId[v]?.let { SongList(key, it.title, it.displayArtist, listOf(it.id), listOf(it.cover)) }
        else -> null
    }
}

@Composable
fun rememberLibraryState(): LibrarySnapshot {
    val lib = LocalLibrary.current
    return LibrarySnapshot(
        lib.tracks.collectAsState().value, lib.mixes.collectAsState().value, lib.playlists.collectAsState().value,
        lib.liked.collectAsState().value, lib.recent.collectAsState().value,
    )
}

data class LibrarySnapshot(val tracks: List<Track>, val mixes: List<Mix>, val playlists: List<Playlist>, val liked: List<String>, val recent: List<String>) {
    fun resolve(key: String) = resolveList(key, tracks, mixes, playlists, liked)
}

internal fun homeShortcutKeys(recent: List<String>, mixes: List<Mix>, limit: Int = 8): List<String> =
    (listOf("liked") + recent.filter { !it.startsWith("track:") } + mixes.map { "mix:${it.id}" })
        .distinct()
        .take(limit)

@Composable
fun HomeScreen() {
    val s = rememberLibraryState()
    val nav = LocalNav.current
    val player = LocalPlayer.current
    val library = LocalLibrary.current
    val folders by library.folders.collectAsState()
    var filter by rememberSaveable { mutableStateOf("All") }

    LazyColumn(
        Modifier.fillMaxSize().background(Brush.verticalGradient(0f to Mid.Slate, 0.35f to Mid.Ink)),
        contentPadding = PaddingValues(bottom = BottomRoom),
    ) {
        item {
            Row(
                Modifier.statusBarsPadding().padding(top = 12.dp, bottom = 8.dp).fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Spacer(Modifier.width(16.dp))
                ProfileButton()
                LazyRow(
                    Modifier.weight(1f),
                    contentPadding = PaddingValues(start = 12.dp, end = 16.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    items(listOf("All", "Moods", "Mixes")) { chip ->
                        val selected = filter == chip
                        FilterChip(
                            selected = selected,
                            onClick = { filter = chip },
                            label = { Text(chip, fontSize = 13.sp, fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium) },
                            shape = CircleShape,
                            border = null,
                            colors = FilterChipDefaults.filterChipColors(
                                containerColor = Mid.Dusk,
                                labelColor = Mid.Bone,
                                selectedContainerColor = Mid.HarborLit,
                                selectedLabelColor = Mid.Ink,
                            ),
                        )
                    }
                }
            }
        }
        item { FolderAccessPrompt(Modifier.padding(horizontal = 16.dp, vertical = 8.dp)) }
        if (s.tracks.isEmpty()) {
            item { EmptyLibrary(noFolders = folders.isEmpty()) { nav.open(Route.Folders) } }
            return@LazyColumn
        }

        if (filter == "All") {
            val shortcuts = homeShortcutKeys(s.recent, s.mixes, limit = 8).mapNotNull { s.resolve(it) }
            if (shortcuts.isNotEmpty()) {
                item {
                    Column(Modifier.padding(horizontal = 16.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        shortcuts.chunked(2).forEach { row ->
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                row.forEach { l -> ShortcutTile(l, Modifier.weight(1f)) { nav.open(Route.Detail(l.key)) } }
                                if (row.size == 1) Spacer(Modifier.weight(1f))
                            }
                        }
                    }
                }
            }
        }

        val daily = s.mixes.filter { it.kind != "mood" }.mapNotNull { s.resolve("mix:${it.id}") }
        if ((filter == "All" || filter == "Mixes") && daily.isNotEmpty()) {
            item { SectionTitle("Made for you") }
            item { MixCardRow(daily, moodLabel = false) { nav.open(Route.Detail(it.key)) } }
        } else if (filter == "Mixes") {
            item {
                Text(
                    "Listen to a few more songs to build Daily Mixes and On Repeat.",
                    Modifier.padding(16.dp),
                    color = Mid.Mist,
                    fontSize = 14.sp,
                )
            }
        }

        val moods = s.mixes.filter { it.kind == "mood" }.mapNotNull { s.resolve("mix:${it.id}") }
        if ((filter == "All" || filter == "Moods") && moods.isNotEmpty()) {
            item { SectionTitle("Your moods") }
            item { MixCardRow(moods, moodLabel = true) { nav.open(Route.Detail(it.key)) } }
        }

        val recentItems = s.recent.mapNotNull { s.resolve(it) }
        if (filter == "All" && recentItems.isNotEmpty()) {
            item { SectionTitle("Recently played") }
            item {
                LazyRow(contentPadding = PaddingValues(horizontal = 16.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    items(recentItems, key = { it.key }) { l ->
                        Column(
                            Modifier.width(165.dp).clickable {
                                if (l.key.startsWith("track:")) player.play(l.ids, 0, l.key) else nav.open(Route.Detail(l.key))
                            },
                        ) {
                            when {
                                l.key == "liked" -> LikedCover(Modifier.size(165.dp), radius = 6.dp)
                                l.key.startsWith("mix:") -> FadedPairCover(
                                    l.covers.getOrNull(0),
                                    l.covers.getOrNull(1),
                                    l.title,
                                    Modifier.size(165.dp),
                                    6.dp,
                                    label = l.mood?.let { Moods.label(it) } ?: l.title,
                                    mood = l.mood,
                                )
                                l.key.startsWith("playlist:") -> QuadCover(l.covers, l.title, Modifier.size(165.dp), 6.dp)
                                l.key.startsWith("artist:") -> Cover(l.covers.firstOrNull(), l.title, Modifier.size(165.dp), 83.dp)
                                else -> Cover(l.covers.firstOrNull(), l.title, Modifier.size(165.dp), 6.dp)
                            }
                            if (l.key.startsWith("mix:")) {
                                Text(l.subtitle, Modifier.padding(top = 8.dp), color = Mid.Mist, fontSize = 12.sp, maxLines = 2, overflow = TextOverflow.Ellipsis, lineHeight = 16.sp)
                            } else {
                                Text(l.title, Modifier.padding(top = 8.dp), color = Mid.Bone, fontSize = 13.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                if (l.subtitle.isNotBlank()) {
                                    Text(l.subtitle, color = Mid.Mist, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun ShortcutTile(l: SongList, modifier: Modifier, onClick: () -> Unit) {
    Row(
        modifier.height(56.dp).clip(RoundedCornerShape(4.dp)).background(Mid.Dusk).clickable(onClick = onClick),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        when {
            l.key == "liked" -> LikedCover(Modifier.size(56.dp), radius = 0.dp)
            l.key.startsWith("album:") || l.key.startsWith("artist:") -> Cover(l.covers.firstOrNull(), l.title, Modifier.size(56.dp), 0.dp, maxPx = 160)
            else -> QuadCover(l.covers, l.title, Modifier.size(56.dp), 0.dp, l.mood, maxPx = 160)
        }
        Text(
            l.title,
            Modifier.weight(1f).padding(horizontal = 8.dp),
            color = Mid.Bone,
            fontSize = 13.sp,
            fontWeight = FontWeight.Bold,
            maxLines = 2,
            lineHeight = 16.sp,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

@Composable
private fun EmptyLibrary(noFolders: Boolean, onOpen: () -> Unit) {
    Column(Modifier.fillMaxWidth().padding(24.dp)) {
        Text(if (noFolders) "No music yet" else "No songs found", color = Mid.Bone, fontSize = 22.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(8.dp))
        Text(
            if (noFolders) "Pick the folders on your phone that hold your music. Midnight reads the songs' tags and covers from the files."
            else "The chosen folders have no FLAC, MP3 or M4A files. Add another folder or scan again.",
            color = Mid.Mist,
            fontSize = 14.sp,
        )
        Spacer(Modifier.height(16.dp))
        Button(onOpen, colors = ButtonDefaults.buttonColors(containerColor = Mid.Ember, contentColor = Mid.Soot)) {
            Text("Choose music folders", fontWeight = FontWeight.Bold)
        }
    }
}

@Composable
fun LikedCover(modifier: Modifier, radius: Dp = 6.dp) {
    Box(modifier.clip(RoundedCornerShape(radius)).background(Brush.linearGradient(listOf(Mid.PAIRS[1].first, Mid.PAIRS[0].first))), contentAlignment = Alignment.Center) {
        Icon(Icons.Rounded.Favorite, null, tint = Mid.Bone, modifier = Modifier.fillMaxSize(0.4f))
    }
}

@Composable
private fun MixCardRow(lists: List<SongList>, moodLabel: Boolean, onOpen: (SongList) -> Unit) {
    // Neighbouring tiles should not open with the same cover: each takes the first covers earlier tiles did not use
    val pairs = remember(lists) {
        val used = HashSet<String>()
        lists.associate { l ->
            val fresh = l.covers.filterNotNull().filter { it !in used }
            val pick = (fresh + l.covers.filterNotNull()).distinct().take(2)
            used += pick
            l.key to pick
        }
    }
    LazyRow(contentPadding = PaddingValues(horizontal = 16.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        items(lists, key = { it.key }) { l ->
            val pick = pairs[l.key].orEmpty()
            val artLabel = if (moodLabel) Moods.label(l.mood ?: "").ifEmpty { l.title } else l.title
            Column(Modifier.width(165.dp).clickable { onOpen(l) }) {
                FadedPairCover(pick.getOrNull(0), pick.getOrNull(1), l.title, Modifier.size(165.dp), 6.dp, label = artLabel, mood = l.mood)
                Text(l.subtitle, Modifier.padding(top = 8.dp), color = Mid.Mist, fontSize = 12.sp, maxLines = 2, overflow = TextOverflow.Ellipsis, lineHeight = 16.sp)
            }
        }
    }
}
