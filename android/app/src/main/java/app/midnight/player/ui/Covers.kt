package app.midnight.player.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.MusicNote
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.palette.graphics.Palette
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

object CoverCache {
    private val cache = object : LruCache<String, Bitmap>(48 * 1024 * 1024) {
        override fun sizeOf(key: String, value: Bitmap) = value.byteCount
    }
    private val colors = LruCache<String, Color>(512)

    suspend fun load(path: String, maxPx: Int): Bitmap? = withContext(Dispatchers.IO) {
        val key = "$path@$maxPx"
        cache.get(key) ?: run {
            val opts = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeFile(path, opts)
            if (opts.outWidth <= 0) return@run null
            var sample = 1
            while (opts.outWidth / (sample * 2) >= maxPx) sample *= 2
            BitmapFactory.decodeFile(path, BitmapFactory.Options().apply { inSampleSize = sample })?.also { cache.put(key, it) }
        }
    }

    /** A dark, muted colour from the cover for the Now Playing and list-header backgrounds. */
    suspend fun tint(path: String): Color? = withContext(Dispatchers.IO) {
        colors.get(path) ?: load(path, 160)?.let { bmp ->
            val p = Palette.from(bmp).maximumColorCount(16).generate()
            val rgb = (p.darkVibrantSwatch ?: p.vibrantSwatch ?: p.darkMutedSwatch ?: p.dominantSwatch)?.rgb ?: return@let null
            Color(rgb).also { colors.put(path, it) }
        }
    }
}

/** Cover art from a file, or the Midnight duotone gradient when there is none. */
@Composable
fun Cover(path: String?, seed: String, modifier: Modifier = Modifier, radius: Dp = 6.dp, maxPx: Int = 320, mood: String? = null) {
    val bmp by produceState<Bitmap?>(null, path, maxPx) { value = path?.let { CoverCache.load(it, maxPx) } }
    Box(modifier.clip(RoundedCornerShape(radius))) {
        val b = bmp
        if (b != null) {
            Image(b.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
        } else {
            GradientCover(seed, Modifier.fillMaxSize(), mood)
            if (path == null) Icon(Icons.Rounded.MusicNote, null, Modifier.align(Alignment.Center).fillMaxSize(0.38f), tint = Mid.Bone.copy(alpha = 0.35f))
        }
    }
}

@Composable
fun GradientCover(seed: String, modifier: Modifier, mood: String? = null) {
    val (light, dark) = Mid.pairFor(seed, mood)
    Box(
        modifier
            .background(Brush.linearGradient(listOf(light, dark)))
            .background(Brush.radialGradient(listOf(Color.White.copy(alpha = 0.14f), Color.Transparent), radius = 600f, center = androidx.compose.ui.geometry.Offset.Zero)),
    )
}

/** Two song covers faded into each other, left to right, the way mix tiles look. */
@Composable
fun FadedPairCover(first: String?, second: String?, seed: String, modifier: Modifier = Modifier, radius: Dp = 8.dp, label: String? = null, mood: String? = null, labelSize: Int = 17) {
    androidx.compose.foundation.layout.BoxWithConstraints(modifier.clip(RoundedCornerShape(radius))) {
        // Wide tiles (as on the desktop): each cover keeps its own side and they blend in the middle.
        // Square tiles: both covers fill the square and blend along the slanted seam.
        val wide = maxWidth > maxHeight * 1.4f
        val part = if (wide) 0.64f else 1f
        val single = second == null || second == first
        Cover(first, seed, if (single) Modifier.fillMaxSize() else Modifier.fillMaxHeight().fillMaxWidth(part).align(Alignment.CenterStart), 0.dp, mood = mood)
        if (!single) {
            Box(
                Modifier.fillMaxHeight().fillMaxWidth(part).align(Alignment.CenterEnd)
                    .graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }
                    .drawWithContent {
                        drawContent()
                        // Slanted seam like the desktop tiles: the second cover takes over lower down first
                        drawRect(
                            Brush.linearGradient(
                                0f to Color.Transparent, 1f to Color.Black,
                                // Fully opaque before the left cover ends (at 44 % of this box), so no hard edge shows
                                start = if (wide) androidx.compose.ui.geometry.Offset(0f, size.height * 0.47f) else androidx.compose.ui.geometry.Offset(size.width * 0.38f, size.height * 0.45f),
                                end = if (wide) androidx.compose.ui.geometry.Offset(size.width * 0.28f, size.height * 0.53f) else androidx.compose.ui.geometry.Offset(size.width * 0.62f, size.height * 0.55f),
                            ),
                            blendMode = BlendMode.DstIn,
                        )
                    },
            ) { Cover(second, seed + "2", Modifier.fillMaxSize(), 0.dp) }
        }
        // DESIGN.md gloss: one broad sheen from the top-left corner (light comes from the top-left)
        Box(Modifier.fillMaxSize().background(Brush.radialGradient(listOf(Color.White.copy(alpha = 0.14f), Color.Transparent), center = androidx.compose.ui.geometry.Offset.Zero, radius = 420f)))
        if (label != null) {
            // Dark enough under the label for 4.5:1 on any cover, including white ones
            Box(Modifier.fillMaxSize().background(Brush.verticalGradient(0.4f to Color.Transparent, 0.7f to Mid.Shadow.copy(alpha = 0.7f), 1f to Mid.Shadow.copy(alpha = 0.92f))))
            Text(
                label, Modifier.align(Alignment.BottomStart).padding(10.dp),
                color = Mid.Bone, fontWeight = FontWeight.Bold, fontSize = labelSize.sp, lineHeight = (labelSize + 2).sp, maxLines = 2,
            )
        }
    }
}

/** Four song covers in a 2x2 square, the desktop's playlist cover; fewer covers fall back to one. */
@Composable
fun QuadCover(covers: List<String?>, seed: String, modifier: Modifier = Modifier, radius: Dp = 8.dp, mood: String? = null, maxPx: Int = 320) {
    val four = covers.filterNotNull().distinct()
    if (four.size < 4) {
        Cover(four.firstOrNull(), seed, modifier, radius, maxPx, mood)
        return
    }
    androidx.compose.foundation.layout.Column(modifier.clip(RoundedCornerShape(radius))) {
        for (r in 0..1) androidx.compose.foundation.layout.Row(Modifier.weight(1f)) {
            for (c in 0..1) Cover(four[r * 2 + c], seed, Modifier.weight(1f).fillMaxSize(), 0.dp, maxPx / 2)
        }
    }
}
