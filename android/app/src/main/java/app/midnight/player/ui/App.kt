package app.midnight.player.ui

import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.foundation.layout.offset
import kotlinx.coroutines.launch
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.foundation.gestures.draggable
import androidx.compose.material3.rememberSwipeToDismissBoxState
import androidx.compose.material3.SwipeToDismissBoxValue
import androidx.compose.material3.SwipeToDismissBox
import androidx.compose.material.icons.automirrored.outlined.*
import androidx.compose.material.icons.outlined.*
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.PlaylistAdd
import androidx.compose.material.icons.automirrored.rounded.PlaylistPlay
import androidx.compose.material.icons.automirrored.rounded.QueueMusic
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Home
import androidx.compose.material.icons.outlined.LibraryMusic
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.AddCircleOutline
import androidx.compose.material.icons.rounded.Album
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Home
import androidx.compose.material.icons.rounded.LibraryMusic
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.MusicNote
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.Person
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.midnight.player.data.Library
import app.midnight.player.data.Track
import app.midnight.player.playback.PlayerConnection

val LocalLibrary = staticCompositionLocalOf<Library> { error("no library") }
val LocalPlayer = staticCompositionLocalOf<PlayerConnection> { error("no player") }
val LocalNav = staticCompositionLocalOf<Nav> { error("no nav") }

enum class Tab(val label: String, val icon: ImageVector, val activeIcon: ImageVector) {
    Home("Home", Icons.Outlined.Home, Icons.Rounded.Home),
    Search("Search", Icons.Outlined.Search, Icons.Rounded.Search),
    Library("Your Library", Icons.Outlined.LibraryMusic, Icons.Rounded.LibraryMusic),
}

sealed interface Route {
    val isSettings: Boolean get() = this == Settings || this == Folders || this == Playback || this == Equalizer
    data object Root : Route
    data object Settings : Route
    data object Folders : Route
    data object Playback : Route
    data object Equalizer : Route
    /** A song list: "mix:<id>", "playlist:<id>", "liked", "album:<album>|<artist>", "artist:<name>". */
    data class Detail(val key: String) : Route
    data class EditPlaylist(val id: String) : Route
}

/** One back stack per tab, like Spotify: switching tabs keeps where you were. */
class Nav {
    var tab by mutableStateOf(Tab.Home)
    private val stacks = Tab.entries.associateWith { mutableStateListOf<Route>(Route.Root) }
    var nowPlayingOpen by mutableStateOf(false)
    var createOpen by mutableStateOf(false)
    val current: Route get() = stacks.getValue(tab).last()
    fun open(r: Route) { stacks.getValue(tab).add(r) }
    fun select(t: Tab) {
        if (t == tab) stacks.getValue(t).let { while (it.size > 1) it.removeAt(it.size - 1) }
        // Settings isn't a place in a tab: leaving it for another tab closes it, so coming back shows the tab itself
        else stacks.getValue(tab).removeAll { it.isSettings }
        tab = t
    }
    fun canGoBack() = nowPlayingOpen || createOpen || stacks.getValue(tab).size > 1 || tab != Tab.Home
    fun back() {
        when {
            createOpen -> createOpen = false
            nowPlayingOpen -> nowPlayingOpen = false
            stacks.getValue(tab).size > 1 -> stacks.getValue(tab).removeAt(stacks.getValue(tab).size - 1)
            else -> tab = Tab.Home
        }
    }
}

/** Room every scrolling page leaves at the bottom for the mini player and the tab bar laid over it. */
val BottomRoom = 200.dp

@Composable
fun App(library: Library, player: PlayerConnection) {
    val nav = remember { Nav() }
    CompositionLocalProvider(LocalLibrary provides library, LocalPlayer provides player, LocalNav provides nav) {
        BackHandler(enabled = nav.canGoBack()) { nav.back() }
        Box(Modifier.fillMaxSize().background(Mid.Ink)) {
            when (val r = nav.current) {
                Route.Root -> when (nav.tab) {
                    Tab.Home -> HomeScreen()
                    Tab.Search -> SearchScreen()
                    Tab.Library -> LibraryScreen()
                }
                Route.Settings -> SettingsScreen()
                Route.Folders -> FoldersScreen()
                Route.Playback -> PlaybackSettingsScreen()
                Route.Equalizer -> EqualizerScreen()
                is Route.Detail -> DetailScreen(r.key)
                is Route.EditPlaylist -> EditPlaylistScreen(r.id)
            }
            Column(Modifier.align(Alignment.BottomCenter).fillMaxWidth()) {
                Column(
                    Modifier
                        .fillMaxWidth()
                        .background(
                            Brush.verticalGradient(
                                0f to Color.Transparent,
                                0.55f to Mid.Ink.copy(alpha = 0.88f),
                                1f to Mid.Ink,
                            ),
                        ),
                ) {
                    Spacer(Modifier.height(24.dp))
                    MiniPlayer(Modifier)
                }
                BottomBar(nav)
            }
            AnimatedVisibility(nav.nowPlayingOpen, enter = slideInVertically { it }, exit = slideOutVertically { it }) {
                NowPlayingScreen(onClose = { nav.nowPlayingOpen = false })
            }
            if (nav.createOpen) CreateSheet(nav)
        }
    }
}

@Composable
private fun BottomBar(nav: Nav) {
    Row(
        Modifier.fillMaxWidth().background(Mid.Ink).navigationBarsPadding().height(64.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        for (t in Tab.entries) {
            val active = nav.tab == t && !nav.createOpen
            TabButton(t.label, if (active) t.activeIcon else t.icon, active, Modifier.weight(1f)) { nav.select(t) }
        }
        TabButton("Create", if (nav.createOpen) Icons.Rounded.Add else Icons.Outlined.Add, nav.createOpen, Modifier.weight(1f)) {
            nav.createOpen = true
        }
    }
}

@Composable
private fun TabButton(label: String, icon: ImageVector, active: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Column(
        modifier.fillMaxHeight().clickable(onClick = onClick).padding(top = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Icon(icon, null, tint = if (active) Mid.Bone else Mid.Mist, modifier = Modifier.size(24.dp))
        Spacer(Modifier.height(4.dp))
        Text(
            label,
            fontSize = 11.sp,
            color = if (active) Mid.Bone else Mid.Mist,
            fontWeight = if (active) FontWeight.Bold else FontWeight.Normal,
            maxLines = 1,
        )
    }
}

/** Spotify's Create sheet; here it makes a playlist and opens it. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun CreateSheet(nav: Nav) {
    val library = LocalLibrary.current
    ModalBottomSheet(onDismissRequest = { nav.createOpen = false }, containerColor = Mid.Dusk) {
        Row(
            Modifier.fillMaxWidth().clickable {
                val p = library.createPlaylist("")
                nav.createOpen = false
                nav.select(Tab.Library)
                nav.open(Route.Detail("playlist:${p.id}"))
            }.padding(horizontal = 20.dp, vertical = 14.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(52.dp).clip(CircleShape).background(Mid.Moonlit), contentAlignment = Alignment.Center) {
                Icon(Icons.Rounded.MusicNote, null, tint = Mid.Bone, modifier = Modifier.size(28.dp))
            }
            Column(Modifier.padding(start = 16.dp)) {
                Text("Playlist", color = Mid.Bone, fontSize = 17.sp, fontWeight = FontWeight.Bold)
                Text("Build a playlist with songs from your folders", color = Mid.Mist, fontSize = 13.sp)
            }
        }
        Spacer(Modifier.navigationBarsPadding().height(24.dp))
    }
}

@Composable
private fun MiniPlayer(modifier: Modifier) {
    val player = LocalPlayer.current
    val library = LocalLibrary.current
    val nav = LocalNav.current
    val state by player.state.collectAsState()
    val snap = rememberLibraryState()
    val track = state.currentId?.let { id -> snap.tracks.firstOrNull { it.id == id } } ?: return
    val tint by produceState<Color?>(null, track.cover) { value = track.cover?.let { CoverCache.tint(it) } }
    val base = tint?.let { darken(it, 0.55f) } ?: Mid.Moonlit
    val audioOutput = rememberAudioOutputDevice()
    Column(
        modifier.padding(horizontal = 8.dp, vertical = 4.dp).fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(base)
            .clickable { nav.nowPlayingOpen = true },
    ) {
        Row(Modifier.padding(start = 8.dp, end = 4.dp, top = 7.dp, bottom = 7.dp), verticalAlignment = Alignment.CenterVertically) {
            Cover(track.cover, track.album.ifBlank { track.title }, Modifier.size(40.dp), 4.dp, maxPx = 128)
            Column(Modifier.weight(1f).padding(start = 10.dp, end = 6.dp)) {
                Text(
                    buildAnnotatedString {
                        withStyle(SpanStyle(color = Mid.Bone, fontWeight = FontWeight.Bold)) { append(track.title) }
                        withStyle(SpanStyle(color = Mid.Bone.copy(alpha = 0.75f))) { append(" • " + track.displayArtist) }
                    },
                    fontSize = 13.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(audioOutput.label, color = Mid.HarborLit, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Icon(
                outputIcon(audioOutput.kind),
                null,
                tint = Mid.HarborLit,
                modifier = Modifier.padding(horizontal = 4.dp).size(20.dp),
            )
            IconButton({ library.toggleLike(track.id) }, Modifier.size(40.dp)) {
                val on = track.id in snap.liked
                Icon(
                    if (on) Icons.Rounded.CheckCircle else Icons.Rounded.AddCircleOutline,
                    if (on) "Remove from Liked Songs" else "Add to Liked Songs",
                    tint = if (on) Mid.HarborLit else Mid.Bone,
                    modifier = Modifier.size(24.dp),
                )
            }
            IconButton({ player.toggle() }, Modifier.size(40.dp)) {
                Icon(
                    if (state.isPlaying) Icons.Rounded.Pause else Icons.Rounded.PlayArrow,
                    if (state.isPlaying) "Pause" else "Play",
                    tint = Mid.Bone,
                    modifier = Modifier.size(28.dp),
                )
            }
        }
        val frac = if (state.durationMs > 0) (state.positionMs.toFloat() / state.durationMs).coerceIn(0f, 1f) else 0f
        Box(Modifier.padding(horizontal = 8.dp).fillMaxWidth().height(2.dp).background(Mid.Bone.copy(alpha = 0.2f))) {
            Box(Modifier.fillMaxWidth(frac).height(2.dp).background(Mid.Bone))
        }
    }
}

/** The round button left of each page title (Spotify's profile button); opens Settings. */
@Composable
fun ProfileButton() {
    val nav = LocalNav.current
    Box(
        Modifier.size(40.dp).clip(CircleShape).background(Mid.Moonlit).clickable { nav.open(Route.Settings) }
            .semantics { contentDescription = "Settings" },
        contentAlignment = Alignment.Center,
    ) {
        Icon(androidx.compose.ui.res.painterResource(app.midnight.player.R.drawable.ic_moon_stars), null, tint = Color.Unspecified, modifier = Modifier.size(40.dp))
    }
}

/** Spotify page header: profile button, big bold title, actions on the right. */
@Composable
fun PageHeader(title: String, actions: @Composable () -> Unit = {}) {
    Row(Modifier.statusBarsPadding().padding(start = 16.dp, end = 4.dp, top = 12.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        ProfileButton()
        Text(title, Modifier.weight(1f).padding(start = 14.dp), color = Mid.Bone, fontSize = 26.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
        actions()
    }
}

fun darken(c: Color, f: Float) = Color(c.red * f, c.green * f, c.blue * f, 1f)

@Composable
fun SectionTitle(text: String, modifier: Modifier = Modifier) {
    Text(text, modifier.padding(start = 16.dp, end = 16.dp, top = 24.dp, bottom = 12.dp), color = Mid.Bone, fontSize = 22.sp, fontWeight = FontWeight.Bold)
}

/** A song row: cover, title, artist, and a menu to like, queue, add to playlist, or jump to album/artist. */
@Composable
fun TrackRow(track: Track, playing: Boolean, onClick: () -> Unit, extraMenu: (@Composable (close: () -> Unit) -> Unit)? = null) {
    val library = LocalLibrary.current
    val player = LocalPlayer.current
    val nav = LocalNav.current
    val liked by library.liked.collectAsState()
    val playlists by library.playlists.collectAsState()
    var menu by remember { mutableStateOf(false) }
    var playlistMenu by remember { mutableStateOf(false) }
    val isLiked = track.id in liked
    val context = androidx.compose.ui.platform.LocalContext.current
    // Swipe right to add to the queue, as in Spotify. A plain horizontal drag: the song is added only when let go
    // past the line, and the row always springs back (the dismiss box could stay stuck open)
    val dx = remember { androidx.compose.runtime.mutableFloatStateOf(0f) }
    val swipeScope = rememberCoroutineScope()
    val lineX = with(androidx.compose.ui.platform.LocalDensity.current) { 96.dp.toPx() }
    Box(Modifier.fillMaxWidth()) {
    if (dx.value > 0f) {
        Box(Modifier.matchParentSize().background(if (dx.value >= lineX) Mid.Harbor else Mid.Dusk), contentAlignment = Alignment.CenterStart) {
            Icon(Icons.AutoMirrored.Outlined.QueueMusic, "Add to queue", tint = Mid.Bone, modifier = Modifier.padding(start = 20.dp))
        }
    }
    Row(
        Modifier.fillMaxWidth()
            .offset { androidx.compose.ui.unit.IntOffset(dx.value.toInt(), 0) }
            .draggable(
                orientation = androidx.compose.foundation.gestures.Orientation.Horizontal,
                state = androidx.compose.foundation.gestures.rememberDraggableState { d ->
                    dx.value = (dx.value + d).coerceIn(0f, lineX * 1.6f)
                },
                onDragStopped = {
                    if (dx.value >= lineX) {
                        player.addToQueue(track.id)
                        android.widget.Toast.makeText(context, "Added to queue", android.widget.Toast.LENGTH_SHORT).show()
                    }
                    androidx.compose.animation.core.animate(dx.value, 0f, animationSpec = androidx.compose.animation.core.spring(dampingRatio = androidx.compose.animation.core.Spring.DampingRatioMediumBouncy, stiffness = androidx.compose.animation.core.Spring.StiffnessMediumLow)) { v, _ -> dx.value = v }
                },
            )
            .background(Mid.Ink).clickable(onClick = onClick).padding(horizontal = 16.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Cover(track.cover, track.album.ifBlank { track.title }, Modifier.size(48.dp), 4.dp, maxPx = 128)
        Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
            Text(track.title, color = if (playing) Mid.HarborLit else Mid.Bone, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Row(verticalAlignment = Alignment.CenterVertically) {
                if (isLiked) Icon(Icons.Rounded.CheckCircle, "Liked", tint = Mid.HarborLit, modifier = Modifier.padding(end = 4.dp).size(13.dp))
                Text(track.displayArtist, color = Mid.Mist, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
        Box {
            IconButton({ playlistMenu = false; menu = true }) { Icon(Icons.Rounded.MoreVert, "More for ${track.title}", tint = Mid.Mist) }
            DropdownMenu(menu, { menu = false; playlistMenu = false }) {
                if (!playlistMenu) {
                    DropdownMenuItem(
                        { Text(if (isLiked) "Remove from Liked Songs" else "Add to Liked Songs") },
                        { library.toggleLike(track.id); menu = false },
                        leadingIcon = {
                            Icon(
                                if (isLiked) Icons.Rounded.CheckCircle else Icons.Rounded.AddCircleOutline,
                                null,
                                tint = if (isLiked) Mid.HarborLit else Mid.Bone,
                            )
                        },
                    )
                    DropdownMenuItem(
                        { Text("Play next") },
                        { player.playNext(track.id); menu = false },
                        leadingIcon = { Icon(Icons.AutoMirrored.Outlined.PlaylistPlay, null) },
                    )
                    DropdownMenuItem(
                        { Text("Add to queue") },
                        { player.addToQueue(track.id); menu = false },
                        leadingIcon = { Icon(Icons.AutoMirrored.Outlined.QueueMusic, null) },
                    )
                    DropdownMenuItem(
                        { Text("Add to playlist") },
                        { playlistMenu = true },
                        leadingIcon = { Icon(Icons.AutoMirrored.Outlined.PlaylistAdd, null) },
                    )
                    DropdownMenuItem(
                        { Text("Go to album") },
                        {
                            menu = false
                            val albumKey = "album:${track.album}|${track.artistName}"
                            if (nav.current != Route.Detail(albumKey)) nav.open(Route.Detail(albumKey))
                        },
                        leadingIcon = { Icon(Icons.Outlined.Album, null) },
                    )
                    if (track.artistName.isNotBlank()) {
                        DropdownMenuItem(
                            { Text("Go to artist") },
                            {
                                menu = false
                                val artistKey = "artist:${track.artistName}"
                                if (nav.current != Route.Detail(artistKey)) nav.open(Route.Detail(artistKey))
                            },
                            leadingIcon = { Icon(Icons.Outlined.Person, null) },
                        )
                    }
                    extraMenu?.invoke { menu = false }
                } else {
                    DropdownMenuItem(
                        { Text("Back") },
                        { playlistMenu = false },
                        leadingIcon = { Icon(Icons.AutoMirrored.Outlined.ArrowBack, null) },
                    )
                    DropdownMenuItem(
                        { Text("New playlist") },
                        { library.createPlaylist("", track.id); playlistMenu = false; menu = false },
                        leadingIcon = { Icon(Icons.Outlined.Add, null) },
                    )
                    for (p in playlists) {
                        DropdownMenuItem(
                            { Text(p.name) },
                            { library.addToPlaylist(p.id, track.id); playlistMenu = false; menu = false },
                        )
                    }
                }
            }
        }
    }
    }
}
