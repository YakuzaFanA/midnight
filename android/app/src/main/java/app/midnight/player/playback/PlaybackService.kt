package app.midnight.player.playback

import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.media.audiofx.Equalizer
import android.net.Uri
import android.os.SystemClock
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.common.Timeline
import androidx.media3.common.TrackSelectionParameters
import androidx.media3.common.audio.ChannelMixingAudioProcessor
import androidx.media3.common.audio.ChannelMixingMatrix
import androidx.media3.common.util.UnstableApi
import androidx.media3.exoplayer.DefaultRenderersFactory
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.analytics.AnalyticsListener
import androidx.media3.exoplayer.audio.AudioSink
import androidx.media3.exoplayer.audio.DefaultAudioSink
import androidx.media3.session.DefaultMediaNotificationProvider
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService
import app.midnight.player.MainActivity
import app.midnight.player.R
import app.midnight.player.data.Library
import app.midnight.player.data.Settings
import app.midnight.player.data.Track
import app.midnight.player.taste.Moods
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.File
import kotlin.coroutines.coroutineContext
import kotlin.math.pow
import kotlin.random.Random

fun Track.toMediaItem(): MediaItem = MediaItem.Builder()
    .setMediaId(id)
    .setUri(Uri.parse(id))
    .setMediaMetadata(
        MediaMetadata.Builder()
            .setTitle(title)
            .setArtist(artist.ifBlank { "Unknown artist" })
            .setAlbumTitle(album)
            .setGenre(genre)
            .setArtworkUri(cover?.let { Uri.fromFile(File(it)) })
            .setIsPlayable(true)
            .setIsBrowsable(false)
            .build(),
    )
    .build()

internal fun targetVolume(replayGainDb: Double?, normalize: Boolean, volumeLevel: String): Float {
    if (!normalize) return 1f
    val levelOffset = when (volumeLevel) {
        "loud" -> 3.0
        "quiet" -> -5.0
        else -> 0.0
    }
    val db = (replayGainDb ?: 0.0) + levelOffset
    return 10.0.pow(db / 20.0).toFloat().coerceIn(0f, 1f)
}

internal fun monitorDelayMs(remainingMs: Long, fadeMs: Long): Long =
    (remainingMs - fadeMs - 1500L).coerceIn(50L, 5000L)

internal fun allowsAudioOffload(s: Settings): Boolean =
    s.crossfadeSec == 0 && !s.mono && !s.eqEnabled

internal fun autoplayCandidates(
    last: Track,
    allTracks: List<Track>,
    inQueue: Set<String>,
    limit: Int = 20,
    rng: Random = Random.Default,
): List<Track> {
    val pool = allTracks
        .filter { it.id !in inQueue && !Moods.isGameRip(it) && !Moods.isStem(it) }
        .shuffled(rng)
    if (pool.isEmpty() || limit <= 0) return emptyList()

    val lastMoods = Moods.ALL.keys.filter { Moods.inMood(last, it) }
    val lastGenres = Moods.trackGenres(last.genre).toSet()
    val picked = LinkedHashSet<Track>()

    if (lastMoods.isNotEmpty()) {
        pool.filter { t -> lastMoods.any { m -> Moods.inMood(t, m) } }
            .sortedByDescending { t -> lastMoods.count { m -> Moods.inMood(t, m) } }
            .forEach { if (picked.size < limit) picked += it }
    }
    if (picked.size < limit && last.artistName.isNotBlank()) {
        pool.filter { it.artistName.equals(last.artistName, ignoreCase = true) }
            .forEach { if (picked.size < limit) picked += it }
    }
    if (picked.size < limit && lastGenres.isNotEmpty()) {
        pool.filter { t -> Moods.trackGenres(t.genre).any { it in lastGenres } }
            .forEach { if (picked.size < limit) picked += it }
    }
    return picked.toList()
}

/** Plays the music; its MediaSession gives the notification, lock-screen and headset controls. */
@androidx.annotation.OptIn(UnstableApi::class)
class PlaybackService : MediaSessionService() {
    private var session: MediaSession? = null
    private lateinit var player: ExoPlayer
    private lateinit var library: Library
    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    private val musicAttributes = AudioAttributes.Builder()
        .setUsage(C.USAGE_MEDIA)
        .setContentType(C.AUDIO_CONTENT_TYPE_MUSIC)
        .build()

    private val mainMono = ChannelMixingAudioProcessor()
    private var equalizer: Equalizer? = null
    private var eqSessionId = C.AUDIO_SESSION_ID_UNSET

    // Crossfade and gap state. The main player moves to the next song as soon as the fade starts (so the app, the
    // notification and the lock screen show it at once); the fader plays the end of the old song fading out.
    private var fader: ExoPlayer? = null
    private var faderTargetId: String? = null
    private var faderLive = false
    private var fadeStartMs = 0L
    private var fadeDurationMs = 0L
    private var mainFade = 1f
    private var faderFade = 0f
    private var internalFadeSeek = false
    private var monitorJob: Job? = null
    private var lastCrossfadeSec = 0
    private var gapJob: Job? = null
    private var gapPauseActive = false

    // Sleep timer state
    private var sleepFade = 1f
    private var sleepFading = false

    // Listening time of the current song, for the play/skip history
    private var currentId: String? = null
    private var startedAt = 0L
    private var listenedMs = 0L
    private var playingSince = -1L

    override fun onCreate() {
        super.onCreate()
        setMediaNotificationProvider(DefaultMediaNotificationProvider.Builder(this).build().also { it.setSmallIcon(R.drawable.ic_stat_midnight) })
        library = Library.get(this)
        lastCrossfadeSec = library.settings.value.crossfadeSec
        configureMono(mainMono, library.settings.value.mono)
        player = buildExoPlayer(handleAudioFocus = true, monoProcessor = mainMono)
        applyAudioOffload(library.settings.value)

        player.addAnalyticsListener(object : AnalyticsListener {
            override fun onAudioSessionIdChanged(eventTime: AnalyticsListener.EventTime, audioSessionId: Int) {
                setupEqualizer(audioSessionId)
            }

            override fun onAudioTrackInitialized(
                eventTime: AnalyticsListener.EventTime,
                audioTrackConfig: AudioSink.AudioTrackConfig,
            ) {
                // Retry EQ attach once ExoPlayer switches from offload onto PCM
                if (!audioTrackConfig.offload && library.settings.value.eqEnabled && equalizer == null) {
                    applyEqualizer(library.settings.value)
                }
            }
        })
        if (player.audioSessionId != C.AUDIO_SESSION_ID_UNSET && player.audioSessionId != 0) {
            setupEqualizer(player.audioSessionId)
        }

        player.addListener(object : Player.Listener {
            override fun onIsPlayingChanged(isPlaying: Boolean) {
                if (isPlaying) {
                    playingSince = SystemClock.elapsedRealtime()
                    gapJob?.cancel()
                    gapJob = null
                    ensureMonitorRunning()
                } else {
                    pauseClock()
                    monitorJob?.cancel()
                    monitorJob = null
                }
            }

            override fun onPlayWhenReadyChanged(playWhenReady: Boolean, reason: Int) {
                if (!playWhenReady && !gapPauseActive) {
                    cancelCrossfade()
                    gapJob?.cancel()
                    gapJob = null
                }
            }

            override fun onPositionDiscontinuity(
                oldPosition: Player.PositionInfo,
                newPosition: Player.PositionInfo,
                reason: Int,
            ) {
                if (reason == Player.DISCONTINUITY_REASON_SEEK && !internalFadeSeek) {
                    cancelCrossfade()
                    gapJob?.cancel()
                    gapJob = null
                    wakeMonitor()
                }
            }

            override fun onPlaybackStateChanged(playbackState: Int) {
                if (playbackState == Player.STATE_ENDED) {
                    cancelCrossfade()
                    gapJob?.cancel()
                    gapJob = null
                    if (library.sleepAt.value == -1L) {
                        player.playWhenReady = false
                        library.cancelSleepTimer()
                    } else if (
                        library.settings.value.autoplay &&
                        player.repeatMode == Player.REPEAT_MODE_OFF &&
                        player.playWhenReady
                    ) {
                        appendAutoplayAndContinue()
                    }
                }
            }

            override fun onPlayerError(error: PlaybackException) {
                cancelCrossfade()
                gapJob?.cancel()
                gapJob = null
            }

            override fun onMediaItemTransition(mediaItem: MediaItem?, reason: Int) {
                finishPlay()
                currentId = mediaItem?.mediaId
                startedAt = System.currentTimeMillis() / 1000
                if (player.isPlaying) playingSince = SystemClock.elapsedRealtime()

                if (library.sleepAt.value == -1L &&
                    (reason == Player.MEDIA_ITEM_TRANSITION_REASON_AUTO || reason == Player.MEDIA_ITEM_TRANSITION_REASON_REPEAT)
                ) {
                    cancelCrossfade()
                    gapJob?.cancel()
                    gapJob = null
                    player.pause()
                    library.cancelSleepTimer()
                    applyVolume()
                    return
                }

                // Our own move to the next song keeps the old one fading out; any other change ends the fade
                val handedOffFade = internalFadeSeek
                if (!handedOffFade && fader != null) cancelCrossfade()

                applyVolume()

                val s = library.settings.value
                if (!handedOffFade &&
                    reason == Player.MEDIA_ITEM_TRANSITION_REASON_AUTO &&
                    !s.gapless &&
                    s.crossfadeSec == 0 &&
                    mediaItem != null
                ) {
                    gapJob?.cancel()
                    gapPauseActive = true
                    player.pause()
                    gapPauseActive = false
                    val expectedId = mediaItem.mediaId
                    gapJob = serviceScope.launch {
                        delay(1500L)
                        if (player.currentMediaItem?.mediaId == expectedId && !player.isPlaying) {
                            player.play()
                        }
                        gapJob = null
                    }
                }
                if (!handedOffFade) wakeMonitor()
            }

            override fun onRepeatModeChanged(repeatMode: Int) {
                if (fader == null && !internalFadeSeek) wakeMonitor()
            }

            override fun onTimelineChanged(timeline: Timeline, reason: Int) {
                if (reason == Player.TIMELINE_CHANGE_REASON_PLAYLIST_CHANGED && fader == null && !internalFadeSeek) {
                    wakeMonitor()
                }
            }
        })

        serviceScope.launch {
            library.settings.collect { onSettingsChanged(it) }
        }
        serviceScope.launch {
            library.sleepAt.collectLatest { handleSleepAt(it) }
        }

        val open = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        session = MediaSession.Builder(this, player)
            .setSessionActivity(open)
            .setCallback(object : MediaSession.Callback {
                // Items from the controller arrive without their file URI; rebuild them from the library
                override fun onAddMediaItems(
                    mediaSession: MediaSession, controller: MediaSession.ControllerInfo, mediaItems: MutableList<MediaItem>,
                ): ListenableFuture<MutableList<MediaItem>> = Futures.immediateFuture(
                    mediaItems.map { item -> library.track(item.mediaId)?.toMediaItem() ?: item }.toMutableList(),
                )
            })
            .build()
    }

    private fun buildExoPlayer(handleAudioFocus: Boolean, monoProcessor: ChannelMixingAudioProcessor): ExoPlayer {
        val renderersFactory = object : DefaultRenderersFactory(this) {
            override fun buildAudioSink(
                context: Context,
                enableFloatOutput: Boolean,
                enableAudioOutputPlaybackParams: Boolean,
            ): AudioSink = DefaultAudioSink.Builder(context)
                .setEnableFloatOutput(enableFloatOutput)
                .setEnableAudioOutputPlaybackParameters(enableAudioOutputPlaybackParams)
                .setAudioProcessors(arrayOf(monoProcessor))
                .build()
        }
        return ExoPlayer.Builder(this, renderersFactory)
            .setAudioAttributes(musicAttributes, handleAudioFocus)
            .setHandleAudioBecomingNoisy(handleAudioFocus)
            .setWakeMode(C.WAKE_MODE_LOCAL)
            .build()
    }

    private fun configureMono(processor: ChannelMixingAudioProcessor, mono: Boolean) {
        for (ch in 1..8) {
            val matrix = if (mono && ch == 2) {
                ChannelMixingMatrix(2, 2, floatArrayOf(0.5f, 0.5f, 0.5f, 0.5f))
            } else {
                ChannelMixingMatrix.createForConstantGain(ch, ch)
            }
            processor.putChannelMixingMatrix(matrix)
        }
    }

    private fun releaseEqualizer() {
        try {
            equalizer?.release()
        } catch (_: Exception) {
        }
        equalizer = null
    }

    private fun setupEqualizer(audioSessionId: Int) {
        if (audioSessionId == C.AUDIO_SESSION_ID_UNSET || audioSessionId == 0 || audioSessionId == eqSessionId) return
        releaseEqualizer()
        eqSessionId = audioSessionId
        applyEqualizer(library.settings.value)
    }

    private fun applyEqualizer(s: Settings) {
        // Keep Equalizer unattached while off so AudioFlinger does not block hardware offload
        if (!s.eqEnabled) {
            releaseEqualizer()
            return
        }
        if (equalizer == null && eqSessionId != C.AUDIO_SESSION_ID_UNSET && eqSessionId != 0) {
            equalizer = try {
                Equalizer(0, eqSessionId)
            } catch (_: Exception) {
                null
            }
        }
        val eq = equalizer ?: return
        try {
            val n = eq.numberOfBands.toInt()
            val range = eq.bandLevelRange
            val min = range[0].toInt()
            val max = range[1].toInt()
            for (i in 0 until n) {
                val level = s.eqBands.getOrElse(i) { 0 }.coerceIn(min, max).toShort()
                eq.setBandLevel(i.toShort(), level)
            }
            eq.setEnabled(true)
        } catch (_: Exception) {
        }
    }

    private fun applyAudioOffload(s: Settings) {
        val allow = allowsAudioOffload(s)
        val mode = if (allow) {
            TrackSelectionParameters.AudioOffloadPreferences.AUDIO_OFFLOAD_MODE_ENABLED
        } else {
            TrackSelectionParameters.AudioOffloadPreferences.AUDIO_OFFLOAD_MODE_DISABLED
        }
        val current = player.trackSelectionParameters
        val currentOffload = current.audioOffloadPreferences
        if (currentOffload.audioOffloadMode == mode && (!allow || currentOffload.isGaplessSupportRequired)) {
            return
        }
        val prefs = currentOffload.buildUpon()
            .setAudioOffloadMode(mode)
            .setIsGaplessSupportRequired(allow)
            .build()
        player.trackSelectionParameters = current.buildUpon()
            .setAudioOffloadPreferences(prefs)
            .build()
    }

    private fun onSettingsChanged(s: Settings) {
        configureMono(mainMono, s.mono)
        if (!s.eqEnabled) applyEqualizer(s)
        applyAudioOffload(s)
        if (s.eqEnabled) applyEqualizer(s)
        if (s.crossfadeSec == 0) {
            if (fader != null) cancelCrossfade()
            monitorJob?.cancel()
            monitorJob = null
        } else if (fader == null && (monitorJob?.isActive != true || s.crossfadeSec != lastCrossfadeSec)) {
            wakeMonitor()
        }
        lastCrossfadeSec = s.crossfadeSec
        if (s.gapless && gapJob != null) {
            gapJob?.cancel()
            gapJob = null
            if (!player.isPlaying && player.playbackState == Player.STATE_READY) player.play()
        }
        applyVolume()
    }

    private fun normalVolumeFor(id: String?): Float {
        val s = library.settings.value
        val gain = id?.let { library.track(it)?.replayGainDb }
        return targetVolume(gain, s.normalize, s.volumeLevel)
    }

    private fun applyVolume() {
        player.volume = normalVolumeFor(player.currentMediaItem?.mediaId) * mainFade * sleepFade
        fader?.let { it.volume = normalVolumeFor(faderTargetId) * faderFade * sleepFade }
    }

    private fun wakeMonitor() {
        monitorJob?.cancel()
        monitorJob = null
        if (player.isPlaying) ensureMonitorRunning()
    }

    private fun ensureMonitorRunning() {
        if (library.settings.value.crossfadeSec == 0 && fader == null) return
        if (monitorJob?.isActive == true) return
        val job = serviceScope.launch {
            val self = coroutineContext[Job]
            try {
                while (isActive && player.isPlaying) {
                    val s = library.settings.value
                    if (s.crossfadeSec == 0 && fader == null) break

                    var nextDelayMs = 5000L
                    val wasFading = fader != null
                    if (fader == null &&
                        !sleepFading &&
                        library.sleepAt.value != -1L &&
                        s.crossfadeSec > 0 &&
                        player.repeatMode != Player.REPEAT_MODE_ONE
                    ) {
                        val nextIndex = player.nextMediaItemIndex
                        val dur = player.duration
                        val pos = player.currentPosition
                        if (nextIndex != C.INDEX_UNSET && nextIndex in 0 until player.mediaItemCount && dur != C.TIME_UNSET && dur > 1000L) {
                            val fadeMs = minOf(s.crossfadeSec * 1000L, dur / 2)
                            val remainingMs = dur - pos
                            if (pos > 500L && remainingMs in 100L..fadeMs) {
                                startCrossfade()
                            } else {
                                nextDelayMs = monitorDelayMs(remainingMs, fadeMs)
                            }
                        }
                    }
                    if (fader != null && faderLive) {
                        val frac = ((SystemClock.elapsedRealtime() - fadeStartMs).toFloat() / fadeDurationMs.coerceAtLeast(50L)).coerceIn(0f, 1f)
                        mainFade = frac
                        faderFade = 1f - frac
                        applyVolume()
                        if (frac >= 1f) cancelCrossfade()
                    }

                    if (library.settings.value.crossfadeSec == 0 && fader == null) break
                    delay(if (fader != null || wasFading) 50L else nextDelayMs)
                }
            } finally {
                if (monitorJob === self) monitorJob = null
            }
        }
        if (job.isActive) monitorJob = job
    }

    /** Loads the current song into the fader; once it is ready the two players swap (see [handOver]). */
    private fun startCrossfade() {
        val oldItem = player.currentMediaItem ?: return
        val faderMono = ChannelMixingAudioProcessor().also { configureMono(it, library.settings.value.mono) }
        val f = buildExoPlayer(handleAudioFocus = false, monoProcessor = faderMono)
        fader = f
        faderTargetId = oldItem.mediaId
        faderLive = false
        f.volume = 0f
        f.addListener(object : Player.Listener {
            override fun onPlaybackStateChanged(state: Int) {
                if (fader !== f) return
                if (state == Player.STATE_READY && !faderLive) handOver(f)
                if (state == Player.STATE_ENDED) serviceScope.launch { if (fader === f) cancelCrossfade() }
            }
        })
        f.setMediaItem(oldItem, player.currentPosition + 300L)
        f.playWhenReady = false
        f.prepare()
    }

    /** The fader takes over the old song where the main player is, and the main player moves on to the next song. */
    private fun handOver(f: ExoPlayer) {
        if (player.currentMediaItem?.mediaId != faderTargetId || !player.isPlaying || !player.hasNextMediaItem()) {
            cancelCrossfade()
            return
        }
        val pos = player.currentPosition
        fadeDurationMs = (player.duration - pos).coerceAtLeast(300L)
        fadeStartMs = SystemClock.elapsedRealtime()
        faderLive = true
        faderFade = 1f
        mainFade = 0f
        f.seekTo(pos)
        f.play()
        internalFadeSeek = true
        try {
            player.seekToNextMediaItem()
        } finally {
            internalFadeSeek = false
        }
        applyVolume()
    }

    private fun stopAndReleaseFader() {
        fader?.let {
            it.stop()
            it.release()
        }
        fader = null
        faderTargetId = null
        faderLive = false
        faderFade = 0f
    }

    private fun cancelCrossfade() {
        if (fader == null && mainFade == 1f) return
        stopAndReleaseFader()
        mainFade = 1f
        applyVolume()
    }

    private fun appendAutoplayAndContinue() {
        val lastId = currentId ?: player.currentMediaItem?.mediaId ?: return
        val lastTrack = library.track(lastId) ?: return
        val queueIds = (0 until player.mediaItemCount).map { player.getMediaItemAt(it).mediaId }.toSet()
        val recs = autoplayCandidates(lastTrack, library.tracks.value, queueIds, limit = 20)
        if (recs.isEmpty()) return
        val startIndex = player.mediaItemCount
        player.addMediaItems(recs.map { it.toMediaItem() })
        player.seekTo(startIndex, 0L)
        player.prepare()
        player.play()
    }

    private suspend fun handleSleepAt(sleepAt: Long) {
        sleepFade = 1f
        applyVolume()
        if (sleepAt == -1L) {
            cancelCrossfade()
            return
        }
        if (fader == null) wakeMonitor()
        if (sleepAt <= 0L) return

        val waitMs = sleepAt - System.currentTimeMillis()
        if (waitMs > 0L) delay(waitMs)

        if (player.isPlaying || fader != null) {
            sleepFading = true
            try {
                val fadeStart = SystemClock.elapsedRealtime()
                val fadeDuration = 5000L
                while (true) {
                    val elapsed = SystemClock.elapsedRealtime() - fadeStart
                    sleepFade = (1f - elapsed.toFloat() / fadeDuration).coerceIn(0f, 1f)
                    applyVolume()
                    if (elapsed >= fadeDuration) break
                    delay(50L)
                }
                cancelCrossfade()
                gapJob?.cancel()
                gapJob = null
                player.pause()
            } finally {
                sleepFading = false
                sleepFade = 1f
                applyVolume()
            }
        } else {
            cancelCrossfade()
            gapJob?.cancel()
            gapJob = null
            player.pause()
        }
        library.cancelSleepTimer()
    }

    private fun pauseClock() {
        if (playingSince >= 0) {
            listenedMs += SystemClock.elapsedRealtime() - playingSince
            playingSince = -1
        }
    }

    private fun finishPlay() {
        pauseClock()
        val id = currentId
        if (id != null) {
            val dur = library.track(id)?.durationMs ?: 0
            library.recordPlay(id, startedAt, listenedMs / 1000.0, dur / 1000.0)
        }
        listenedMs = 0
        playingSince = if (player.isPlaying) SystemClock.elapsedRealtime() else -1
        currentId = null
    }

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = session

    override fun onTaskRemoved(rootIntent: Intent?) {
        val p = session?.player
        if (p == null || !p.playWhenReady || p.mediaItemCount == 0) stopSelf()
    }

    override fun onDestroy() {
        monitorJob?.cancel()
        gapJob?.cancel()
        cancelCrossfade()
        serviceScope.cancel()
        releaseEqualizer()
        finishPlay()
        library.rebuildMixes()
        session?.run {
            player.release()
            release()
        }
        session = null
        super.onDestroy()
    }
}
