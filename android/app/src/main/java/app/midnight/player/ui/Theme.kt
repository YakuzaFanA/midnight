package app.midnight.player.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

/** Midnight palette (DESIGN.md): blue-ink surfaces, one warm Ember accent. */
object Mid {
    val Ink = Color(0xFF0B0F17)
    val Slate = Color(0xFF121826)
    val Dusk = Color(0xFF1A2234)
    val Moonlit = Color(0xFF243049)
    val Bone = Color(0xFFE8E4DA)
    val Mist = Color(0xFF9AA3B5)
    val Harbor = Color(0xFF3E7C86)
    /** Lit Harbor: active states that are not the one Ember action (playing song, shuffle on). 8.1:1 on Ink. */
    val HarborLit = Color(0xFF6FB3BE)
    val Ember = Color(0xFFE8765C)
    val Soot = Color(0xFF1A0E0B)
    val Shadow = Color(0xFF02050C)

    /** Cover pairs (light end, dark end); a name always maps to the same pair. */
    val PAIRS = listOf(
        Color(0xFF4C8F9A) to Color(0xFF16303A), // Harbor
        Color(0xFF6A68A8) to Color(0xFF1E1C3E), // Dusk violet
        Color(0xFFC8664F) to Color(0xFF3A1A1A), // Ember
        Color(0xFF5F8F72) to Color(0xFF14281F), // Moss
        Color(0xFF8A5B86) to Color(0xFF2A1730), // Plum
        Color(0xFF6F86A6) to Color(0xFF1C283C), // Steel
        Color(0xFFB49866) to Color(0xFF3A2E1A), // Sand
        Color(0xFFB8727E) to Color(0xFF33181F), // Rose clay
    )
    private val MOOD_PAIRS = mapOf("calm" to 0, "energetic" to 2, "focus" to 5, "late_night" to 1)

    fun pairFor(name: String, mood: String? = null): Pair<Color, Color> =
        PAIRS[mood?.let { MOOD_PAIRS[it] } ?: Math.floorMod(name.hashCode(), PAIRS.size)]
}

@Composable
fun MidnightTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = Mid.Ember, onPrimary = Mid.Soot,
            secondary = Mid.Harbor, onSecondary = Mid.Bone,
            background = Mid.Ink, onBackground = Mid.Bone,
            surface = Mid.Slate, onSurface = Mid.Bone,
            surfaceVariant = Mid.Dusk, onSurfaceVariant = Mid.Mist,
            surfaceContainer = Mid.Dusk, surfaceContainerHigh = Mid.Moonlit,
            outline = Mid.Moonlit,
        ),
        content = content,
    )
}
