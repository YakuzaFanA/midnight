package app.midnight.player.playback

import android.content.ComponentName
import android.content.Context
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.Player
import androidx.media3.session.MediaController
import androidx.media3.session.SessionToken
import app.midnight.player.data.Library
import app.midnight.player.taste.SmartShuffle
import kotlinx.coroutines.withContext
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.guava.await
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

data class PlayerState(
    val currentId: String? = null,
    val isPlaying: Boolean = false,
    val positionMs: Long = 0,
    val durationMs: Long = 0,
    val shuffle: Boolean = false,
    val repeatMode: Int = Player.REPEAT_MODE_OFF,
    /** [SHUFFLE_OFF], [SHUFFLE_ON] or [SHUFFLE_SMART]. */
    val shuffleMode: Int = SHUFFLE_OFF,
    /** Songs Smart Shuffle put in the queue. */
    val smartIds: Set<String> = emptySet(),
)

const val SHUFFLE_OFF = 0
const val SHUFFLE_ON = 1
const val SHUFFLE_SMART = 2

/**
 * Shuffle, Spotify style: the queue itself is reordered (the player's own shuffle stays off), so the queue shows the
 * real order and can be dragged around, and Smart Shuffle can put suggestions between the songs. Lives as long as
 * the app process, like the playback service.
 */
private object ShuffleState {
    var mode = SHUFFLE_OFF
    /** The list in its own order, to go back to when shuffle is turned off. */
    var original: List<String> = emptyList()
    val smart = HashSet<String>()
    /** Songs added with Add to queue; they play before the rest of the list, in the order added. */
    val userQueued = ArrayList<String>()
    /** Smart Shuffle only adds songs to your own playlists and Liked Songs, as in Spotify; mixes and albums stay as made. */
    var smartAllowed = true
}

/** The UI's handle on the playback service. */
class PlayerConnection(private val context: Context) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private val library = Library.get(context)
    private var controller: MediaController? = null
    private val _state = MutableStateFlow(PlayerState())
    val state: StateFlow<PlayerState> = _state

    fun connect() {
        if (controller != null) return
        scope.launch {
            val token = SessionToken(context, ComponentName(context, PlaybackService::class.java))
            val c = MediaController.Builder(context, token).buildAsync().await()
            controller = c
            c.addListener(object : Player.Listener {
                override fun onEvents(player: Player, events: Player.Events) = refresh()
            })
            refresh()
            // The progress bar and lyrics need the position 4x a second, but only while the app is on screen:
            // in the background the loop sleeps until the app comes back, so it never wakes the phone
            while (isActive) {
                if (!visible.value) { visible.first { it }; refresh() }
                if (c.isPlaying) refresh()
                delay(250)
            }
        }
    }

    private val visible = MutableStateFlow(true)

    /** Called by the activity: true while it is on screen. */
    fun setVisible(on: Boolean) { visible.value = on }

    fun release() {
        controller?.release()
        controller = null
    }

    private fun refresh() {
        val c = controller ?: return
        _state.value = PlayerState(
            currentId = c.currentMediaItem?.mediaId,
            isPlaying = c.isPlaying,
            positionMs = c.currentPosition.coerceAtLeast(0),
            durationMs = c.duration.takeIf { it > 0 } ?: library.track(c.currentMediaItem?.mediaId ?: "")?.durationMs ?: 0,
            shuffle = ShuffleState.mode != SHUFFLE_OFF || c.shuffleModeEnabled,
            repeatMode = c.repeatMode,
            shuffleMode = if (c.shuffleModeEnabled && ShuffleState.mode == SHUFFLE_OFF) SHUFFLE_ON else ShuffleState.mode,
            smartIds = ShuffleState.smart.toSet(),
        )
    }

    /** Plays [ids] from [start]; [contextKey] goes to Recently played ("mix:…", "playlist:…", "liked", "album:…"). */
    fun play(ids: List<String>, start: Int = 0, contextKey: String? = null, shuffle: Boolean = false) {
        val c = controller ?: return
        val items: List<MediaItem> = ids.mapNotNull { library.track(it)?.toMediaItem() }
        if (items.isEmpty()) return
        // The shuffle button keeps its setting from list to list; the shuffle-play button turns it on
        if (shuffle && ShuffleState.mode == SHUFFLE_OFF) ShuffleState.mode = SHUFFLE_ON
        ShuffleState.smartAllowed = contextKey == "liked" || contextKey?.startsWith("playlist:") == true
        if (ShuffleState.mode == SHUFFLE_SMART && !ShuffleState.smartAllowed) ShuffleState.mode = SHUFFLE_ON
        val shuffled = ShuffleState.mode != SHUFFLE_OFF
        c.shuffleModeEnabled = false
        ShuffleState.original = items.map { it.mediaId }
        ShuffleState.smart.clear()
        ShuffleState.userQueued.clear()
        val first = if (shuffle && start == 0) items.indices.random() else start.coerceIn(0, items.size - 1)
        c.setMediaItems(items, first, 0)
        c.prepare()
        c.play()
        if (shuffled) {
            // Everything else in the list comes after the chosen song, in random order
            arrange(c, (0 until c.mediaItemCount).filter { it != c.currentMediaItemIndex }.shuffled())
            if (ShuffleState.mode == SHUFFLE_SMART) addSmartPicks()
        }
        library.markRecent(contextKey ?: "track:${items[first].mediaId}")
        refresh()
    }

    private fun ids(c: MediaController) = (0 until c.mediaItemCount).map { c.getMediaItemAt(it).mediaId }

    /** Moves the items at [desired] (indices in the current list) to play right after the current song, in order. */
    private fun arrange(c: MediaController, desired: List<Int>) {
        val sim = MutableList(c.mediaItemCount) { it }
        val current = c.currentMediaItemIndex
        desired.forEachIndexed { k, idx ->
            val from = sim.indexOf(idx)
            val to = sim.indexOf(current) + 1 + k
            if (from >= 0 && from != to && to < sim.size) {
                c.moveMediaItem(from, to)
                sim.add(to, sim.removeAt(from))
            }
        }
    }

    /** Turns the player's own shuffle (an older state, or the lock screen) into the queue's real order. */
    private fun materialize(c: MediaController) {
        if (!c.shuffleModeEnabled) return
        val up = upcomingIndices(c)
        if (ShuffleState.original.isEmpty()) ShuffleState.original = ids(c)
        c.shuffleModeEnabled = false
        arrange(c, up)
        if (ShuffleState.mode == SHUFFLE_OFF) ShuffleState.mode = SHUFFLE_ON
    }

    /** Off -> Shuffle -> Smart Shuffle -> off, like Spotify's shuffle button. */
    fun cycleShuffle() {
        val c = controller ?: return
        materialize(c)
        // where Smart Shuffle is not allowed, the button goes Shuffle -> off (the off branch below)
        when (if (ShuffleState.mode == SHUFFLE_ON && !ShuffleState.smartAllowed) SHUFFLE_SMART else ShuffleState.mode) {
            SHUFFLE_OFF -> {
                ShuffleState.mode = SHUFFLE_ON
                if (ShuffleState.original.isEmpty()) ShuffleState.original = ids(c)
                val cur = c.currentMediaItemIndex
                val queued = (cur + 1 until c.mediaItemCount).filter { c.getMediaItemAt(it).mediaId in ShuffleState.userQueued }
                val rest = (cur + 1 until c.mediaItemCount).filter { it !in queued }.shuffled()
                arrange(c, queued + rest)
            }
            SHUFFLE_ON -> {
                ShuffleState.mode = SHUFFLE_SMART
                addSmartPicks()
            }
            else -> {
                ShuffleState.mode = SHUFFLE_OFF
                removeSmartPicks(c)
                // Back to the list's own order (songs added with Add to queue stay first)
                val order = ShuffleState.original.withIndex().associate { (i, id) -> id to i }
                val cur = c.currentMediaItemIndex
                val up = (cur + 1 until c.mediaItemCount).toList()
                val queued = up.filter { c.getMediaItemAt(it).mediaId in ShuffleState.userQueued }
                arrange(c, queued + up.filter { it !in queued }.sortedBy { order[c.getMediaItemAt(it).mediaId] ?: Int.MAX_VALUE })
            }
        }
        refresh()
    }

    /** Smart Shuffle: one suggestion every few songs, picked off the main thread. */
    private fun addSmartPicks() {
        val c = controller ?: return
        val upcoming = c.mediaItemCount - c.currentMediaItemIndex - 1
        val count = (upcoming / SmartShuffle.EVERY).coerceIn(1, 30)
        val listIds = ShuffleState.original
        scope.launch {
            val picks = withContext(Dispatchers.Default) { SmartShuffle.picks(library, listIds, count) }
            val cc = controller ?: return@launch
            if (ShuffleState.mode != SHUFFLE_SMART) return@launch
            picks.forEachIndexed { k, id ->
                val item = library.track(id)?.toMediaItem() ?: return@forEachIndexed
                val pos = (cc.currentMediaItemIndex + SmartShuffle.EVERY * (k + 1)).coerceAtMost(cc.mediaItemCount)
                cc.addMediaItem(pos, item)
                ShuffleState.smart += id
            }
            refresh()
        }
    }

    private fun removeSmartPicks(c: MediaController) {
        for (i in c.mediaItemCount - 1 downTo c.currentMediaItemIndex + 1) {
            if (c.getMediaItemAt(i).mediaId in ShuffleState.smart) c.removeMediaItem(i)
        }
        ShuffleState.smart.clear()
    }

    /** Moves a song in the queue from [from] to [to] (positions in [queue]). */
    fun moveInQueue(from: Int, to: Int) {
        val c = controller ?: return
        materialize(c)
        val base = c.currentMediaItemIndex + 1
        if (from == to || base + maxOf(from, to) >= c.mediaItemCount) return
        c.moveMediaItem(base + from, base + to)
        refresh()
    }

    /** Takes the song at [index] (a position in [queue]) out of the queue. */
    fun removeFromQueue(index: Int) {
        val c = controller ?: return
        materialize(c)
        val at = c.currentMediaItemIndex + 1 + index
        if (at >= c.mediaItemCount) return
        val id = c.getMediaItemAt(at).mediaId
        c.removeMediaItem(at)
        ShuffleState.smart -= id
        ShuffleState.userQueued -= id
        refresh()
    }

    fun toggle() = controller?.let { if (it.isPlaying) it.pause() else { if (it.playbackState == Player.STATE_IDLE) it.prepare(); it.play() } }
    fun next() = controller?.seekToNext()
    fun previous() = controller?.seekToPrevious()
    fun seekTo(ms: Long) {
        controller?.seekTo(ms)
        _state.value = _state.value.copy(positionMs = ms)
    }
    fun cycleRepeat() = controller?.let {
        it.repeatMode = when (it.repeatMode) {
            Player.REPEAT_MODE_OFF -> Player.REPEAT_MODE_ALL
            Player.REPEAT_MODE_ALL -> Player.REPEAT_MODE_ONE
            else -> Player.REPEAT_MODE_OFF
        }
    }

    /** Puts the song right after the one playing. */
    fun playNext(id: String) {
        val c = controller ?: return
        val item = library.track(id)?.toMediaItem() ?: return
        if (c.mediaItemCount == 0) { play(listOf(id)); return }
        c.addMediaItem(c.currentMediaItemIndex + 1, item)
    }

    /** Adds the song to the queue, after songs queued earlier and before the rest of the list (as Spotify does). */
    fun addToQueue(id: String) {
        val c = controller ?: return
        val item = library.track(id)?.toMediaItem() ?: return
        if (c.mediaItemCount == 0) { play(listOf(id)); return }
        materialize(c)
        var pos = c.currentMediaItemIndex + 1
        while (pos < c.mediaItemCount && c.getMediaItemAt(pos).mediaId in ShuffleState.userQueued) pos++
        c.addMediaItem(pos, item)
        ShuffleState.userQueued += id
        refresh()
    }

    private fun upcomingIndices(c: MediaController): List<Int> {
        val timeline = c.currentTimeline
        val count = minOf(c.mediaItemCount, timeline.windowCount)
        return upcomingIndices(count, c.currentMediaItemIndex) { i ->
            timeline.getNextWindowIndex(i, Player.REPEAT_MODE_OFF, c.shuffleModeEnabled)
        }
    }

    /** Upcoming mediaIds after the current song, in play order (respecting shuffle). */
    fun queue(): List<String> {
        val c = controller ?: return emptyList()
        return upcomingIndices(c).map { c.getMediaItemAt(it).mediaId }
    }

    /** Skips to the item at [index] in [queue] and starts playback if paused. */
    fun skipTo(index: Int) {
        val c = controller ?: return
        val target = upcomingIndices(c).getOrNull(index) ?: return
        c.seekTo(target, 0L)
        if (c.playbackState == Player.STATE_IDLE) c.prepare()
        c.play()
        refresh()
    }
}

internal fun upcomingIndices(count: Int, current: Int, nextOf: (Int) -> Int): List<Int> {
    if (count <= 0 || current !in 0 until count) return emptyList()
    val out = ArrayList<Int>(count - 1)
    val seen = HashSet<Int>(count)
    seen.add(current)
    var idx = nextOf(current)
    while (idx in 0 until count && seen.add(idx)) {
        out.add(idx)
        idx = nextOf(idx)
    }
    return out
}
