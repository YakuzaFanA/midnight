package app.midnight.player.ui

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.togetherWith
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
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
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.scrollBy
import kotlinx.coroutines.launch
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.ui.zIndex
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.material.icons.rounded.DragHandle
import androidx.compose.material.icons.outlined.RemoveCircleOutline
import androidx.compose.material3.rememberSwipeToDismissBoxState
import androidx.compose.material3.SwipeToDismissBoxValue
import androidx.compose.material3.SwipeToDismissBox
import androidx.compose.material.icons.automirrored.outlined.*
import androidx.compose.material.icons.outlined.*
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.PlaylistAdd
import androidx.compose.material.icons.automirrored.rounded.QueueMusic
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.AddCircleOutline
import androidx.compose.material.icons.rounded.Album
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.Person
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Repeat
import androidx.compose.material.icons.rounded.RepeatOne
import androidx.compose.material.icons.rounded.Shuffle
import androidx.compose.material.icons.rounded.SkipNext
import androidx.compose.material.icons.rounded.SkipPrevious
import androidx.compose.material.icons.rounded.Timer
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.layout.positionInParent
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.media3.common.Player
import app.midnight.player.data.Track
import app.midnight.player.playback.PlayerConnection
import app.midnight.player.taste.Lyrics
import kotlin.math.ceil

private fun time(ms: Long): String {
    val s = (ms / 1000).coerceAtLeast(0)
    return "%d:%02d".format(s / 60, s % 60)
}

internal fun playingFromHeader(key: String?, resolvedTitle: String?): Pair<String, String> {
    val kind = when (key?.substringBefore(':')) {
        "mix" -> "Mix"
        "playlist", "liked" -> "Playlist"
        "album" -> "Album"
        "artist" -> "Artist"
        else -> null
    }
    return if (kind != null && !resolvedTitle.isNullOrBlank()) {
        "Playing from $kind" to resolvedTitle
    } else {
        "Playing from" to "Your library"
    }
}

internal fun sleepTimerSummary(sleepAt: Long, nowMs: Long = System.currentTimeMillis()): String? = when {
    sleepAt == 0L -> null
    sleepAt == -1L -> "End of track"
    else -> {
        val remMs = (sleepAt - nowMs).coerceAtLeast(0L)
        if (remMs < 60_000L) "< 1 min left" else "${ceil(remMs / 60_000.0).toInt()} min left"
    }
}

@Composable
fun NowPlayingScreen(onClose: () -> Unit) {
    val player = LocalPlayer.current
    val library = LocalLibrary.current
    val nav = LocalNav.current
    val state by player.state.collectAsState()
    val sleepAt by library.sleepAt.collectAsState()
    val snap = rememberLibraryState()
    val tracks = snap.tracks
    val liked = snap.liked
    val track = state.currentId?.let { id -> tracks.firstOrNull { it.id == id } }
    if (track == null) {
        LaunchedEffect(Unit) { onClose() }
        return
    }
    val tintRaw by produceState<Color?>(null, track.cover) { value = track.cover?.let { CoverCache.tint(it) } }
    val topTint by animateColorAsState(
        tintRaw?.let { darken(it, 0.55f) } ?: darken(Mid.pairFor(track.album.ifBlank { track.title }).second, 0.9f),
        tween(400),
        label = "tint",
    )
    val cardTint = tintRaw?.let { darken(it, 0.7f) } ?: Mid.pairFor(track.album.ifBlank { track.title }).second
    val lyrics by produceState<Lyrics?>(null, track.id, track.lyrics) { value = library.lyricsFor(track.id) }
    val lyricOffsets by library.lyricOffsets.collectAsState()
    // Where the song is for the lyrics: the position runs on smoothly between player updates (4 a second), with a
    // small lead so a line is fully lit as it is sung (the highlight fades in over 300 ms), plus this song's nudge
    val lyricPos = rememberLivePosition(state.positionMs, state.isPlaying) + LYRIC_LEAD_MS + (lyricOffsets[track.id] ?: 0L)
    val audioOutput = rememberAudioOutputDevice()
    var menu by remember { mutableStateOf(false) }
    var playlistMenu by remember { mutableStateOf(false) }
    var queueOpen by remember { mutableStateOf(false) }
    var sleepOpen by remember { mutableStateOf(false) }

    Box(
        Modifier
            .fillMaxSize()
            .background(Brush.verticalGradient(0f to topTint, 0.72f to Mid.Slate, 1f to Mid.Slate))
            .clickable(enabled = false) {},
    ) {
        Column(
            Modifier.fillMaxSize().verticalScroll(rememberScrollState()).statusBarsPadding().navigationBarsPadding(),
        ) {
            Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                IconButton(onClose) {
                    Icon(Icons.Rounded.KeyboardArrowDown, "Close Now Playing", tint = Mid.Bone, modifier = Modifier.size(30.dp))
                }
                val recentKey = snap.recent.firstOrNull()
                val (fromLabel, fromTitle) = playingFromHeader(recentKey, recentKey?.let { snap.resolve(it)?.title })
                Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(fromLabel, color = Mid.Bone.copy(alpha = 0.8f), fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(fromTitle, color = Mid.Bone, fontSize = 14.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Box {
                    IconButton({ playlistMenu = false; menu = true }) { Icon(Icons.Rounded.MoreVert, "More options", tint = Mid.Bone) }
                    DropdownMenu(menu, { menu = false; playlistMenu = false }) {
                        if (!playlistMenu) {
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
                                    onClose()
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
                                        onClose()
                                    },
                                    leadingIcon = { Icon(Icons.Outlined.Person, null) },
                                )
                            }
                            val repeatLabel = when (state.repeatMode) {
                                Player.REPEAT_MODE_ALL -> "Repeat: All"
                                Player.REPEAT_MODE_ONE -> "Repeat: One"
                                else -> "Repeat: Off"
                            }
                            DropdownMenuItem(
                                { Text(repeatLabel) },
                                { player.cycleRepeat() },
                                leadingIcon = {
                                    Icon(
                                        if (state.repeatMode == Player.REPEAT_MODE_ONE) Icons.Rounded.RepeatOne else Icons.Rounded.Repeat,
                                        null,
                                        tint = if (state.repeatMode != Player.REPEAT_MODE_OFF) Mid.HarborLit else Mid.Bone,
                                    )
                                },
                            )
                            DropdownMenuItem(
                                { Text(sleepTimerSummary(sleepAt)?.let { "Sleep timer ($it)" } ?: "Sleep timer") },
                                {
                                    menu = false
                                    sleepOpen = true
                                },
                                leadingIcon = { Icon(Icons.Outlined.Timer, null, tint = if (sleepAt != 0L) Mid.HarborLit else Mid.Bone) },
                            )
                        } else {
                            DropdownMenuItem(
                                { Text("Back") },
                                { playlistMenu = false },
                                leadingIcon = { Icon(Icons.AutoMirrored.Outlined.ArrowBack, null) },
                            )
                            DropdownMenuItem(
                                { Text("New playlist") },
                                {
                                    library.createPlaylist("", track.id)
                                    playlistMenu = false
                                    menu = false
                                },
                                leadingIcon = { Icon(Icons.Outlined.Add, null) },
                            )
                            for (p in snap.playlists) {
                                DropdownMenuItem(
                                    { Text(p.name) },
                                    {
                                        library.addToPlaylist(p.id, track.id)
                                        playlistMenu = false
                                        menu = false
                                    },
                                )
                            }
                        }
                    }
                }
            }

            Spacer(Modifier.height(52.dp))
            Cover(
                track.cover,
                track.album.ifBlank { track.title },
                Modifier
                    .padding(horizontal = 24.dp)
                    .fillMaxWidth()
                    .aspectRatio(1f)
                    .shadow(20.dp, RoundedCornerShape(8.dp), ambientColor = Mid.Shadow, spotColor = Mid.Shadow),
                8.dp,
                maxPx = 900,
            )
            Spacer(Modifier.height(24.dp))

            lyrics?.takeIf { it.synced }?.let { l ->
                val i = l.indexAt(lyricPos)
                val now = l.lines.getOrNull(i)?.text?.takeIf { it.isNotBlank() }
                val next = l.lines.getOrNull(i + 1)?.text?.takeIf { it.isNotBlank() }
                androidx.compose.animation.AnimatedContent(
                    targetState = now to next,
                    transitionSpec = {
                        (androidx.compose.animation.slideInVertically(tween(280)) { it / 2 } + androidx.compose.animation.fadeIn(tween(280))) togetherWith
                            (androidx.compose.animation.slideOutVertically(tween(280)) { -it / 2 } + androidx.compose.animation.fadeOut(tween(200)))
                    },
                    modifier = Modifier.padding(start = 24.dp, end = 24.dp, bottom = 16.dp).height(52.dp),
                    label = "lyric preview",
                ) { (sung, upcoming) ->
                    Column(Modifier.fillMaxWidth()) {
                        Text(sung ?: "♪", color = Mid.Bone, fontSize = 17.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        if (upcoming != null) Text(upcoming, color = Mid.Bone.copy(alpha = 0.6f), fontSize = 15.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                }
            }

            Row(Modifier.padding(horizontal = 24.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(track.title, color = Mid.Bone, fontSize = 22.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(track.displayArtist, color = Mid.Bone.copy(alpha = 0.7f), fontSize = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                IconButton({ library.toggleLike(track.id) }) {
                    val on = track.id in liked
                    Icon(
                        if (on) Icons.Rounded.CheckCircle else Icons.Rounded.AddCircleOutline,
                        if (on) "Remove from Liked Songs" else "Add to Liked Songs",
                        tint = if (on) Mid.HarborLit else Mid.Bone,
                        modifier = Modifier.size(32.dp),
                    )
                }
            }

            var dragging by remember { mutableStateOf(false) }
            var dragValue by remember { mutableFloatStateOf(0f) }
            val dur = state.durationMs.coerceAtLeast(1)
            val shown = if (dragging) dragValue else (state.positionMs.toFloat() / dur).coerceIn(0f, 1f)
            var barWidth by remember { mutableFloatStateOf(1f) }
            Box(
                Modifier
                    .padding(horizontal = 24.dp)
                    .padding(top = 14.dp)
                    .fillMaxWidth()
                    .height(28.dp)
                    .onSizeChanged { barWidth = it.width.toFloat().coerceAtLeast(1f) }
                    .pointerInput(dur) {
                        detectTapGestures { o -> player.seekTo(((o.x / barWidth).coerceIn(0f, 1f) * dur).toLong()) }
                    }
                    .pointerInput(dur) {
                        detectHorizontalDragGestures(
                            onDragStart = { o -> dragging = true; dragValue = (o.x / barWidth).coerceIn(0f, 1f) },
                            onDragEnd = { player.seekTo((dragValue * dur).toLong()); dragging = false },
                            onDragCancel = { dragging = false },
                        ) { change, _ -> dragValue = (change.position.x / barWidth).coerceIn(0f, 1f) }
                    }
                    .semantics {
                        contentDescription = "Seek"
                        progressBarRangeInfo = ProgressBarRangeInfo(shown, 0f..1f)
                        setProgress { v -> player.seekTo((v.coerceIn(0f, 1f) * dur).toLong()); true }
                    },
                contentAlignment = Alignment.CenterStart,
            ) {
                Box(Modifier.fillMaxWidth().height(4.dp).clip(RoundedCornerShape(2.dp)).background(Mid.Bone.copy(alpha = 0.25f))) {
                    Box(Modifier.fillMaxWidth(shown).height(4.dp).background(Mid.Bone))
                }
                val thumb = if (dragging) 16.dp else 12.dp
                Box(
                    Modifier
                        .offset { IntOffset((shown * barWidth - thumb.toPx() / 2).toInt(), 0) }
                        .size(thumb)
                        .clip(CircleShape)
                        .background(Mid.Bone),
                )
            }
            Row(Modifier.padding(horizontal = 24.dp).fillMaxWidth()) {
                Text(time((shown * dur).toLong()), color = Mid.Bone.copy(alpha = 0.7f), fontSize = 12.sp)
                Spacer(Modifier.weight(1f))
                Text(time(state.durationMs), color = Mid.Bone.copy(alpha = 0.7f), fontSize = 12.sp)
            }

            Row(
                Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 10.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(contentAlignment = Alignment.Center) {
                    IconButton({ player.cycleShuffle() }) {
                        Icon(
                            Icons.Rounded.Shuffle,
                            when (state.shuffleMode) {
                                app.midnight.player.playback.SHUFFLE_SMART -> "Smart Shuffle on"
                                app.midnight.player.playback.SHUFFLE_ON -> "Shuffle on"
                                else -> "Shuffle off"
                            },
                            tint = if (state.shuffle) Mid.HarborLit else Mid.Bone,
                        )
                    }
                    // Smart Shuffle: a small plus on the icon (songs get added), as Spotify marks it
                    if (state.shuffleMode == app.midnight.player.playback.SHUFFLE_SMART) {
                        Icon(
                            Icons.Rounded.Add, null, tint = Mid.HarborLit,
                            modifier = Modifier.align(Alignment.TopEnd).padding(top = 6.dp, end = 4.dp).size(12.dp),
                        )
                    }
                    if (state.shuffle) {
                        Box(Modifier.align(Alignment.BottomCenter).padding(bottom = 4.dp).size(4.dp).clip(CircleShape).background(Mid.HarborLit))
                    }
                }
                IconButton({ player.previous() }, Modifier.size(52.dp)) {
                    Icon(Icons.Rounded.SkipPrevious, "Previous", tint = Mid.Bone, modifier = Modifier.size(36.dp))
                }
                Box(
                    Modifier
                        .size(64.dp)
                        .clip(CircleShape)
                        .background(Mid.Bone)
                        .clickable { player.toggle() },
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        if (state.isPlaying) Icons.Rounded.Pause else Icons.Rounded.PlayArrow,
                        if (state.isPlaying) "Pause" else "Play",
                        tint = Mid.Ink,
                        modifier = Modifier.size(36.dp),
                    )
                }
                IconButton({ player.next() }, Modifier.size(52.dp)) {
                    Icon(Icons.Rounded.SkipNext, "Next", tint = Mid.Bone, modifier = Modifier.size(36.dp))
                }
                Box(contentAlignment = Alignment.Center) {
                    IconButton({ sleepOpen = true }) {
                        Icon(
                            Icons.Rounded.Timer,
                            "Sleep timer",
                            tint = if (sleepAt != 0L) Mid.HarborLit else Mid.Bone,
                        )
                    }
                    if (sleepAt != 0L) {
                        Box(Modifier.align(Alignment.BottomCenter).padding(bottom = 4.dp).size(4.dp).clip(CircleShape).background(Mid.HarborLit))
                    }
                }
            }

            Row(
                Modifier.fillMaxWidth().padding(start = 24.dp, end = 12.dp, top = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Row(Modifier.weight(1f), verticalAlignment = Alignment.CenterVertically) {
                    Icon(outputIcon(audioOutput.kind), null, tint = Mid.HarborLit, modifier = Modifier.size(18.dp))
                    Text(
                        audioOutput.label,
                        Modifier.padding(start = 8.dp),
                        color = Mid.HarborLit,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.Medium,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                IconButton({ queueOpen = true }) {
                    Icon(Icons.AutoMirrored.Rounded.QueueMusic, "Queue", tint = Mid.Bone)
                }
            }

            LyricsCard(
                lyrics, lyricPos, cardTint, Modifier.padding(16.dp),
                offsetMs = lyricOffsets[track.id] ?: 0L,
                onNudge = { library.nudgeLyrics(track.id, it) },
                onResetOffset = { library.resetLyricsOffset(track.id) },
            ) { player.seekTo((it - LYRIC_LEAD_MS - (lyricOffsets[track.id] ?: 0L)).coerceAtLeast(0L)) }
            Spacer(Modifier.height(24.dp))
        }

        if (queueOpen) {
            QueueSheet(
                current = track,
                player = player,
                tracks = tracks,
                onDismiss = { queueOpen = false },
            )
        }
        if (sleepOpen) {
            SleepTimerSheet(
                sleepAt = sleepAt,
                onMinutes = { library.setSleepTimer(it); sleepOpen = false },
                onEndOfTrack = { library.setSleepEndOfTrack(); sleepOpen = false },
                onCancel = { library.cancelSleepTimer(); sleepOpen = false },
                onDismiss = { sleepOpen = false },
            )
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun SleepTimerSheet(
    sleepAt: Long,
    onMinutes: (Int) -> Unit,
    onEndOfTrack: () -> Unit,
    onCancel: () -> Unit,
    onDismiss: () -> Unit,
) {
    val summary = sleepTimerSummary(sleepAt)
    val presets = listOf(
        "5 minutes" to 5,
        "10 minutes" to 10,
        "15 minutes" to 15,
        "30 minutes" to 30,
        "45 minutes" to 45,
        "1 hour" to 60,
    )
    ModalBottomSheet(onDismissRequest = onDismiss, containerColor = Mid.Dusk) {
        Column(Modifier.fillMaxWidth().navigationBarsPadding().padding(bottom = 16.dp)) {
            Row(Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                Text("Sleep timer", color = Mid.Bone, fontSize = 18.sp, fontWeight = FontWeight.Bold, modifier = Modifier.weight(1f))
                if (summary != null) Text(summary, color = Mid.HarborLit, fontSize = 13.sp, fontWeight = FontWeight.Medium)
            }
            for ((label, mins) in presets) {
                Text(
                    label,
                    Modifier.fillMaxWidth().clickable { onMinutes(mins) }.padding(horizontal = 20.dp, vertical = 14.dp),
                    color = Mid.Bone,
                    fontSize = 16.sp,
                )
            }
            Text(
                "End of track",
                Modifier.fillMaxWidth().clickable { onEndOfTrack() }.padding(horizontal = 20.dp, vertical = 14.dp),
                color = if (sleepAt == -1L) Mid.HarborLit else Mid.Bone,
                fontSize = 16.sp,
            )
            if (sleepAt != 0L) {
                Text(
                    "Turn off timer",
                    Modifier.fillMaxWidth().clickable { onCancel() }.padding(horizontal = 20.dp, vertical = 14.dp),
                    color = Mid.Ember,
                    fontSize = 16.sp,
                    fontWeight = FontWeight.Medium,
                )
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun QueueSheet(
    current: Track,
    player: PlayerConnection,
    tracks: List<Track>,
    onDismiss: () -> Unit,
) {
    val byId = remember(tracks) { tracks.associateBy { it.id } }
    val playerState by player.state.collectAsState()
    // Rows of the queue with stable keys (a song can be in the queue twice)
    fun load(): List<Pair<String, String>> {
        val seen = HashMap<String, Int>()
        return player.queue().map { id -> val n = (seen[id] ?: 0) + 1; seen[id] = n; "$id#$n" to id }
    }
    var rows by remember { mutableStateOf(load()) }
    LaunchedEffect(playerState.currentId, playerState.shuffleMode, playerState.smartIds) { rows = load() }
    var dragKey by remember { mutableStateOf<String?>(null) }
    var dragStart by remember { mutableIntStateOf(-1) }
    var dragOffset by remember { mutableFloatStateOf(0f) }
    val rowPx = with(androidx.compose.ui.platform.LocalDensity.current) { 60.dp.toPx() }
    val listState = androidx.compose.foundation.lazy.rememberLazyListState()
    val dragScope = rememberCoroutineScope()

    /** Swaps the dragged row with its neighbour once it is past half a row, without the list jumping. */
    fun settleDrag() {
        val key = dragKey ?: return
        val i = rows.indexOfFirst { it.first == key }
        val step = when {
            dragOffset > rowPx / 2 && i < rows.size - 1 -> 1
            dragOffset < -rowPx / 2 && i > 0 -> -1
            else -> 0
        }
        if (step == 0) return
        // A lazy list follows its first visible row when that row moves; pin the scroll so only the dragged row moves
        val first = listState.firstVisibleItemIndex
        val firstOffset = listState.firstVisibleItemScrollOffset
        rows = rows.toMutableList().apply { add(i + step, removeAt(i)) }
        dragOffset -= step * rowPx
        dragScope.launch { listState.scrollToItem(first, firstOffset) }
    }

    // Holding a row near the top or bottom edge scrolls the list, so a song can go further than the screen shows
    LaunchedEffect(dragKey) {
        val key = dragKey ?: return@LaunchedEffect
        val edge = rowPx
        while (dragKey == key) {
            val info = listState.layoutInfo
            val item = info.visibleItemsInfo.firstOrNull { it.key == key }
            if (item != null) {
                val top = item.offset + dragOffset
                val speed = when {
                    top + item.size > info.viewportEndOffset - edge -> 12f
                    top < info.viewportStartOffset + edge -> -12f
                    else -> 0f
                }
                if (speed != 0f) {
                    val moved = listState.scrollBy(speed)
                    dragOffset += moved
                    settleDrag()
                }
            }
            kotlinx.coroutines.delay(16)
        }
    }
    ModalBottomSheet(onDismissRequest = onDismiss, containerColor = Mid.Dusk, sheetGesturesEnabled = dragKey == null) {
        Column(Modifier.fillMaxWidth().navigationBarsPadding()) {
            Text("Queue", Modifier.padding(horizontal = 20.dp, vertical = 8.dp), color = Mid.Bone, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            Text("Now playing", Modifier.padding(horizontal = 20.dp, vertical = 6.dp), color = Mid.Mist, fontSize = 13.sp, fontWeight = FontWeight.Bold)
            QueueTrackRow(current, active = true)
            Text("Next up", Modifier.padding(start = 20.dp, end = 20.dp, top = 12.dp, bottom = 4.dp), color = Mid.Mist, fontSize = 13.sp, fontWeight = FontWeight.Bold)
            if (rows.isEmpty()) {
                Text("Nothing else in the queue.", Modifier.padding(horizontal = 20.dp, vertical = 12.dp), color = Mid.Mist, fontSize = 14.sp)
            } else {
                Text("Drag to reorder, swipe left to remove", Modifier.padding(horizontal = 20.dp), color = Mid.Mist, fontSize = 12.sp)
                LazyColumn(Modifier.fillMaxWidth().heightIn(max = 420.dp), state = listState, contentPadding = PaddingValues(bottom = 16.dp)) {
                    items(rows, key = { it.first }) { (rowKey, id) ->
                        val t = byId[id] ?: return@items
                        val index = rows.indexOfFirst { it.first == rowKey }
                        val dragging = dragKey == rowKey
                        // Swipe left to remove: the row follows the finger and waits past the line; the song goes
                        // only when let go there, and bringing it back before the line keeps it
                        val dx = remember(rowKey) { androidx.compose.runtime.mutableFloatStateOf(0f) }
                        val swipeScope = rememberCoroutineScope()
                        val lineX = with(androidx.compose.ui.platform.LocalDensity.current) { 110.dp.toPx() }
                        val past = dx.value <= -lineX
                        Box(
                            Modifier
                                .fillMaxWidth()
                                .zIndex(if (dragging) 1f else 0f)
                                .graphicsLayer { translationY = if (dragging) dragOffset else 0f },
                        ) {
                            if (dx.value < 0f) {
                                Box(Modifier.matchParentSize().background(if (past) Mid.Ember else Mid.Moonlit), contentAlignment = Alignment.CenterEnd) {
                                    Icon(Icons.Outlined.RemoveCircleOutline, "Remove", tint = if (past) Mid.Soot else Mid.Bone, modifier = Modifier.padding(end = 20.dp))
                                }
                            }
                            Row(
                                Modifier.fillMaxWidth().height(60.dp)
                                    .offset { androidx.compose.ui.unit.IntOffset(dx.value.toInt(), 0) }
                                    .draggable(
                                        orientation = androidx.compose.foundation.gestures.Orientation.Horizontal,
                                        state = androidx.compose.foundation.gestures.rememberDraggableState { d ->
                                            dx.value = (dx.value + d).coerceIn(-lineX * 2f, 0f)
                                        },
                                        onDragStopped = {
                                            if (dx.value <= -lineX) {
                                                androidx.compose.animation.core.animate(dx.value, -lineX * 4f) { v, _ -> dx.value = v }
                                                val at = rows.indexOfFirst { it.first == rowKey }
                                                if (at >= 0) {
                                                    player.removeFromQueue(at)
                                                    rows = rows.filter { it.first != rowKey }
                                                }
                                            } else {
                                                androidx.compose.animation.core.animate(dx.value, 0f, animationSpec = androidx.compose.animation.core.spring(dampingRatio = androidx.compose.animation.core.Spring.DampingRatioMediumBouncy, stiffness = androidx.compose.animation.core.Spring.StiffnessMediumLow)) { v, _ -> dx.value = v }
                                            }
                                        },
                                    )
                                    .background(if (dragging) Mid.Moonlit else Mid.Dusk)
                                    .clickable { player.skipTo(index); onDismiss() },
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                QueueTrackRow(t, active = false, Modifier.weight(1f), suggested = id in playerState.smartIds)
                                Icon(
                                    Icons.Rounded.DragHandle,
                                    "Drag to reorder",
                                    tint = Mid.Mist,
                                    modifier = Modifier
                                        .padding(end = 12.dp)
                                        .size(40.dp)
                                        .padding(8.dp)
                                        .pointerInput(rowKey) {
                                            detectDragGestures(
                                                onDragStart = {
                                                    dragKey = rowKey
                                                    dragStart = rows.indexOfFirst { it.first == rowKey }
                                                    dragOffset = 0f
                                                },
                                                onDrag = { change, amount ->
                                                    change.consume()
                                                    dragOffset += amount.y
                                                    settleDrag()
                                                },
                                                onDragEnd = {
                                                    val end = rows.indexOfFirst { it.first == rowKey }
                                                    if (dragStart >= 0 && end >= 0 && end != dragStart) player.moveInQueue(dragStart, end)
                                                    dragKey = null
                                                    dragOffset = 0f
                                                },
                                                onDragCancel = { dragKey = null; dragOffset = 0f; rows = load() },
                                            )
                                        },
                                )
                            }
                        }
                    }
                }
            }
            Spacer(Modifier.height(12.dp))
        }
    }
}

@Composable
private fun QueueTrackRow(track: Track, active: Boolean, modifier: Modifier = Modifier, suggested: Boolean = false) {
    Row(
        modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Cover(track.cover, track.album.ifBlank { track.title }, Modifier.size(44.dp), 4.dp, maxPx = 128)
        Column(Modifier.weight(1f).padding(start = 12.dp)) {
            Text(
                track.title,
                color = if (active) Mid.HarborLit else Mid.Bone,
                fontSize = 15.sp,
                fontWeight = if (active) FontWeight.Bold else FontWeight.Normal,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Text(
                if (suggested) "Smart Shuffle · ${track.displayArtist}" else track.displayArtist,
                color = if (suggested) Mid.HarborLit else Mid.Mist, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

@Composable
private fun LyricsCard(
    lyrics: Lyrics?, positionMs: Long, tint: Color, modifier: Modifier,
    offsetMs: Long = 0L, onNudge: (Long) -> Unit = {}, onResetOffset: () -> Unit = {},
    onSeek: (Long) -> Unit = {},
) {
    Column(modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(darken(tint, 0.6f).copy(alpha = 0.9f)).padding(16.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Lyrics", Modifier.weight(1f), color = Mid.Bone, fontSize = 16.sp, fontWeight = FontWeight.Bold)
            if (lyrics?.synced == true) {
                // For lyrics timed to another version of the song: half a second at a time, kept per song
                if (offsetMs != 0L) {
                    Text(
                        "%+.1f s".format(offsetMs / 1000.0),
                        Modifier.clip(RoundedCornerShape(6.dp)).clickable { onResetOffset() }.padding(horizontal = 6.dp, vertical = 4.dp),
                        color = Mid.Mist, fontSize = 12.sp,
                    )
                }
                Text(
                    "Earlier",
                    Modifier.clip(RoundedCornerShape(6.dp)).clickable { onNudge(500L) }.padding(horizontal = 8.dp, vertical = 4.dp),
                    color = Mid.Bone, fontSize = 13.sp, fontWeight = FontWeight.Bold,
                )
                Text(
                    "Later",
                    Modifier.clip(RoundedCornerShape(6.dp)).clickable { onNudge(-500L) }.padding(horizontal = 8.dp, vertical = 4.dp),
                    color = Mid.Bone, fontSize = 13.sp, fontWeight = FontWeight.Bold,
                )
            }
        }
        Spacer(Modifier.height(12.dp))
        if (lyrics == null) {
            Text("No lyrics for this song. Lyrics in the file's tags show here, or ones LRCLIB has when online lookups are on.", color = Mid.Bone.copy(alpha = 0.6f), fontSize = 14.sp)
            return
        }
        if (!lyrics.synced) {
            Text(lyrics.plainText, color = Mid.Bone, fontSize = 18.sp, lineHeight = 26.sp, fontWeight = FontWeight.Bold)
            return
        }
        // Synced, as Spotify does it: the sung line lights up, lines already sung stay half lit, the list glides up
        // so the sung line sits a third of the way down; tap a line to play from there
        val current = lyrics.indexAt(positionMs)
        val scroll = rememberScrollState()
        val lineTops = remember(lyrics) { IntArray(lyrics.lines.size) }
        val boxPx = with(androidx.compose.ui.platform.LocalDensity.current) { 300.dp.toPx() }
        LaunchedEffect(current) {
            if (current >= 0) scroll.animateScrollTo(
                (lineTops[current] - (boxPx / 3).toInt()).coerceAtLeast(0),
                tween(durationMillis = 500, easing = androidx.compose.animation.core.FastOutSlowInEasing),
            )
        }
        Column(Modifier.height(300.dp).verticalScroll(scroll)) {
            lyrics.lines.forEachIndexed { i, line ->
                val color by animateColorAsState(
                    when {
                        i == current -> Mid.Bone
                        i < current -> Mid.Bone.copy(alpha = 0.7f)
                        else -> Mid.Bone.copy(alpha = 0.38f)
                    },
                    tween(300),
                    label = "lyric line",
                )
                Text(
                    line.text.ifBlank { "♪" },
                    Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(6.dp))
                        .clickable { onSeek(line.timeMs) }
                        .padding(vertical = 6.dp)
                        .onGloballyPositioned { lineTops[i] = it.positionInParent().y.toInt() },
                    color = color,
                    fontSize = 22.sp,
                    lineHeight = 28.sp,
                    fontWeight = FontWeight.Bold,
                )
            }
            Spacer(Modifier.height(200.dp))
        }
    }
}


/** Lines light up this much before their time stamp, so the 300 ms fade has finished as the line is sung. */
private const val LYRIC_LEAD_MS = 200L

/** The playing position, running on between the player's updates while it plays (checked 20 times a second). */
@Composable
private fun rememberLivePosition(positionMs: Long, playing: Boolean): Long {
    val pos by produceState(positionMs, positionMs, playing) {
        value = positionMs
        if (!playing) return@produceState
        val start = android.os.SystemClock.uptimeMillis()
        while (true) {
            kotlinx.coroutines.delay(50)
            value = positionMs + (android.os.SystemClock.uptimeMillis() - start)
        }
    }
    return pos
}
