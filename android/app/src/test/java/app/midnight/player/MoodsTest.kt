package app.midnight.player

import app.midnight.player.data.Track
import app.midnight.player.taste.Moods
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class MoodsTest {
    @Test
    fun lyricFeelingRejectsTooShortOrMostlyNonAsciiLyrics() {
        val sevenLines = (1..7).joinToString("\n") { "I cry alone and miss you goodbye" }
        assertNull(Moods.lyricFeeling(sevenLines))

        val nonAscii = (1..10).joinToString("\n") { "夜空に星が輝く静かな夜に涙がこぼれる" }
        assertNull(Moods.lyricFeeling(nonAscii))
    }

    @Test
    fun lyricFeelingDetectsHeartbreakLoveNeutralAndThresholds() {
        val heartbreak = """
            [00:01.00]I cry in the dark
            [00:05.00]You said goodbye today
            [00:09.00]I still miss you so
            [00:13.00]Sitting here all alone
            [00:17.00]The rain falls on the street
            [00:21.00]Cars pass the window
            [00:25.00]Lights fade to grey
            [00:29.00]Clock ticks away
        """.trimIndent()
        assertEquals("heartbreak", Moods.lyricFeeling(heartbreak))

        val love = """
            I love you more each day
            Give me one sweet kiss
            Stay with me forever
            You are my baby tonight
            Walking under warm skies
            Hearing soft waves crash
            Tracing shadows in sand
            Watching daylight fade
        """.trimIndent()
        assertEquals("love", Moods.lyricFeeling(love))

        // 10 lines with only 3 cue lines meets 15% but fails the >= 4 cue-lines minimum
        val threeCues = listOf(
            "I cry tonight",
            "Say goodbye now",
            "I miss you still",
        ) + List(7) { "Ordinary line number $it" }
        assertEquals("neutral", Moods.lyricFeeling(threeCues.joinToString("\n")))

        // 30 lines with 4 cue lines (13.3%) fails the 15% threshold; 5 cue lines (16.7%) passes
        val fourOfThirty = List(4) { "I cry tonight" } + List(26) { "Plain line $it" }
        assertEquals("neutral", Moods.lyricFeeling(fourOfThirty.joinToString("\n")))
        val fiveOfThirty = List(5) { "I cry tonight" } + List(25) { "Plain line $it" }
        assertEquals("heartbreak", Moods.lyricFeeling(fiveOfThirty.joinToString("\n")))
    }

    @Test
    fun trackGenresSplitsNormalizesAndAppliesAliases() {
        assertEquals(
            listOf("hip hop", "electronic", "r&b", "soul"),
            Moods.trackGenres("Hip-Hop; Électronique, R&B / Soul; hip-hop"),
        )
        assertEquals(emptyList<String>(), Moods.trackGenres("   "))
        assertEquals(emptyList<String>(), Moods.trackGenres(null))
    }

    @Test
    fun scoreAndInMoodFollowHeartbreakLoveAndBpmRangeRules() {
        val upbeatSadFeeling = track(genre = "Metal", bpm = 160, feeling = "heartbreak")
        assertEquals(1.0, Moods.score(upbeatSadFeeling, "heartbreak"), 1e-6)
        assertTrue(Moods.inMood(upbeatSadFeeling, "heartbreak"))

        val sadGenreLoveFeeling = track(genre = "Sad", bpm = 70, feeling = "love")
        assertEquals(0.0, Moods.score(sadGenreLoveFeeling, "heartbreak"), 1e-6)
        assertFalse(Moods.inMood(sadGenreLoveFeeling, "heartbreak"))

        val loveSongInRange = track(genre = "Pop", bpm = 120, feeling = "love")
        assertEquals(1.0, Moods.score(loveSongInRange, "love_songs"), 1e-6)
        assertTrue(Moods.inMood(loveSongInRange, "love_songs"))

        val loveSongTooFast = track(genre = "Pop", bpm = 140, feeling = "love")
        assertEquals(0.0, Moods.score(loveSongTooFast, "love_songs"), 1e-6)
        assertEquals(0.0, Moods.score(upbeatSadFeeling, "love_songs"), 1e-6)

        val rockTooSlow = track(genre = "Rock", bpm = 90)
        assertEquals(0.0, Moods.score(rockTooSlow, "energetic"), 1e-6)
        assertFalse(Moods.inMood(rockTooSlow, "energetic"))

        val rockNoBpm = track(genre = "Rock", bpm = null)
        assertEquals(0.6, Moods.score(rockNoBpm, "energetic"), 1e-6)
        assertTrue(Moods.inMood(rockNoBpm, "energetic"))
    }

    @Test
    fun energeticAcceptsFastNonMatchingSongsUnlessSoftTitleSoftGenreOrHeartbreak() {
        val fastUnmatched = track(title = "Highway Run", genre = "Country", bpm = 125)
        assertEquals(1.0, Moods.score(fastUnmatched, "energetic"), 1e-6)
        assertTrue(Moods.inMood(fastUnmatched, "energetic"))

        val justUnderThreshold = track(title = "Highway Run", genre = "Country", bpm = 124)
        assertEquals(0.4, Moods.score(justUnderThreshold, "energetic"), 1e-6)
        assertFalse(Moods.inMood(justUnderThreshold, "energetic"))

        for (softGenre in listOf("Acoustic", "Folk", "Jazz", "Ballad", "Ambient")) {
            val soft = track(title = "Fast Breeze", genre = softGenre, bpm = 140)
            assertEquals(0.4, Moods.score(soft, "energetic"), 1e-6)
            assertFalse(Moods.inMood(soft, "energetic"))
        }

        for (softTitle in listOf("Storm Acoustic", "Midnight Ballad", "Grand Piano", "Live Unplugged")) {
            val softTitled = track(title = softTitle, genre = "Rock", bpm = 140)
            assertEquals(0.0, Moods.score(softTitled, "energetic"), 1e-6)
            assertFalse(Moods.inMood(softTitled, "energetic"))
        }

        val fastHeartbreak = track(title = "Runaway", genre = "Country", bpm = 140, feeling = "heartbreak")
        assertEquals(0.4, Moods.score(fastHeartbreak, "energetic"), 1e-6)
        assertFalse(Moods.inMood(fastHeartbreak, "energetic"))
    }

    private fun track(
        id: String = "t1",
        title: String = "Track",
        artist: String = "Artist",
        genre: String = "",
        bpm: Int? = null,
        feeling: String? = null,
    ) = Track(
        id = id,
        title = title,
        artist = artist,
        album = "Album",
        genre = genre,
        bpm = bpm,
        feeling = feeling,
    )
}

class DesktopRuleUpdatesTest {
    private fun t(id: String, title: String = "Song", genre: String = "", bpm: Int? = null, feeling: String? = null) =
        app.midnight.player.data.Track(id, title, "Artist", "Album", genre, bpm = bpm, feeling = feeling)

    @org.junit.Test
    fun gameRipsAndStemsStayOutOfMadeLists() {
        val rip = t("content://x/tree/primary%3AMusic/document/primary%3AMusic%2FOcarina%20of%20Time%20(game%20rip)%2F01%20Title.flac")
        val dungeon = t("content://x/document/a.flac", genre = "Dungeons")
        val undertale = t("content://x/document/primary%3AMusic%2FUndertale%2FHome.flac", genre = "Soundtrack")
        val stem = t("content://x/document/primary%3AMusic%2FSong_model_bs_(Vocals).flac")
        org.junit.Assert.assertTrue(app.midnight.player.taste.Moods.isGameRip(rip))
        org.junit.Assert.assertTrue(app.midnight.player.taste.Moods.isGameRip(dungeon))
        org.junit.Assert.assertFalse(app.midnight.player.taste.Moods.isGameRip(undertale))
        org.junit.Assert.assertTrue(app.midnight.player.taste.Moods.isStem(stem))
        val taste = app.midnight.player.taste.Taste(listOf(rip, dungeon, undertale, stem), emptyList(), 1_760_000_000L)
        org.junit.Assert.assertEquals(listOf(undertale.id), taste.tracks.map { it.id })
    }

    @org.junit.Test
    fun loveSongsNeedLoveInTheWordsAndNoRap() {
        val m = app.midnight.player.taste.Moods
        org.junit.Assert.assertFalse(m.inMood(t("a", genre = "R&B", bpm = 90, feeling = "neutral"), "love_songs"))
        org.junit.Assert.assertFalse(m.inMood(t("b", genre = "R&B; Rap", bpm = 90), "romance"))
        org.junit.Assert.assertTrue(m.inMood(t("c", genre = "Pop", bpm = 90, feeling = "love"), "love_songs"))
        org.junit.Assert.assertTrue(m.inMood(t("d", title = "Crying alone", genre = "Pop"), "heartbreak"))
        org.junit.Assert.assertFalse(m.inMood(t("e", title = "Run (Acoustic)", genre = "", bpm = 140), "energetic"))
        org.junit.Assert.assertTrue(m.inMood(t("f", title = "Run", genre = "", bpm = 140), "energetic"))
    }
}
