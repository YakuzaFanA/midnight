package app.midnight.player

import app.midnight.player.data.Play
import app.midnight.player.data.Track
import app.midnight.player.taste.Moods
import app.midnight.player.taste.Taste
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.ZoneId
import kotlin.random.Random

/** The tuning the desktop engine (engine/taste.py) has, matched on the phone. */
class DesktopTuningTest {
    private val utc: ZoneId = ZoneId.of("UTC")
    private val now = 1_760_000_000L

    private fun t(id: String, artist: String, genre: String = "Pop", bpm: Int? = 110, album: String = "") =
        Track(id = id, title = id, artist = artist, album = album, genre = genre, bpm = bpm)

    @Test
    fun aLikeOutranksAFewFullPlays() {
        val tracks = listOf(t("liked", "A"), t("played", "B"))
        val plays = List(3) { Play("played", now - 3600L * (it + 1), 180.0, 200.0) }
        val taste = Taste(tracks, plays, now, liked = setOf("liked"), zone = utc)
        // tanh(8 / 2) vs tanh(~3 / 2), as with a 5-star rating on the desktop
        assertTrue(taste.track.getValue("liked") > taste.track.getValue("played"))
        assertTrue(taste.track.getValue("liked") > 0.99)
    }

    @Test
    fun untaggedSongsSpreadByAlbum() {
        assertEquals("album:ocarina", Taste.spreadKey(t("x", "", album = "Ocarina (Disc 1)")))
        assertEquals("a", Taste.spreadKey(t("x", "A", album = "Whatever")))
        // A big untagged album can't fill a mix: it counts as one artist under the 20 % cap
        val tracks = List(20) { t("rip$it", "", album = "Big Rip") } + List(10) { t("s$it", "Artist $it") }
        val picked = Taste(tracks, emptyList(), now, zone = utc).pick(tracks, 10, Random(1), strictCap = true)
        assertTrue(picked.count { it.startsWith("rip") } <= 2)
    }

    @Test
    fun coldStartLeansOnTheLibrarysGenresAndTempo() {
        val common = List(12) { t("pop$it", "P$it", "Pop", 105) }
        val rare = t("rare", "R", "Polka", 200)
        val taste = Taste(common + rare, emptyList(), now, zone = utc)
        assertTrue(taste.coldStartBlend() == 1.0)
        assertTrue(taste.score(common[0]) > taste.score(rare))
        // At noon the default mood is energetic, so a fast song gets the tempo nudge (as on the desktop)
        assertTrue(taste.score(t("fastpop", "F", "Pop", 165), 12) > taste.score(common[0], 12) - 0.1)
        // With enough history the prior fades out
        val plays = List(25) { Play("pop${it % 12}", now - 7200L * (it + 1), 180.0, 200.0) }
        assertEquals(0.0, Taste(common + rare, plays, now, zone = utc).coldStartBlend(), 1e-9)
    }

    @Test
    fun shortListsStillKeepExploreSlots() {
        // 4 songs, 20 % explore -> 1 slot even though the step would land past the end
        val played = List(3) { t("p$it", "A$it", "Rock") }
        val fresh = t("new", "A0", "Rock")
        val plays = played.map { Play(it.id, now - 3600, 180.0, 200.0) }
        val picked = Taste(played + fresh, plays, now, zone = utc).pick(played + fresh, 4, Random(3))
        assertTrue("new" in picked)
    }

    @Test
    fun instrumentalCityPopIsNotALoveSong() {
        // The Rainbow Goblins: instrumental jazz fusion tagged City Pop, only narration for lyrics
        val goblins = Track("seven", "Seven Goblins", "Masayoshi Takanaka", "The Rainbow Goblins", "Jazz;Jazz Fusion;City Pop", bpm = 104)
        assertTrue(!Moods.inMood(goblins, "love_songs"))
        assertTrue(!Moods.inMood(goblins, "romance"))
        // Real love lyrics still make it one, and vocal City Pop is untouched
        assertTrue(Moods.inMood(goblins.copy(feeling = "love"), "love_songs"))
        assertTrue(Moods.inMood(Track("plastic", "Plastic Love", "Mariya Takeuchi", "Variety", "City Pop", bpm = 100), "love_songs"))
    }
}
