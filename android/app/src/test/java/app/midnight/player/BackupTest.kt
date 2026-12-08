package app.midnight.player

import app.midnight.player.data.Backup
import app.midnight.player.data.BackupException
import app.midnight.player.data.Play
import app.midnight.player.data.Playlist
import app.midnight.player.data.Settings
import app.midnight.player.data.Track
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class BackupTest {
    private fun t(id: String, title: String, artist: String = "Artist", dur: Long = 200_000, size: Long = 5_000_000) =
        Track(id = id, title = title, artist = artist, album = "Album", durationMs = dur, size = size)

    private val enc: (ByteArray) -> String = { java.util.Base64.getEncoder().encodeToString(it) }
    private val dec: (String) -> ByteArray? = { java.util.Base64.getDecoder().decode(it) }

    private val oldTracks = listOf(t("old/1", "One"), t("old/2", "Two", dur = 180_000, size = 4_000_000), t("old/3", "Three"))
    private val settings = Settings(crossfadeSec = 4, eqEnabled = true, eqBands = listOf(100, -200), eqPreset = "Rock")

    private fun backup() = Backup.build(
        oldTracks, liked = listOf("old/2", "old/1"),
        playlists = listOf(Playlist("p1", "Road", listOf("old/1", "old/3"), cover = "c.jpg")),
        plays = listOf(Play("old/1", 1000, 120.0, 200.0), Play("old/2", 2000, 90.0, 180.0)),
        recent = listOf("playlist:p1", "track:old/2"), lyricOffsets = mapOf("old/1" to 300L), settings = settings,
        readCover = { byteArrayOf(1, 2, 3) }, encode = enc,
    )

    @Test fun roundTripOnSamePhone() {
        val data = Backup.parse(backup())
        assertEquals(listOf("old/2", "old/1"), data.liked)
        assertEquals(listOf("old/1", "old/3"), data.playlists.single().trackIds)
        assertTrue(data.playlists.single().coverBase64 != null)
        assertEquals(2, data.plays.size)
        assertEquals(mapOf("old/1" to 300L), data.lyricOffsets)
        assertEquals(settings, data.settings)
        assertEquals(setOf("old/1", "old/2", "old/3"), data.songs.keys)
        val r = Backup.merge(data, oldTracks, emptyList(), emptyList(), emptyList(), emptyList(), emptyMap(), { "saved.jpg" }, dec)
        assertEquals(listOf("old/2", "old/1"), r.liked)
        assertEquals(Playlist("p1", "Road", listOf("old/1", "old/3"), "saved.jpg"), r.playlists.single())
        assertEquals(0, r.skippedSongs)
        assertEquals(listOf("playlist:p1", "track:old/2"), r.recent)
    }

    @Test fun idsAreRemappedByFingerprint() {
        val newTracks = listOf(
            t("new/a", "ONE", artist = "artist", dur = 200_900), // case and a short length drift still match
            t("new/b", "Two", dur = 180_000, size = 4_000_000),
            t("new/c", "Three", size = 1), // different file size: not the same song
        )
        val r = Backup.merge(Backup.parse(backup()), newTracks, emptyList(), emptyList(), emptyList(), emptyList(), emptyMap(), { null }, dec)
        assertEquals(listOf("new/b", "new/a"), r.liked)
        assertEquals(listOf("new/a"), r.playlists.single().trackIds)
        assertEquals(listOf("new/a", "new/b"), r.plays.map { it.trackId })
        assertEquals(mapOf("new/a" to 300L), r.lyricOffsets)
        assertEquals(listOf("playlist:p1", "track:new/b"), r.recent)
        assertEquals(1, r.skippedSongs)
    }

    @Test fun durationBeyondSlopDoesNotMatch() {
        val far = listOf(t("new/a", "One", dur = 202_000), t("new/b", "Two", dur = 180_000, size = 4_000_000))
        val r = Backup.merge(Backup.parse(backup()), far, emptyList(), emptyList(), emptyList(), emptyList(), emptyMap(), { null }, dec)
        assertEquals(listOf("new/b"), r.liked)
    }

    @Test fun mergeKeepsWhatThePhoneHas() {
        val tracks = oldTracks + t("mine", "Mine")
        val existingPlaylists = listOf(Playlist("p1", "Old name", listOf("mine"), "mine.jpg"), Playlist("p9", "Other", listOf("mine")))
        val existingPlays = listOf(Play("old/1", 1000, 120.0, 200.0), Play("mine", 3000, 50.0, 100.0))
        val r = Backup.merge(
            Backup.parse(backup()), tracks, liked = listOf("mine", "old/1"), existingPlaylists, existingPlays,
            recent = listOf("liked"), lyricOffsets = mapOf("mine" to 50L), saveCover = { null }, decode = dec,
        )
        assertEquals(listOf("mine", "old/1", "old/2"), r.liked)
        assertEquals(setOf("p1", "p9"), r.playlists.map { it.id }.toSet())
        val p1 = r.playlists.first { it.id == "p1" }
        assertEquals("Road", p1.name)
        assertEquals(listOf("old/1", "old/3", "mine"), p1.trackIds)
        assertEquals(listOf("mine"), r.playlists.first { it.id == "p9" }.trackIds)
        assertEquals(3, r.plays.size)
        assertEquals(1, r.restoredPlays)
        assertEquals(mapOf("mine" to 50L, "old/1" to 300L), r.lyricOffsets)
        assertEquals(listOf("liked", "playlist:p1", "track:old/2"), r.recent)
        assertEquals(settings, r.settings)
    }

    @Test fun unknownVersionIsRejectedPlainly() {
        try {
            Backup.parse("""{"version":2,"liked":[]}""")
            fail()
        } catch (e: BackupException) {
            assertTrue(e.message!!.contains("different version"))
        }
    }

    @Test fun notABackupIsRejectedPlainly() {
        for (bad in listOf("hello", "{}", """{"liked":[]}""")) {
            try {
                Backup.parse(bad)
                fail()
            } catch (e: BackupException) {
                assertEquals("This file is not a Midnight backup.", e.message)
            }
        }
    }

    @Test fun summariesAreShort() {
        assertEquals("Backed up 1 playlist, 412 likes and 0 plays.", Backup.summaryOfBackup(412, 1, 0))
        assertEquals("midnight-backup-2026-03-04.json", Backup.fileName(java.time.LocalDate.of(2026, 3, 4)))
    }
}
