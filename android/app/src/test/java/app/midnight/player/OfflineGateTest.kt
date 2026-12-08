package app.midnight.player

import app.midnight.player.net.Online
import org.junit.After
import org.junit.Assert.assertNull
import org.junit.Test

/** With Online lookups off, the network layer itself refuses: it returns before opening any connection. */
class OfflineGateTest {
    @After
    fun reset() {
        Online.coversAllowed = false
        Online.lyricsAllowed = false
    }

    @Test
    fun coversOffMakesNoRequest() {
        Online.coversAllowed = false
        val start = System.nanoTime()
        assertNull(Online.findCover("Some Artist", "Some Album", "Some Song"))
        // A real request would take a DNS lookup at least; refusing is immediate
        assert((System.nanoTime() - start) / 1_000_000 < 50)
    }

    @Test
    fun lyricsOffMakesNoRequest() {
        Online.lyricsAllowed = false
        val start = System.nanoTime()
        assertNull(Online.findLyrics("Some Artist", "Some Song", "Some Album", 200))
        assert((System.nanoTime() - start) / 1_000_000 < 50)
    }
}
