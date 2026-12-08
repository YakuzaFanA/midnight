package app.midnight.player

import app.midnight.player.data.Mix
import app.midnight.player.data.Track
import app.midnight.player.playback.autoplayCandidates
import app.midnight.player.playback.targetVolume
import app.midnight.player.ui.DEFAULT_EQ_SPEC
import app.midnight.player.ui.EQ_PRESETS
import app.midnight.player.ui.formatHz
import app.midnight.player.ui.homeShortcutKeys
import app.midnight.player.ui.presetBands
import app.midnight.player.ui.sleepTimerSummary
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.random.Random

class PlaybackAndUiTest {
    @Test
    fun targetVolumeAppliesReplayGainAndLevelOffsetAndClamps() {
        assertEquals(1f, targetVolume(-6.54, normalize = false, volumeLevel = "quiet"), 1e-5f)
        assertEquals(0.470977f, targetVolume(-6.54, normalize = true, volumeLevel = "normal"), 1e-4f)
        assertEquals(0.665273f, targetVolume(-6.54, normalize = true, volumeLevel = "loud"), 1e-4f)
        assertEquals(0.264850f, targetVolume(-6.54, normalize = true, volumeLevel = "quiet"), 1e-4f)
        assertEquals(1f, targetVolume(2.0, normalize = true, volumeLevel = "loud"), 1e-5f)
        assertEquals(1f, targetVolume(null, normalize = true, volumeLevel = "normal"), 1e-5f)
        assertEquals(1f, targetVolume(null, normalize = true, volumeLevel = "loud"), 1e-5f)
        assertEquals(0.562341f, targetVolume(null, normalize = true, volumeLevel = "quiet"), 1e-4f)
    }

    @Test
    fun autoplayCandidatesPreferMoodThenArtistThenGenreAndSkipQueueRipsStems() {
        val last = Track("t0", "Night Run", "MainArtist", "Album", genre = "Synthwave", bpm = 90)
        val sameMood = (1..4).map { Track("m$it", "Mood $it", "Other$it", "A", genre = "Soul", bpm = 90) }
        val sameArtist = Track("a1", "Same Artist Track", "MainArtist", "B", genre = "Classical", bpm = 50)
        val sameGenre = Track("g1", "Same Genre Track", "GenreArtist", "C", genre = "Synthwave", bpm = 160)
        val inQueue = Track("q1", "Already Queued", "Other", "D", genre = "Soul", bpm = 90)
        val gameRip = Track("content://x/document/primary%3AMusic%2FOcarina%20of%20Time%20(game%20rip)%2F01.flac", "Rip", "Other", "E", genre = "Soul", bpm = 90)
        val stem = Track("content://x/document/primary%3AMusic%2FSong_model_bs_(Vocals).flac", "Stem", "Other", "F", genre = "Soul", bpm = 90)
        val all = listOf(last, inQueue, gameRip, stem, sameGenre, sameArtist) + sameMood

        val picked = autoplayCandidates(last, all, inQueue = setOf("t0", "q1"), limit = 20, rng = Random(1))
        val ids = picked.map { it.id }
        assertTrue(sameMood.all { it.id in ids })
        assertTrue("a1" in ids)
        assertTrue("g1" in ids)
        assertFalse("t0" in ids)
        assertFalse("q1" in ids)
        assertFalse(gameRip.id in ids)
        assertFalse(stem.id in ids)
        // Mood tier ranks ahead of artist tier, which ranks ahead of genre tier
        val lastMoodIdx = ids.indexOfLast { it.startsWith("m") }
        assertTrue(lastMoodIdx < ids.indexOf("a1"))
        assertTrue(ids.indexOf("a1") < ids.indexOf("g1"))
    }

    @Test
    fun autoplayCapsAtTwentySongs() {
        val last = Track("t0", "Seed", "Artist", "Album", genre = "Jazz", bpm = 85)
        val pool = (1..30).map { Track("j$it", "Jazz $it", "Artist $it", "Album", genre = "Jazz", bpm = 85) }
        val picked = autoplayCandidates(last, listOf(last) + pool, inQueue = setOf("t0"), limit = 20, rng = Random(2))
        assertEquals(20, picked.size)
    }

    @Test
    fun eqPresetsAndFormattingWorkForDefaultAndCustomBandCounts() {
        assertEquals(8, EQ_PRESETS.size)
        assertEquals(listOf(0, 0, 0, 0, 0), presetBands("Flat", DEFAULT_EQ_SPEC.centerHz))
        val bass = presetBands("Bass boost", DEFAULT_EQ_SPEC.centerHz)
        assertTrue(bass[0] > bass[2])
        val treble = presetBands("Treble boost", DEFAULT_EQ_SPEC.centerHz)
        assertTrue(treble[4] > treble[2])
        val tenBand = presetBands("Rock", listOf(31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000))
        assertEquals(10, tenBand.size)
        assertEquals("60Hz", formatHz(60))
        assertEquals("910Hz", formatHz(910))
        assertEquals("3.6kHz", formatHz(3600))
        assertEquals("14kHz", formatHz(14000))
    }

    @Test
    fun homeShortcutKeysStartWithLikedThenRecentListsThenMixesUpToEight() {
        val mixes = (1..6).map { Mix("m$it", "Mix $it", "mood", "Sub", listOf("t1")) }
        val recent = listOf("track:t1", "playlist:p1", "liked", "album:A|B")
        val keys = homeShortcutKeys(recent, mixes, limit = 8)
        assertEquals("liked", keys.first())
        assertEquals(8, keys.size)
        assertTrue("track:t1" !in keys)
        assertEquals(listOf("liked", "playlist:p1", "album:A|B", "mix:m1", "mix:m2", "mix:m3", "mix:m4", "mix:m5"), keys)
    }

    @Test
    fun sleepTimerSummaryFormatsRemainingAndEndOfTrack() {
        assertNull(sleepTimerSummary(0L, nowMs = 1_000_000L))
        assertEquals("End of track", sleepTimerSummary(-1L, nowMs = 1_000_000L))
        assertEquals("15 min left", sleepTimerSummary(1_000_000L + 15 * 60_000L, nowMs = 1_000_000L))
        assertEquals("< 1 min left", sleepTimerSummary(1_000_000L + 20_000L, nowMs = 1_000_000L))
    }
}
