package app.midnight.player

import app.midnight.player.net.Online
import app.midnight.player.net.Online.Candidate
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Test

class LyricsMatchTest {
    @Test
    fun closestWithinTwoSecondsWins() {
        val results = listOf(
            Candidate(200.0, "Single", synced = null, plain = "plain only"),
            Candidate(198.0, "Album", synced = "[00:01.00]two seconds early"),
            Candidate(201.5, "Album", synced = "[00:01.00]one point five late"),
            Candidate(199.5, "Other", synced = "[00:01.00]closest"),
            Candidate(202.0, "Album", synced = "[00:01.00]two seconds late"),
        )

        val chosen = Online.chooseSynced(results, durationSec = 200L, album = "Album")
        assertEquals("[00:01.00]closest", chosen?.synced)
    }

    @Test
    fun threeSecondsOffIsRejected() {
        val far = listOf(
            Candidate(197.0, "Album", synced = "[00:01.00]3s short"),
            Candidate(203.0, "Album", synced = "[00:01.00]3s long"),
            Candidate(202.1, "Album", synced = "[00:01.00]just over 2s"),
        )
        assertNull(Online.chooseSynced(far, durationSec = 200L, album = "Album"))

        val edge = listOf(Candidate(202.0, "Album", synced = "[00:01.00]exactly 2s"))
        assertEquals("[00:01.00]exactly 2s", Online.chooseSynced(edge, durationSec = 200L, album = "Album")?.synced)
    }

    @Test
    fun unknownDurationReturnsNull() {
        val results = listOf(
            Candidate(200.0, "Album", synced = "[00:01.00]line"),
            Candidate(0.0, "Album", synced = "[00:01.00]missing duration"),
        )
        assertNull(Online.chooseSynced(results, durationSec = 0L, album = "Album"))
        assertNull(Online.chooseSynced(results, durationSec = -5L, album = "Album"))
        assertNull(Online.chooseSynced(listOf(Candidate(0.0, "Album", synced = "[00:01.00]no dur")), durationSec = 1L, album = "Album"))
    }

    @Test
    fun albumTieBreakUsesNormalizedAlbum() {
        val tied = listOf(
            Candidate(199.0, "Greatest Hits", synced = "[00:01.00]compilation"),
            Candidate(201.0, "After Hours [Remastered]", synced = "[00:01.00]album match"),
        )
        val chosen = Online.chooseSynced(tied, durationSec = 200L, album = "After Hours (Deluxe)")
        assertEquals("[00:01.00]album match", chosen?.synced)

        // Symmetric decimal deltas around 128s should still tie-break by album despite float noise
        val decimalTied = listOf(
            Candidate(129.2, "Other", synced = "[00:01.00]other"),
            Candidate(126.8, "After Hours", synced = "[00:01.00]matched"),
        )
        assertEquals("[00:01.00]matched", Online.chooseSynced(decimalTied, durationSec = 128L, album = "After Hours")?.synced)

        // Closer duration beats album match when not tied
        val closerWins = listOf(
            Candidate(200.2, "Other Album", synced = "[00:01.00]closer"),
            Candidate(201.0, "After Hours", synced = "[00:01.00]matching album"),
        )
        assertEquals("[00:01.00]closer", Online.chooseSynced(closerWins, durationSec = 200L, album = "After Hours")?.synced)

        // Blank track album should not match empty candidate album
        val blankAlbum = listOf(
            Candidate(199.0, "Some Album", synced = "[00:01.00]first"),
            Candidate(201.0, "", synced = "[00:01.00]second"),
        )
        assertEquals("[00:01.00]first", Online.chooseSynced(blankAlbum, durationSec = 200L, album = "")?.synced)
    }

    @Test
    fun exactLyricsDropsFarSyncedAndKeepsPlain() {
        val farWithPlain = JSONObject()
            .put("duration", 203.0)
            .put("syncedLyrics", "[00:05.00]Radio edit")
            .put("plainLyrics", "Plain lyrics text")
            .put("instrumental", false)
        val plainOnly = Online.exactLyrics(farWithPlain, durationSec = 200L)
        assertNull(plainOnly?.synced)
        assertEquals("Plain lyrics text", plainOnly?.plain)
        assertFalse(plainOnly?.instrumental ?: true)

        val farSyncedOnly = JSONObject()
            .put("duration", 190.0)
            .put("syncedLyrics", "[00:05.00]Live version")
            .put("plainLyrics", JSONObject.NULL)
            .put("instrumental", false)
        assertNull(Online.exactLyrics(farSyncedOnly, durationSec = 200L))

        val closeEnough = JSONObject()
            .put("duration", 201.5)
            .put("syncedLyrics", "[00:05.00]Album version")
            .put("plainLyrics", "Album version")
        assertEquals("[00:05.00]Album version", Online.exactLyrics(closeEnough, durationSec = 200L)?.synced)

        // When either duration is unknown, /api/get synced lyrics are kept
        assertEquals("[00:05.00]Radio edit", Online.exactLyrics(farWithPlain, durationSec = 0L)?.synced)
        val noJsonDuration = JSONObject().put("syncedLyrics", "[00:05.00]No duration field")
        assertEquals("[00:05.00]No duration field", Online.exactLyrics(noJsonDuration, durationSec = 200L)?.synced)
    }

    @Test
    fun searchCandidatesParsesJsonAndHandlesNulls() {
        val array = JSONArray()
            .put(JSONObject().put("duration", 205.0).put("albumName", "Live").put("syncedLyrics", "[00:01.00]live"))
            .put(JSONObject().put("duration", 200.0).put("albumName", JSONObject.NULL).put("syncedLyrics", JSONObject.NULL).put("plainLyrics", "plain"))
            .put(JSONObject().put("duration", 199.0).put("albumName", "Studio (Deluxe)").put("syncedLyrics", "[00:01.00]studio"))

        val candidates = Online.searchCandidates(array)
        val chosen = Online.chooseSynced(candidates, durationSec = 200L, album = "Studio")
        assertEquals("[00:01.00]studio", chosen?.synced)
        assertEquals("Studio (Deluxe)", chosen?.album)
    }
}
