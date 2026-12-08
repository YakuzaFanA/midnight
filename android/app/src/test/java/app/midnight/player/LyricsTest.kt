package app.midnight.player

import app.midnight.player.taste.LyricLine
import app.midnight.player.taste.Lyrics
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LyricsTest {
    @Test
    fun parsesSyncedLrcSortsTimestampsDropsMetadataAndAppliesOffset() {
        val raw = """
            [ar:Someone]
            [ti:Midnight]
            [al:After Hours]
            [offset:+500]
            [00:00.20]Opening breath
            [00:10.00][00:30.50]Chorus line
            [00:20.5]Verse line
            [00:40.123]Closing line
        """.trimIndent()

        val lyrics = Lyrics.parse(raw)
        assertTrue(lyrics.synced)
        assertEquals(
            listOf(
                LyricLine(0L, "Opening breath"),
                LyricLine(9_500L, "Chorus line"),
                LyricLine(20_000L, "Verse line"),
                LyricLine(30_000L, "Chorus line"),
                LyricLine(39_623L, "Closing line"),
            ),
            lyrics.lines,
        )
        assertEquals(
            "Opening breath\nChorus line\nVerse line\nChorus line\nClosing line",
            lyrics.plainText,
        )
    }

    @Test
    fun negativeOffsetShiftsTimestampsLater() {
        val raw = """
            [offset:-500]
            [00:01.00]First
            [00:02.00]Second
            [00:03.00]Third
        """.trimIndent()

        val lyrics = Lyrics.parse(raw)
        assertTrue(lyrics.synced)
        assertEquals(listOf(1_500L, 2_500L, 3_500L), lyrics.lines.map { it.timeMs })
    }

    @Test
    fun indexAtFollowsPositionForSyncedAndAlwaysNegativeOneForUnsynced() {
        val synced = Lyrics.parse(
            """
            [00:05.00]First line
            [00:12.00]Second line
            [00:25.00]Third line
            """.trimIndent(),
        )
        assertTrue(synced.synced)
        assertEquals(-1, synced.indexAt(0L))
        assertEquals(-1, synced.indexAt(4_999L))
        assertEquals(0, synced.indexAt(5_000L))
        assertEquals(0, synced.indexAt(11_999L))
        assertEquals(1, synced.indexAt(12_000L))
        assertEquals(2, synced.indexAt(25_000L))
        assertEquals(2, synced.indexAt(99_000L))

        val plain = Lyrics.parse(
            """
            [ar:Artist]

            First plain line
            Second plain line

            """.trimIndent(),
        )
        assertFalse(plain.synced)
        assertEquals(listOf(LyricLine(0L, "First plain line"), LyricLine(0L, "Second plain line")), plain.lines)
        assertEquals("First plain line\nSecond plain line", plain.plainText)
        assertEquals(-1, plain.indexAt(0L))
        assertEquals(-1, plain.indexAt(10_000L))
    }

    @Test
    fun fewerThanThreeTimedLinesAreTreatedAsUnsyncedPlainLyrics() {
        val raw = """
            [ar:Someone]
            [00:01.00]Timed one
            [00:02.00]Timed two
            Plain line one
            Plain line two
        """.trimIndent()

        val lyrics = Lyrics.parse(raw)
        assertFalse(lyrics.synced)
        assertEquals(listOf(LyricLine(0L, "Plain line one"), LyricLine(0L, "Plain line two")), lyrics.lines)
        assertEquals(-1, lyrics.indexAt(1_500L))
        assertEquals("Plain line one\nPlain line two", lyrics.plainText)
    }
}
