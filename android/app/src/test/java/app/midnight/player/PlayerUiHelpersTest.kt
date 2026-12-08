package app.midnight.player

import android.media.AudioDeviceInfo
import app.midnight.player.playback.upcomingIndices
import app.midnight.player.ui.AudioOutput
import app.midnight.player.ui.OutputDevice
import app.midnight.player.ui.OutputKind
import app.midnight.player.ui.playingFromHeader
import app.midnight.player.ui.selectAudioOutput
import org.junit.Assert.assertEquals
import org.junit.Test

class PlayerUiHelpersTest {
    @Test
    fun upcomingIndicesFollowsOrderRespectsShuffleAndStopsOnCycles() {
        assertEquals(emptyList<Int>(), upcomingIndices(0, 0) { -1 })
        assertEquals(emptyList<Int>(), upcomingIndices(4, -1) { 0 })
        assertEquals(emptyList<Int>(), upcomingIndices(4, 4) { 0 })

        // Sequential playback from index 1 of 4, and from the last index
        assertEquals(listOf(2, 3), upcomingIndices(4, 1) { if (it + 1 < 4) it + 1 else -1 })
        assertEquals(emptyList<Int>(), upcomingIndices(4, 3) { if (it + 1 < 4) it + 1 else -1 })

        // Shuffled order: 1 -> 3 -> 0 -> 2 -> end
        val shuffledNext = mapOf(1 to 3, 3 to 0, 0 to 2, 2 to -1)
        assertEquals(listOf(3, 0, 2), upcomingIndices(4, 1) { shuffledNext[it] ?: -1 })

        // Cyclic timeline stops instead of looping forever
        val cyclicNext = mapOf(1 to 2, 2 to 0, 0 to 1)
        assertEquals(listOf(2, 0), upcomingIndices(3, 1) { cyclicNext[it] ?: -1 })
    }

    @Test
    fun playingFromHeaderMapsAllListKeyTypes() {
        assertEquals("Playing from Mix" to "Calm Mix", playingFromHeader("mix:calm", "Calm Mix"))
        assertEquals("Playing from Playlist" to "Road", playingFromHeader("playlist:123", "Road"))
        assertEquals("Playing from Playlist" to "Liked Songs", playingFromHeader("liked", "Liked Songs"))
        assertEquals("Playing from Album" to "After Hours", playingFromHeader("album:After Hours|Artist", "After Hours"))
        assertEquals("Playing from Artist" to "Takayoshi", playingFromHeader("artist:Takayoshi", "Takayoshi"))
        assertEquals("Playing from" to "Your library", playingFromHeader("track:content://1", "Song"))
        assertEquals("Playing from" to "Your library", playingFromHeader(null, null))
        assertEquals("Playing from" to "Your library", playingFromHeader("playlist:deleted", null))
    }

    @Test
    fun selectAudioOutputPrioritizesBluetoothThenWiredThenSpeaker() {
        val speaker = OutputDevice(AudioDeviceInfo.TYPE_BUILTIN_SPEAKER, "Phone")
        val wired = OutputDevice(AudioDeviceInfo.TYPE_WIRED_HEADPHONES, "Wired")
        val usb = OutputDevice(AudioDeviceInfo.TYPE_USB_HEADSET, "USB-C")
        val bt = OutputDevice(AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, "Pixel Buds")
        val btUnnamed = OutputDevice(AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, "")
        val ble = OutputDevice(AudioDeviceInfo.TYPE_BLE_HEADSET, "Galaxy Buds3")

        assertEquals(
            AudioOutput(OutputKind.BLUETOOTH, "Bluetooth: Pixel Buds"),
            selectAudioOutput(listOf(speaker, wired, bt), sdkInt = 29),
        )
        assertEquals(
            AudioOutput(OutputKind.BLUETOOTH, "Bluetooth"),
            selectAudioOutput(listOf(speaker, btUnnamed), sdkInt = 29),
        )
        assertEquals(
            AudioOutput(OutputKind.WIRED, "Wired headphones"),
            selectAudioOutput(listOf(speaker, wired), sdkInt = 29),
        )
        assertEquals(
            AudioOutput(OutputKind.WIRED, "Wired headphones"),
            selectAudioOutput(listOf(speaker, usb), sdkInt = 29),
        )
        assertEquals(
            AudioOutput(OutputKind.SPEAKER, "Phone speaker"),
            selectAudioOutput(listOf(speaker), sdkInt = 29),
        )
        assertEquals(
            AudioOutput(OutputKind.SPEAKER, "Phone speaker"),
            selectAudioOutput(emptyList(), sdkInt = 29),
        )
        assertEquals(
            AudioOutput(OutputKind.BLUETOOTH, "Bluetooth: Galaxy Buds3"),
            selectAudioOutput(listOf(speaker, ble), sdkInt = 31),
        )
        assertEquals(
            AudioOutput(OutputKind.SPEAKER, "Phone speaker"),
            selectAudioOutput(listOf(speaker, ble), sdkInt = 29),
        )
    }
}
