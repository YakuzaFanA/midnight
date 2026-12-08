package app.midnight.player.ui

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioDeviceCallback
import android.media.AudioDeviceInfo
import android.media.AudioManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Bluetooth
import androidx.compose.material.icons.rounded.Headphones
import androidx.compose.material.icons.rounded.Speaker
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext

internal enum class OutputKind { BLUETOOTH, WIRED, SPEAKER }

internal data class AudioOutput(val kind: OutputKind, val label: String)

internal data class OutputDevice(val type: Int, val name: String)

@SuppressLint("InlinedApi")
internal fun selectAudioOutput(devices: List<OutputDevice>, sdkInt: Int = Build.VERSION.SDK_INT): AudioOutput {
    val bt = devices.firstOrNull { d ->
        d.type == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP ||
            (sdkInt >= 31 && (d.type == AudioDeviceInfo.TYPE_BLE_HEADSET || d.type == AudioDeviceInfo.TYPE_BLE_SPEAKER))
    }
    if (bt != null) {
        val label = if (bt.name.isNotBlank()) "Bluetooth: ${bt.name}" else "Bluetooth"
        return AudioOutput(OutputKind.BLUETOOTH, label)
    }
    val wired = devices.firstOrNull { d ->
        d.type == AudioDeviceInfo.TYPE_WIRED_HEADSET ||
            d.type == AudioDeviceInfo.TYPE_WIRED_HEADPHONES ||
            d.type == AudioDeviceInfo.TYPE_USB_HEADSET
    }
    if (wired != null) return AudioOutput(OutputKind.WIRED, "Wired headphones")
    return AudioOutput(OutputKind.SPEAKER, "Phone speaker")
}

internal fun outputIcon(kind: OutputKind): ImageVector = when (kind) {
    OutputKind.BLUETOOTH -> Icons.Rounded.Bluetooth
    OutputKind.WIRED -> Icons.Rounded.Headphones
    OutputKind.SPEAKER -> Icons.Rounded.Speaker
}

private fun currentAudioOutput(audioManager: AudioManager): AudioOutput {
    val devices = audioManager.getDevices(AudioManager.GET_DEVICES_OUTPUTS).map {
        OutputDevice(it.type, it.productName?.toString()?.trim().orEmpty())
    }
    return selectAudioOutput(devices)
}

@Composable
internal fun rememberAudioOutputDevice(): AudioOutput {
    val context = LocalContext.current
    val audioManager = remember(context) { context.getSystemService(Context.AUDIO_SERVICE) as AudioManager }
    var output by remember(audioManager) { mutableStateOf(currentAudioOutput(audioManager)) }
    DisposableEffect(audioManager) {
        val callback = object : AudioDeviceCallback() {
            override fun onAudioDevicesAdded(addedDevices: Array<out AudioDeviceInfo>?) {
                output = currentAudioOutput(audioManager)
            }

            override fun onAudioDevicesRemoved(removedDevices: Array<out AudioDeviceInfo>?) {
                output = currentAudioOutput(audioManager)
            }
        }
        audioManager.registerAudioDeviceCallback(callback, Handler(Looper.getMainLooper()))
        onDispose { audioManager.unregisterAudioDeviceCallback(callback) }
    }
    return output
}

@Composable
fun rememberAudioOutput(): String = rememberAudioOutputDevice().label
