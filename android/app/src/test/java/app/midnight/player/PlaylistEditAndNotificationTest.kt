package app.midnight.player

import app.midnight.player.data.Playlist
import app.midnight.player.data.Track
import app.midnight.player.data.renamed
import app.midnight.player.data.toJson
import app.midnight.player.data.toPlaylist
import app.midnight.player.data.withCover
import app.midnight.player.data.withTracks
import app.midnight.player.ui.DragItemSlot
import app.midnight.player.ui.DragSwapStep
import app.midnight.player.ui.Route
import app.midnight.player.ui.findDragSwapStep
import app.midnight.player.ui.moveTrackId
import app.midnight.player.ui.resolveList
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import javax.xml.parsers.DocumentBuilderFactory

class PlaylistEditAndNotificationTest {
    private fun androidRoot(): File {
        val cwd = File(System.getProperty("user.dir") ?: ".")
        return if (File(cwd, "src/main").isDirectory) cwd.parentFile else cwd
    }

    @Test
    fun playlistModelAndJsonRoundTripPreserveAndClearCover() {
        val plain = Playlist("p1", "Chill", listOf("t1", "t2"))
        assertNull(plain.cover)
        val plainJson = plain.toJson()
        assertFalse(plainJson.has("cover"))
        assertEquals(plain, plainJson.toPlaylist())

        val withCover = Playlist("p2", "Night Drive", listOf("t2", "t1"), cover = "/data/covers/abc123.jpg")
        val withCoverJson = withCover.toJson()
        assertEquals("/data/covers/abc123.jpg", withCoverJson.getString("cover"))
        assertEquals(withCover, withCoverJson.toPlaylist())

        val explicitNullJson = JSONObject("""{"id":"p3","name":"Empty","tracks":[],"cover":null}""")
        assertNull(explicitNullJson.toPlaylist().cover)
    }

    @Test
    fun playlistTransformHelpersRenameReorderRemoveAndUpdateCover() {
        val p1 = Playlist("p1", "Old Name", listOf("t1", "t2", "t3"), cover = "/covers/a.jpg")
        val p2 = Playlist("p2", "Other", listOf("t9"))
        val initial = listOf(p1, p2)

        val renamed = initial.renamed("p1", "  New Name  ")
        assertEquals("New Name", renamed[0].name)
        assertEquals("Other", renamed[1].name)
        // Blank rename leaves existing name unchanged
        assertEquals(renamed, renamed.renamed("p1", "   "))

        val reorderedAndRemoved = renamed.withTracks("p1", listOf("t3", "t1", "t3"))
        assertEquals(listOf("t3", "t1"), reorderedAndRemoved[0].trackIds)
        assertEquals(listOf("t9"), reorderedAndRemoved[1].trackIds)

        val updatedCover = reorderedAndRemoved.withCover("p1", "/covers/b.jpg")
        assertEquals("/covers/b.jpg", updatedCover[0].cover)
        assertNull(updatedCover[1].cover)

        val clearedCover = updatedCover.withCover("p1", null)
        assertNull(clearedCover[0].cover)
    }

    @Test
    fun resolveListUsesPlaylistCoverWhenSetElseTrackCovers() {
        val tracks = listOf(
            Track("t1", "Song 1", "A1", "Alb1", cover = "/covers/1.jpg"),
            Track("t2", "Song 2", "A2", "Alb2", cover = "/covers/2.jpg"),
        )
        val custom = Playlist("p1", "Custom", listOf("t1", "t2"), cover = "/covers/custom.jpg")
        val fallback = Playlist("p2", "Fallback", listOf("t1", "t2"), cover = null)
        val emptyCustom = Playlist("p3", "Empty Custom", emptyList(), cover = "/covers/empty.jpg")

        val customList = resolveList("playlist:p1", tracks, emptyList(), listOf(custom, fallback, emptyCustom), emptyList())!!
        assertEquals(listOf("/covers/custom.jpg"), customList.covers)

        val fallbackList = resolveList("playlist:p2", tracks, emptyList(), listOf(custom, fallback, emptyCustom), emptyList())!!
        assertEquals(listOf("/covers/1.jpg", "/covers/2.jpg"), fallbackList.covers)

        val emptyCustomList = resolveList("playlist:p3", tracks, emptyList(), listOf(custom, fallback, emptyCustom), emptyList())!!
        assertEquals(listOf("/covers/empty.jpg"), emptyCustomList.covers)
    }

    @Test
    fun routeEditPlaylistExistsAndIsNotSettings() {
        val route: Route = Route.EditPlaylist("pl-42")
        assertFalse(route.isSettings)
        assertEquals("pl-42", (route as Route.EditPlaylist).id)
    }

    @Test
    fun dragReorderMovesIdsAndCalculatesHysteresisSafeSwaps() {
        val ids = listOf("a", "b", "c", "d")
        assertEquals(listOf("b", "c", "a", "d"), moveTrackId(ids, "a", "c"))
        assertEquals(listOf("c", "a", "b", "d"), moveTrackId(ids, "c", "a"))
        assertEquals(ids, moveTrackId(ids, "a", "a"))
        assertEquals(ids, moveTrackId(ids, "missing", "b"))

        val slots = listOf(
            DragItemSlot("a", index = 1, offset = 0, size = 60),
            DragItemSlot("b", index = 2, offset = 60, size = 90),
            DragItemSlot("c", index = 3, offset = 150, size = 60),
        )
        // Not past midpoint of "b" (60 + 45 = 105)
        assertNull(findDragSwapStep(slots, "a", dragOffsetY = 44f))
        // Past midpoint of "b" (46 + 60 = 106 > 105)
        assertEquals(DragSwapStep("b", 90f), findDragSwapStep(slots, "a", dragOffsetY = 46f))

        // After swapping "a" and "b", "a" sits at 90..150 and dragOffsetY becomes 46 - 90 = -44f:
        // "b" is now at 0..90 (midpoint 45); visualTop is 90 - 44 = 46 > 45, so no oscillation swap back
        val swappedSlots = listOf(
            DragItemSlot("b", index = 1, offset = 0, size = 90),
            DragItemSlot("a", index = 2, offset = 90, size = 60),
            DragItemSlot("c", index = 3, offset = 150, size = 60),
        )
        assertNull(findDragSwapStep(swappedSlots, "a", dragOffsetY = -44f))
        // Dragging slightly further up (visualTop = 90 - 46 = 44 < 45) swaps back
        assertEquals(DragSwapStep("b", -90f), findDragSwapStep(swappedSlots, "a", dragOffsetY = -46f))
    }

    @Test
    fun notificationSmallIconIs24dpWhiteOutlineOfMoonStarsWithLicense() {
        val root = androidRoot()
        val moonStarsFile = File(root, "app/src/main/res/drawable/ic_moon_stars.xml")
        val statFile = File(root, "app/src/main/res/drawable/ic_stat_midnight.xml")
        assertTrue("ic_stat_midnight.xml must exist", statFile.isFile)

        val statText = statFile.readText()
        assertTrue("Keep Phosphor MIT license comment", statText.contains("Phosphor Icons") && statText.contains("MIT"))

        val factory = DocumentBuilderFactory.newInstance().apply { isNamespaceAware = true }
        val moonDoc = factory.newDocumentBuilder().parse(moonStarsFile)
        val statDoc = factory.newDocumentBuilder().parse(statFile)

        val vector = statDoc.documentElement
        assertEquals("vector", vector.tagName)
        assertEquals("24dp", vector.getAttributeNS("http://schemas.android.com/apk/res/android", "width"))
        assertEquals("24dp", vector.getAttributeNS("http://schemas.android.com/apk/res/android", "height"))
        assertEquals("256", vector.getAttributeNS("http://schemas.android.com/apk/res/android", "viewportWidth"))
        assertEquals("256", vector.getAttributeNS("http://schemas.android.com/apk/res/android", "viewportHeight"))

        assertEquals(0, statDoc.getElementsByTagName("group").length)
        val statPaths = statDoc.getElementsByTagName("path")
        assertEquals("Single path only (no duotone layer)", 1, statPaths.length)
        val statPath = statPaths.item(0) as org.w3c.dom.Element
        assertEquals("#FFFFFFFF", statPath.getAttributeNS("http://schemas.android.com/apk/res/android", "fillColor"))

        val moonPaths = moonDoc.getElementsByTagName("path")
        val outlinePath = moonPaths.item(1) as org.w3c.dom.Element
        assertEquals(
            outlinePath.getAttributeNS("http://schemas.android.com/apk/res/android", "pathData"),
            statPath.getAttributeNS("http://schemas.android.com/apk/res/android", "pathData"),
        )
    }

    @Test
    fun playbackServiceSetsNotificationSmallIconInOnCreate() {
        val root = androidRoot()
        val serviceFile = File(root, "app/src/main/java/app/midnight/player/playback/PlaybackService.kt")
        val src = serviceFile.readText()
        assertTrue(src.contains("DefaultMediaNotificationProvider.Builder(this).build().also { it.setSmallIcon(R.drawable.ic_stat_midnight) }"))
        assertTrue(src.contains("setMediaNotificationProvider("))
    }
}
