package app.midnight.player

import app.midnight.player.data.Track
import app.midnight.player.data.matchMoved
import org.junit.Assert.assertEquals
import org.junit.Test

class RemapTest {
    private fun t(id: String, title: String = "Song", artist: String = "Artist", album: String = "Album", size: Long = 5000, dur: Long = 200_000) =
        Track(id = id, title = title, artist = artist, album = album, durationMs = dur, size = size)

    @Test fun movedSongIsMatched() {
        val m = matchMoved(listOf(t("old")), listOf(t("new", title = " SONG ", artist = "artist", dur = 200_900)))
        assertEquals(mapOf("old" to "new"), m)
    }

    @Test fun differentSizeIsNotMatched() {
        assertEquals(emptyMap<String, String>(), matchMoved(listOf(t("old")), listOf(t("new", size = 5001))))
    }

    @Test fun differentDurationIsNotMatched() {
        assertEquals(emptyMap<String, String>(), matchMoved(listOf(t("old")), listOf(t("new", dur = 203_000))))
    }

    @Test fun sameTitleDifferentArtistIsNotMatched() {
        assertEquals(emptyMap<String, String>(), matchMoved(listOf(t("old")), listOf(t("new", artist = "Someone Else"))))
    }

    @Test fun albumBreaksTieBetweenCandidates() {
        val m = matchMoved(listOf(t("old", album = "B")), listOf(t("n1", album = "A"), t("n2", album = "B")))
        assertEquals(mapOf("old" to "n2"), m)
    }

    @Test fun ambiguousDuplicatesAreSkipped() {
        assertEquals(emptyMap<String, String>(), matchMoved(listOf(t("old")), listOf(t("n1"), t("n2"))))
    }

    @Test fun oneToOneIsGuaranteed() {
        // two old copies, one new file: neither may claim it
        assertEquals(emptyMap<String, String>(), matchMoved(listOf(t("o1"), t("o2")), listOf(t("n1"))))
        // two old copies, two new copies: ambiguous, skipped
        assertEquals(emptyMap<String, String>(), matchMoved(listOf(t("o1"), t("o2")), listOf(t("n1"), t("n2"))))
        // two old copies on different albums, two new ones: matched by album, one-to-one
        val m = matchMoved(listOf(t("o1", album = "A"), t("o2", album = "B")), listOf(t("n1", album = "A"), t("n2", album = "B")))
        assertEquals(mapOf("o1" to "n1", "o2" to "n2"), m)
        assertEquals(m.values.toSet().size, m.size)
    }
}
