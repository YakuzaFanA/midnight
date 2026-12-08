package app.midnight.player

import app.midnight.player.data.Play
import app.midnight.player.data.Track
import app.midnight.player.taste.Mixes
import app.midnight.player.taste.Taste
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.ZoneId
import kotlin.random.Random

class TasteMixesTest {
    private val utc: ZoneId = ZoneId.of("UTC")
    private val nowSeconds = 1_760_000_000L

    @Test
    fun tasteFiltersSubTwoSecondPlaysComputesPlayWeightsAndTrackAffinity() {
        assertEquals(2.0, Taste.MIN_PLAY_SECONDS, 1e-9)
        assertEquals(-1.0, Taste.playWeight(5.0, 200.0), 1e-9)
        assertEquals(-0.5, Taste.playWeight(15.0, 200.0), 1e-9)
        assertEquals(0.4, Taste.playWeight(100.0, 200.0), 1e-9)
        assertEquals(1.0, Taste.playWeight(160.0, 200.0), 1e-9)
        assertEquals(0.0, Taste.playWeight(10.0, 0.0), 1e-9)

        val tracks = listOf(
            track("loved", "A1", "Rock", 130),
            track("skipped", "A2", "Rock", 130),
            track("tapped", "A3", "Rock", 130),
            track("likedOnly", "A4", "Rock", 130),
        )
        val plays = listOf(
            Play("loved", nowSeconds - 3600, listened = 180.0, duration = 200.0),
            Play("skipped", nowSeconds - 1800, listened = 4.0, duration = 200.0),
            Play("tapped", nowSeconds - 900, listened = 1.99, duration = 200.0),
            // Exactly 2 s is kept, and counts as an early skip
            Play("skipped", nowSeconds - 600, listened = 2.0, duration = 200.0),
        )
        val taste = Taste(tracks, plays, nowSeconds, liked = setOf("likedOnly"), zone = utc)

        assertEquals(3, taste.plays.size)
        assertTrue(taste.plays.all { it.listened >= Taste.MIN_PLAY_SECONDS })
        assertTrue((taste.track["loved"] ?: 0.0) > 0.0)
        assertTrue((taste.track["skipped"] ?: 0.0) < 0.0)
        assertNull(taste.track["tapped"])
        assertTrue((taste.track["likedOnly"] ?: 0.0) > 0.0)
    }

    @Test
    fun pickEnforcesArtistCapAndStrictCapNeverOverflows() {
        val diversePool = (1..6).flatMap { a ->
            (1..4).map { s -> track("r_${a}_$s", "Rock Artist $a", "Rock", 140) }
        }
        val taste = Taste(diversePool, emptyList(), nowSeconds, zone = utc)

        val picked = taste.pick(diversePool, size = 20, rng = Random(42), hour = 14, strictCap = true)
        assertEquals(20, picked.size)
        val byId = taste.byId
        val counts = picked.groupingBy { byId.getValue(it).artistName }.eachCount()
        assertTrue(counts.values.all { it <= 4 }) // 20% of 20 = 4

        val sameArtistTen = (1..10).map { track("solo_$it", "Solo Artist", "Rock", 140) }
        val soloTaste = Taste(sameArtistTen, emptyList(), nowSeconds, zone = utc)
        val strictTen = soloTaste.pick(sameArtistTen, size = 10, rng = Random(7), strictCap = true)
        assertEquals(2, strictTen.size)
        val looseTen = soloTaste.pick(sameArtistTen, size = 10, rng = Random(7), strictCap = false)
        assertEquals(10, looseTen.size)

        // Strict cap is at least 2 even when 20% of target size is below 2
        val sameArtistFive = sameArtistTen.take(5)
        val strictSix = soloTaste.pick(sameArtistFive, size = 6, rng = Random(7), strictCap = true)
        assertEquals(2, strictSix.size)
    }

    @Test
    fun onRepeatIgnoresShortAndOldPlaysAndRanksByPositiveWeight() {
        val plays = listOf(
            Play("tooShort", nowSeconds - 100, listened = 1.9, duration = 200.0),
            Play("tooOld", nowSeconds - (30 * 86_400L + 1), listened = 200.0, duration = 200.0),
            Play("skippedOnly", nowSeconds - 200, listened = 5.0, duration = 200.0),
            Play("top", nowSeconds - 300, listened = 190.0, duration = 200.0),
            Play("top", nowSeconds - 400, listened = 190.0, duration = 200.0),
            Play("second", nowSeconds - 30 * 86_400L, listened = 190.0, duration = 200.0),
            Play("third", nowSeconds - 500, listened = 60.0, duration = 200.0),
        )

        val repeat = Mixes.onRepeat(plays, nowSeconds, size = 2, byId = emptyMap())
        assertEquals(listOf("top", "second"), repeat)
    }

    @Test
    fun mixesBuildCreatesMoodDailyRepeatDiscoverAndIsDeterministic() {
        val library = buildSyntheticLibrary()
        val plays = listOf(
            // 5 repeated Rock tracks so On Repeat has >= 5 songs and Rock artists/genre are liked
            Play("rock_1_1", nowSeconds - 100, 190.0, 200.0),
            Play("rock_1_1", nowSeconds - 400, 190.0, 200.0),
            Play("rock_2_1", nowSeconds - 700, 190.0, 200.0),
            Play("rock_3_1", nowSeconds - 1000, 190.0, 200.0),
            Play("rock_4_1", nowSeconds - 1300, 190.0, 200.0),
            Play("rock_5_1", nowSeconds - 1600, 190.0, 200.0),
            // Seed positive affinity for Pop, Electronic, and Jazz so >3 genres are eligible for Daily Mixes
            Play("pop_1_1", nowSeconds - 2000, 190.0, 200.0),
            Play("elec_1_1", nowSeconds - 2400, 190.0, 200.0),
            Play("jazz_1_1", nowSeconds - 2800, 190.0, 200.0),
        )
        val taste = Taste(library, plays, nowSeconds, zone = utc)

        val mixes = Mixes.build(taste, seed = 20_415L, hour = 14)
        val repeated = Mixes.build(taste, seed = 20_415L, hour = 14)
        assertEquals(mixes, repeated)

        val moodMixes = mixes.filter { it.kind == "mood" }
        assertTrue(moodMixes.all { it.trackIds.size >= 5 })
        val heartbreak = moodMixes.first { it.mood == "heartbreak" }
        assertEquals("Heartbreak Mix", heartbreak.name)
        assertEquals("Late Night", app.midnight.player.taste.Moods.label("late_night"))
        val loveMix = moodMixes.first { it.mood == "love_songs" }
        assertEquals("Love Songs Mix", loveMix.name)

        val dailyMixes = mixes.filter { it.kind == "daily" }
        assertEquals(3, dailyMixes.size)
        assertEquals(listOf("Daily Mix 1", "Daily Mix 2", "Daily Mix 3"), dailyMixes.map { it.name })
        for (i in dailyMixes.indices) {
            val dm = dailyMixes[i]
            assertTrue(dm.trackIds.size >= 5)
            val artists = dm.trackIds.map { taste.byId.getValue(it).artistName }.groupingBy { it }.eachCount()
            assertTrue(artists.size >= 4)
            val maxAllowed = maxOf(2, (dm.trackIds.size * 0.2).toInt())
            assertTrue(artists.values.all { it <= maxAllowed })
            for (j in 0 until i) {
                val earlier = dailyMixes[j].trackIds.toSet()
                val shared = dm.trackIds.count { it in earlier }
                assertTrue(shared <= dm.trackIds.size * 0.5)
            }
        }

        val onRepeat = mixes.first { it.kind == "repeat" }
        assertEquals("On Repeat", onRepeat.name)
        assertTrue(onRepeat.trackIds.size >= 5)

        val discover = mixes.first { it.kind == "discover" }
        assertEquals("Discover", discover.name)
        assertTrue(discover.trackIds.size >= 5)
        assertTrue(discover.trackIds.all { it !in taste.track })
    }

    @Test
    fun dailyMixesDropOverlappingGenreCandidates() {
        val shared = (1..4).flatMap { a ->
            (1..2).map { s -> track("shared_${a}_$s", "Shared Artist $a", "Rock; Indie", 130) }
        }
        val extraRock = (5..6).flatMap { a ->
            (1..2).map { s -> track("rock_${a}_$s", "Rock Artist $a", "Rock", 130) }
        }
        val extraIndie = listOf(track("indie_extra", "Indie Extra", "Indie", 115))
        val taste = Taste(shared + extraRock + extraIndie, emptyList(), nowSeconds, zone = utc)

        val daily = Mixes.build(taste, seed = 123L, hour = 10).filter { it.kind == "daily" }
        // Rock takes all 12 Rock tracks; Indie's 9 tracks share 8/9 (> 50%) with Rock so it is dropped
        assertEquals(1, daily.size)
        assertEquals("Daily Mix 1", daily.single().name)
    }

    private fun buildSyntheticLibrary(): List<Track> {
        val out = mutableListOf<Track>()
        for (a in 1..6) for (s in 1..4) out += track("rock_${a}_$s", "Rock Artist $a", "Rock", 140)
        for (a in 1..5) for (s in 1..4) out += track("pop_${a}_$s", "Pop Artist $a", "Pop", 108)
        for (a in 1..5) for (s in 1..4) out += track("elec_${a}_$s", "Elec Artist $a", "Electronic", 128)
        for (a in 1..5) for (s in 1..4) out += track("jazz_${a}_$s", "Jazz Artist $a", "Jazz", 85)
        for (a in 1..6) out += track("sad_$a", "Sad Artist $a", "Ballad", 72, feeling = "heartbreak")
        for (a in 1..6) out += track("love_$a", "Love Artist $a", "R&B", 86, feeling = "love")
        return out
    }

    @Test
    fun copiesOfOneSongAppearOnceAndANewSeedGivesNewMixes() {
        val utc = ZoneId.of("UTC")
        val nowSeconds = 1_763_000_000L
        val base = buildSyntheticLibrary()
        // A second copy of every song (another file of the same song, e.g. MP3 and FLAC, with a "(Remastered)" note)
        val copies = base.map { it.copy(id = it.id + "_flac", title = it.title + " (Remastered)") }
        val plays = base.take(12).map { Play(it.id, nowSeconds - 3600, 190.0, 200.0) } +
            copies.take(12).map { Play(it.id, nowSeconds - 7200, 190.0, 200.0) }
        val taste = Taste(base + copies, plays, nowSeconds, zone = utc)
        val byId = taste.byId

        val mixes = Mixes.build(taste, seed = 1L, hour = 20)
        for (m in mixes) {
            val songs = m.trackIds.map { Taste.songKey(byId.getValue(it)) }
            assertEquals("${m.name} has a song twice", songs.size, songs.toSet().size)
        }
        val other = Mixes.build(taste, seed = 2L, hour = 20)
        assertTrue(mixes.filter { it.kind == "daily" }.map { it.trackIds } != other.filter { it.kind == "daily" }.map { it.trackIds })
    }

    @Test
    fun smartShuffleNeverSuggestsAnotherFileOfASongInTheList() {
        val base = buildSyntheticLibrary()
        val copies = base.map { it.copy(id = it.id + "_flac", title = it.title + " (Remastered)") }
        val taste = Taste(base + copies, emptyList(), 1_763_000_000L, zone = ZoneId.of("UTC"))
        val list = base.filter { it.genre == "Rock" }.take(8).map { it.id }   // two Rock artists; the other four can be suggested

        val suggested = app.midnight.player.taste.SmartShuffle.candidates(taste, list).map { it.id }.toSet()
        assertTrue(suggested.isNotEmpty())
        assertTrue(list.none { it + "_flac" in suggested })
    }

    @Test
    fun playlistSuggestionsFitTheListAndFillAnEmptyOne() {
        val taste = Taste(buildSyntheticLibrary(), emptyList(), 1_763_000_000L, zone = ZoneId.of("UTC"))
        val list = taste.tracks.filter { it.genre == "Jazz" }.take(4).map { it.id }

        val picks = app.midnight.player.taste.PlaylistSuggestions.suggest(taste, list, 10, seed = 1L, hour = 12)
        assertEquals(10, picks.size)
        assertTrue(picks.none { it in list })
        assertTrue(picks.all { taste.byId.getValue(it).genre == "Jazz" })   // 16 other Jazz songs fit, so all 10 are Jazz
        assertEquals(10, app.midnight.player.taste.PlaylistSuggestions.suggest(taste, emptyList(), 10, seed = 1L, hour = 12).size)
    }

    @Test
    fun reopeningTheAppChangesTheSongsInTheDailyMixesNotJustTheirOrder() {
        // Like a real phone library: about 35 songs per genre (so a 30-song mix could take nearly all of them), a third played
        val now = 1_763_000_000L
        val genres = listOf("Pop", "Rock", "R&B", "Hip Hop", "Indie", "Electronic")
        val songs = genres.flatMap { g -> (1..5).flatMap { a -> (1..7).map { s -> track("${g}_${a}_$s", "$g Artist $a", g, 90 + 5 * a) } } }
        val rng = Random(7)
        val plays = songs.filter { rng.nextInt(3) == 0 }.flatMap { t ->
            (1..1 + rng.nextInt(6)).map { i -> Play(t.id, now - i * 3_600L - rng.nextInt(86_400), 190.0, 200.0) }
        }
        val taste = Taste(songs, plays, now, zone = ZoneId.of("UTC"))

        val first = Mixes.build(taste, seed = 1L, hour = 20).filter { it.kind == "daily" }
        val second = Mixes.build(taste, seed = 2L, hour = 20).filter { it.kind == "daily" }
        assertTrue(first.isNotEmpty())
        val shared = first.zip(second).map { (a, b) -> a.trackIds.toSet().intersect(b.trackIds.toSet()).size.toDouble() / a.trackIds.size }
        assertTrue("Daily Mixes kept ${shared.map { (it * 100).toInt() }}% of their songs", shared.average() < 0.8)
        // and Daily Mix 1 is not always built around the same top genre or artist
        val leads = (1L..6L).map { s ->
            Mixes.build(taste, seed = s, hour = 20).first { it.kind == "daily" }.trackIds
                .groupingBy { taste.byId.getValue(it).genre }.eachCount().maxBy { it.value }.key
        }
        assertTrue("Daily Mix 1 always led by $leads", leads.toSet().size > 1)
    }

    @Test
    fun dailyMixesBringSongsYouHaveNotPlayedNextToYourFavourites() {
        // Half of every artist's songs played a lot, the other half never played
        val now = 1_763_000_000L
        val songs = listOf("City Pop", "Funk", "R&B").flatMap { g -> (1..4).flatMap { a -> (1..10).map { s -> track("${g}_${a}_$s", "$g Artist $a", g, 100) } } }
        val plays = songs.filter { it.id.substringAfterLast('_').toInt() <= 5 }
            .flatMap { t -> (1..5).map { i -> Play(t.id, now - i * 7_200L - t.id.hashCode().mod(3_600), 190.0, 200.0) } }
        val taste = Taste(songs, plays, now, zone = ZoneId.of("UTC"))
        val played = plays.map { it.trackId }.toSet()

        val daily = Mixes.build(taste, seed = 3L, hour = 20).filter { it.kind == "daily" }
        assertTrue(daily.isNotEmpty())
        for (m in daily) {
            val newShare = m.trackIds.count { it !in played }.toDouble() / m.trackIds.size
            assertTrue("${m.name} is ${(newShare * 100).toInt()}% new songs", newShare >= 0.3)
            assertTrue("${m.name} is only new songs", newShare < 0.7)
        }
    }

    @Test
    fun songKeyMatchesCopiesTaggedDifferently() {
        fun key(title: String, artist: String) = Taste.songKey(Track("x", title, artist, "Album"))
        val plain = key("Gatsby Woman", "Kingo Hamada")
        assertEquals(plain, key("Gatsby Woman - 2020 Remaster", "Kingo Hamada"))
        assertEquals(plain, key("Gatsby Woman (2020 Remaster)", "Kingo Hamada & Band"))
        assertEquals(plain, key("Gatsby Woman", "Kingo Hamada feat. Someone"))
        assertEquals(plain, key("Gatsby Woman", "Kingo Hamada, Someone"))
        assertTrue(plain != key("Gatsby Woman - Live", "Kingo Hamada"))   // only remaster endings are dropped
    }

    private fun track(
        id: String,
        artist: String,
        genre: String,
        bpm: Int,
        feeling: String? = null,
    ) = Track(
        id = id,
        title = "Song $id",
        artist = artist,
        album = "Album",
        genre = genre,
        durationMs = 200_000L,
        bpm = bpm,
        feeling = feeling,
    )
}
