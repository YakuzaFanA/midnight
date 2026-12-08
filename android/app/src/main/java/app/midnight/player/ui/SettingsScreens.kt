package app.midnight.player.ui

import android.media.audiofx.Equalizer
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.rememberSliderState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import java.util.Locale
import kotlin.math.ln
import kotlin.math.roundToInt

// ---------------- Playback Settings ----------------

@Composable
fun PlaybackSettingsScreen() {
    val library = LocalLibrary.current
    val nav = LocalNav.current
    val settings by library.settings.collectAsState()
    val sliderState = rememberSliderState(
        value = settings.crossfadeSec.toFloat(),
        steps = 11,
        trackRange = 0f..12f,
    )
    LaunchedEffect(settings.crossfadeSec) {
        sliderState.value = settings.crossfadeSec.toFloat()
    }
    val shownSec = sliderState.value.roundToInt().coerceIn(0, 12)

    LazyColumn(Modifier.fillMaxSize().background(Mid.Ink), contentPadding = PaddingValues(bottom = BottomRoom)) {
        item {
            SettingsTopBar("Playback") { nav.back() }
        }
        item {
            Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 16.dp)) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text("Crossfade", color = Mid.Bone, fontSize = 16.sp, modifier = Modifier.weight(1f))
                    Text(
                        if (shownSec == 0) "Off" else "$shownSec s",
                        color = if (shownSec > 0) Mid.HarborLit else Mid.Mist,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.Bold,
                    )
                }
                Text("Allows you to crossfade between songs", color = Mid.Mist, fontSize = 13.sp)
                Spacer(Modifier.height(6.dp))
                Slider(
                    state = sliderState,
                    onValueChange = { sliderState.value = it.roundToInt().toFloat() },
                    onValueChangeFinished = {
                        library.setSettings(settings.copy(crossfadeSec = sliderState.value.roundToInt().coerceIn(0, 12)))
                    },
                    colors = SliderDefaults.colors(
                        thumbColor = Mid.Bone,
                        activeTrackColor = Mid.HarborLit,
                        inactiveTrackColor = Mid.Moonlit,
                        activeTickColor = Color.Transparent,
                        inactiveTickColor = Color.Transparent,
                    ),
                )
                Row(Modifier.fillMaxWidth()) {
                    Text("Off", color = Mid.Mist, fontSize = 12.sp)
                    Spacer(Modifier.weight(1f))
                    Text("12 s", color = Mid.Mist, fontSize = 12.sp)
                }
            }
        }
        item {
            SettingSwitch("Gapless playback", "Allows gapless playback", settings.gapless) {
                library.setSettings(settings.copy(gapless = it))
            }
            SettingSwitch(
                "Autoplay",
                "Keep playing similar songs from your library when your music ends",
                settings.autoplay,
            ) {
                library.setSettings(settings.copy(autoplay = it))
            }
            SettingSwitch("Normalize volume", "Set the same volume level for all songs", settings.normalize) {
                library.setSettings(settings.copy(normalize = it))
            }
        }
        item {
            Column(
                Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 12.dp)
                    .alpha(if (settings.normalize) 1f else 0.45f),
            ) {
                Text("Volume level", color = Mid.Bone, fontSize = 16.sp)
                Text("Adjust the volume for your environment", color = Mid.Mist, fontSize = 13.sp)
                Spacer(Modifier.height(10.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    for ((value, label) in listOf("loud" to "Loud", "normal" to "Normal", "quiet" to "Quiet")) {
                        val selected = settings.volumeLevel == value
                        FilterChip(
                            selected = selected,
                            onClick = { if (settings.normalize) library.setSettings(settings.copy(volumeLevel = value)) },
                            enabled = settings.normalize,
                            label = { Text(label, fontSize = 14.sp, fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal) },
                            shape = RoundedCornerShape(16.dp),
                            border = null,
                            colors = FilterChipDefaults.filterChipColors(
                                containerColor = Mid.Dusk,
                                labelColor = Mid.Bone,
                                selectedContainerColor = Mid.HarborLit,
                                selectedLabelColor = Mid.Ink,
                                disabledContainerColor = Mid.Dusk,
                                disabledLabelColor = Mid.Mist,
                                disabledSelectedContainerColor = Mid.Moonlit,
                            ),
                        )
                    }
                }
            }
        }
        item {
            SettingSwitch("Mono audio", "Makes the left and right speakers play the same audio", settings.mono) {
                library.setSettings(settings.copy(mono = it))
            }
        }
    }
}

// ---------------- Equalizer ----------------

internal data class EqSpec(val bandCount: Int, val minMb: Int, val maxMb: Int, val centerHz: List<Int>)

internal val DEFAULT_EQ_SPEC = EqSpec(5, -1500, 1500, listOf(60, 230, 910, 3600, 14000))

internal val EQ_PRESETS = listOf(
    "Flat",
    "Bass boost",
    "Treble boost",
    "Vocal",
    "Rock",
    "Pop",
    "Jazz",
    "Classical",
)

private val PRESET_ANCHORS_HZ = listOf(60, 230, 910, 3600, 14000)

private val PRESET_CURVES_MB = mapOf(
    "Flat" to listOf(0, 0, 0, 0, 0),
    "Bass boost" to listOf(600, 400, 0, 0, 0),
    "Treble boost" to listOf(0, 0, 100, 400, 600),
    "Vocal" to listOf(-200, 0, 400, 300, 100),
    "Rock" to listOf(500, 300, -100, 300, 500),
    "Pop" to listOf(-100, 300, 400, 200, -100),
    "Jazz" to listOf(400, 200, -200, 200, 400),
    "Classical" to listOf(500, 300, -200, 300, 400),
)

internal fun presetBands(preset: String, centerHz: List<Int>): List<Int> {
    val curve = PRESET_CURVES_MB[preset] ?: PRESET_CURVES_MB.getValue("Flat")
    return centerHz.map { hz ->
        val f = hz.coerceAtLeast(1).toDouble()
        when {
            f <= PRESET_ANCHORS_HZ.first() -> curve.first()
            f >= PRESET_ANCHORS_HZ.last() -> curve.last()
            else -> {
                var idx = 0
                while (idx + 1 < PRESET_ANCHORS_HZ.size && f > PRESET_ANCHORS_HZ[idx + 1]) idx++
                val lo = ln(PRESET_ANCHORS_HZ[idx].toDouble())
                val hi = ln(PRESET_ANCHORS_HZ[idx + 1].toDouble())
                val t = (ln(f) - lo) / (hi - lo)
                (curve[idx] + t * (curve[idx + 1] - curve[idx])).roundToInt()
            }
        }
    }
}

internal fun formatHz(hz: Int): String = when {
    hz < 1000 -> "${hz}Hz"
    hz % 1000 == 0 -> "${hz / 1000}kHz"
    else -> "${"%.1f".format(Locale.US, hz / 1000.0)}kHz"
}

private fun readDeviceEqSpec(): EqSpec = try {
    val eq = Equalizer(0, 0)
    try {
        val count = eq.numberOfBands.toInt().coerceAtLeast(1)
        val range = eq.bandLevelRange
        val min = range.getOrElse(0) { -1500 }.toInt()
        val max = range.getOrElse(1) { 1500 }.toInt()
        val freqs = (0 until count).map { (eq.getCenterFreq(it.toShort()) / 1000).coerceAtLeast(1) }
        EqSpec(count, min, max, freqs)
    } finally {
        eq.release()
    }
} catch (_: Exception) {
    DEFAULT_EQ_SPEC
}

@Composable
fun EqualizerScreen() {
    val library = LocalLibrary.current
    val nav = LocalNav.current
    val settings by library.settings.collectAsState()
    val spec = remember { readDeviceEqSpec() }
    val minUiMb = maxOf(-1200, spec.minMb)
    val maxUiMb = minOf(1200, spec.maxMb).coerceAtLeast(minUiMb + 200)

    val persistedBands = remember(settings.eqBands, settings.eqPreset, spec) {
        if (settings.eqBands.size == spec.bandCount) {
            settings.eqBands.map { it.coerceIn(minUiMb, maxUiMb) }
        } else {
            presetBands(settings.eqPreset, spec.centerHz).map { it.coerceIn(minUiMb, maxUiMb) }
        }
    }
    var localBands by remember(persistedBands) { mutableStateOf(persistedBands) }

    Column(Modifier.fillMaxSize().background(Mid.Ink)) {
        SettingsTopBar("Equalizer") { nav.back() }
        LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(bottom = BottomRoom)) {
            item {
                Row(
                    Modifier
                        .fillMaxWidth()
                        .clickable {
                            val nextEnabled = !settings.eqEnabled
                            val bands = if (settings.eqBands.size == spec.bandCount) settings.eqBands else localBands
                            library.setSettings(settings.copy(eqEnabled = nextEnabled, eqBands = bands))
                        }
                        .padding(horizontal = 16.dp, vertical = 14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(Modifier.weight(1f).padding(end = 12.dp)) {
                        Text("Equalizer", color = Mid.Bone, fontSize = 18.sp)
                        Text(
                            if (settings.eqEnabled) settings.eqPreset else "Off",
                            color = if (settings.eqEnabled) Mid.HarborLit else Mid.Mist,
                            fontSize = 14.sp,
                        )
                    }
                    Switch(
                        checked = settings.eqEnabled,
                        onCheckedChange = { nextEnabled ->
                            val bands = if (settings.eqBands.size == spec.bandCount) settings.eqBands else localBands
                            library.setSettings(settings.copy(eqEnabled = nextEnabled, eqBands = bands))
                        },
                        colors = midnightSwitchColors(),
                    )
                }
            }
            item {
                val chips = if (settings.eqPreset == "Custom") EQ_PRESETS + "Custom" else EQ_PRESETS
                LazyRow(
                    contentPadding = PaddingValues(horizontal = 16.dp, vertical = 8.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    items(chips, key = { it }) { preset ->
                        val selected = settings.eqPreset == preset
                        FilterChip(
                            selected = selected,
                            onClick = {
                                if (preset != "Custom") {
                                    val bands = presetBands(preset, spec.centerHz).map { it.coerceIn(minUiMb, maxUiMb) }
                                    localBands = bands
                                    library.setSettings(settings.copy(eqBands = bands, eqPreset = preset))
                                }
                            },
                            label = { Text(preset, fontSize = 13.sp, fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal) },
                            shape = RoundedCornerShape(16.dp),
                            border = null,
                            colors = FilterChipDefaults.filterChipColors(
                                containerColor = Mid.Dusk,
                                labelColor = Mid.Bone,
                                selectedContainerColor = Mid.HarborLit,
                                selectedLabelColor = Mid.Ink,
                            ),
                        )
                    }
                }
            }
            item {
                Spacer(Modifier.height(16.dp))
                Row(
                    Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(Mid.Slate)
                        .padding(horizontal = 12.dp, vertical = 20.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(
                        Modifier.height(220.dp).padding(end = 6.dp),
                        verticalArrangement = Arrangement.SpaceBetween,
                        horizontalAlignment = Alignment.End,
                    ) {
                        Text("+12dB", color = Mid.Mist, fontSize = 10.sp)
                        Text("0dB", color = Mid.Mist, fontSize = 10.sp)
                        Text("-12dB", color = Mid.Mist, fontSize = 10.sp)
                    }
                    for (i in 0 until spec.bandCount) {
                        val valueMb = localBands.getOrElse(i) { 0 }
                        val db = (valueMb / 100.0).roundToInt()
                        val dbText = when {
                            db > 0 -> "+$db"
                            else -> "$db"
                        }
                        Column(
                            Modifier.weight(1f),
                            horizontalAlignment = Alignment.CenterHorizontally,
                        ) {
                            Text(
                                dbText,
                                color = if (settings.eqEnabled) Mid.Bone else Mid.Mist,
                                fontSize = 12.sp,
                                fontWeight = FontWeight.Medium,
                                textAlign = TextAlign.Center,
                            )
                            Spacer(Modifier.height(8.dp))
                            VerticalEqSlider(
                                valueMb = valueMb,
                                minMb = minUiMb,
                                maxMb = maxUiMb,
                                enabled = settings.eqEnabled,
                                label = formatHz(spec.centerHz[i]),
                                onChange = { newMb ->
                                    val updated = localBands.toMutableList().apply { this[i] = newMb }
                                    localBands = updated
                                },
                                onCommit = { newMb ->
                                    val updated = localBands.toMutableList().apply { this[i] = newMb }
                                    localBands = updated
                                    library.setSettings(settings.copy(eqBands = updated, eqPreset = "Custom"))
                                },
                            )
                            Spacer(Modifier.height(8.dp))
                            Text(
                                formatHz(spec.centerHz[i]),
                                color = Mid.Mist,
                                fontSize = 11.sp,
                                maxLines = 1,
                                textAlign = TextAlign.Center,
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun VerticalEqSlider(
    valueMb: Int,
    minMb: Int,
    maxMb: Int,
    enabled: Boolean,
    label: String,
    onChange: (Int) -> Unit,
    onCommit: (Int) -> Unit,
) {
    val span = (maxMb - minMb).coerceAtLeast(1).toFloat()
    val frac = ((valueMb - minMb) / span).coerceIn(0f, 1f)
    val zeroFrac = ((0 - minMb) / span).coerceIn(0f, 1f)
    var trackHeightPx by remember { mutableFloatStateOf(1f) }
    var activeDragMb by remember(valueMb) { mutableStateOf(valueMb) }

    fun yToMb(y: Float): Int {
        val f = (1f - (y / trackHeightPx)).coerceIn(0f, 1f)
        val raw = minMb + f * span
        return ((raw / 100f).roundToInt() * 100).coerceIn(minMb, maxMb)
    }

    Box(
        Modifier
            .width(40.dp)
            .height(220.dp)
            .padding(vertical = 8.dp)
            .onSizeChanged { trackHeightPx = it.height.toFloat().coerceAtLeast(1f) }
            .pointerInput(minMb, maxMb) {
                detectTapGestures { offset ->
                    val mb = yToMb(offset.y)
                    activeDragMb = mb
                    onCommit(mb)
                }
            }
            .pointerInput(minMb, maxMb) {
                detectVerticalDragGestures(
                    onDragStart = { offset ->
                        val mb = yToMb(offset.y)
                        activeDragMb = mb
                        onChange(mb)
                    },
                    onDragEnd = { onCommit(activeDragMb) },
                    onDragCancel = { onCommit(activeDragMb) },
                ) { change, _ ->
                    val mb = yToMb(change.position.y)
                    if (mb != activeDragMb) {
                        activeDragMb = mb
                        onChange(mb)
                    }
                }
            }
            .semantics {
                contentDescription = "$label equalizer band"
                progressBarRangeInfo = ProgressBarRangeInfo(frac, 0f..1f)
                setProgress { v ->
                    val mb = ((minMb + v.coerceIn(0f, 1f) * span) / 100f).roundToInt() * 100
                    onCommit(mb.coerceIn(minMb, maxMb))
                    true
                }
            },
        contentAlignment = Alignment.TopCenter,
    ) {
        // Track background
        Box(
            Modifier
                .width(4.dp)
                .fillMaxHeight()
                .clip(RoundedCornerShape(2.dp))
                .background(Mid.Moonlit),
        )
        // 0 dB center tick
        Box(
            Modifier
                .offset { IntOffset(0, ((1f - zeroFrac) * trackHeightPx - 1.dp.toPx()).toInt()) }
                .width(14.dp)
                .height(2.dp)
                .background(Mid.Mist.copy(alpha = 0.5f)),
        )
        // Active fill between 0 dB and current value
        val topFrac = maxOf(frac, zeroFrac)
        val bottomFrac = minOf(frac, zeroFrac)
        val fillTopPx = ((1f - topFrac) * trackHeightPx).toInt()
        val fillHeightFraction = (topFrac - bottomFrac).coerceAtLeast(0f)
        Box(
            Modifier
                .offset { IntOffset(0, fillTopPx) }
                .width(4.dp)
                .fillMaxHeight(fillHeightFraction)
                .clip(RoundedCornerShape(2.dp))
                .background(if (enabled) Mid.HarborLit else Mid.Mist),
        )
        // Thumb
        val thumbSize = 16.dp
        Box(
            Modifier
                .offset { IntOffset(0, ((1f - frac) * trackHeightPx - thumbSize.toPx() / 2).toInt()) }
                .size(thumbSize)
                .clip(CircleShape)
                .background(if (enabled) Mid.Bone else Mid.Mist),
        )
    }
}
