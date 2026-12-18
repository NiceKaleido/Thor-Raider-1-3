package dev.thorraider.tr123.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import dev.thorraider.tr123.NativeBridge
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.roundToInt

class GlyphRect(val x: Int, val y: Int, val w: Int, val h: Int, val baseline: Int)

class GameFont(val image: ImageBitmap, val glyphs: Map<Char, GlyphRect>) {
    private val text = glyphs.filterKeys { it < '\uE000' }.values
    val capHeight: Int = glyphs['H']?.baseline ?: text.first().baseline
    val ascent: Int = text.maxOf { it.baseline }
    val descent: Int = text.maxOf { it.h - it.baseline }
    val spaceWidth: Int = ((glyphs['n']?.w ?: text.first().w) * 0.6f).roundToInt()
    val pixelated: Boolean = image.width <= 512
}

object GameFonts {
    private val fonts = mutableStateMapOf<Int, GameFont>()
    private val loading = java.util.Collections.synchronizedSet(mutableSetOf<Int>())
    private val failures = java.util.concurrent.ConcurrentHashMap<Int, Long>()
    var installDir: String = ""

    /** Forgets the loaded fonts (they are read again from the game files on next use). */
    fun reset() {
        fonts.clear()
        failures.clear()
        loading.clear()
    }

    fun get(game: Int): GameFont? {
        val classic = ThemeState.classic
        val key = game * 2 + if (classic) 1 else 0
        // A download fills the font files piece by piece: until it is done, the fallback typeface is used.
        if (dev.thorraider.tr123.steam.GameDownload.running) return null
        fonts[key]?.let { return it }
        val now = android.os.SystemClock.elapsedRealtime()
        if (installDir.isEmpty() || now - (failures[key] ?: 0L) < 5000L || !loading.add(key)) return fonts[game * 2]
        Thread {
            val loaded = load(game, classic)
            if (loaded != null) {
                fonts[key] = loaded
            } else {
                failures[key] = android.os.SystemClock.elapsedRealtime()
                loading.remove(key)
            }
        }.start()
        return fonts[game * 2]
    }

    private fun load(game: Int, classic: Boolean): GameFont? {
        run {
            val path = File(installDir, "$game/TEX/" + (if (classic) "FONT0_OG.DDS" else "FONT0.DDS")).absolutePath
            val buffer = ByteBuffer.allocateDirect(1024 * 1024 * 4).order(ByteOrder.nativeOrder())
            val table = runCatching { NativeBridge.loadFont(path, buffer) }.getOrNull() ?: return null
            val w = table[0]
            val h = table[1]
            val n = table[2]
            if (w * h * 4 > buffer.capacity()) return null
            val bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
            buffer.rewind()
            bitmap.copyPixelsFromBuffer(buffer)
            val glyphs = HashMap<Char, GlyphRect>()
            for (i in 0 until n) {
                val o = 3 + i * 6
                glyphs[table[o].toChar()] = GlyphRect(table[o + 1], table[o + 2], table[o + 3], table[o + 4], table[o + 5])
            }
            return if (glyphs.isNotEmpty()) GameFont(bitmap.asImageBitmap(), glyphs) else null
        }
    }
}

@Composable
/** Draws [text] with the game's own font. [ink] recolours the glyphs in one solid colour (for labels on parchment). */
fun GameText(text: String, height: Dp, fallback: TextStyle, modifier: Modifier = Modifier, ink: androidx.compose.ui.graphics.Color? = null) {
    val font = GameFonts.get(ThemeState.activeGame)
    if (font == null) {
        Text(text, style = if (ink != null) fallback.copy(color = ink) else fallback, modifier = modifier)
        return
    }
    val density = LocalDensity.current
    val targetPx = with(density) { height.toPx() }
    val scale = targetPx / font.capHeight
    val spacing = (font.capHeight * 0.06f)
    var widthUnits = 0f
    for (c in text) {
        val g = font.glyphs[c]
        widthUnits += if (g == null) font.spaceWidth.toFloat() else g.w + spacing
    }
    val lineUnits = (font.ascent + font.descent).toFloat()
    val widthDp = with(density) { (widthUnits * scale).toDp() }
    val heightDp = with(density) { (lineUnits * scale).toDp() }
    val tint = ThemeState.palette.fontTint
    val layered = if (tint != null || ink != null) Modifier.graphicsLayer(compositingStrategy = androidx.compose.ui.graphics.CompositingStrategy.Offscreen) else Modifier
    Canvas(modifier.width(widthDp).height(heightDp).then(layered)) {
        var x = 0f
        for (c in text) {
            val g = font.glyphs[c]
            if (g == null) {
                x += font.spaceWidth * scale
                continue
            }
            val top = (font.ascent - g.baseline) * scale
            drawImage(
                image = font.image,
                srcOffset = IntOffset(g.x, g.y),
                srcSize = IntSize(g.w, g.h),
                dstOffset = IntOffset(x.roundToInt(), top.roundToInt()),
                dstSize = IntSize((g.w * scale).roundToInt().coerceAtLeast(1), (g.h * scale).roundToInt().coerceAtLeast(1)),
                filterQuality = if (font.pixelated) androidx.compose.ui.graphics.FilterQuality.None else androidx.compose.ui.graphics.FilterQuality.Low,
            )
            x += (g.w + spacing) * scale
        }
        if (ink != null) {
            drawRect(ink, blendMode = androidx.compose.ui.graphics.BlendMode.SrcIn)
        } else if (tint != null) {
            val top = font.ascent - font.capHeight
            drawRect(
                Brush.verticalGradient(tint, startY = top * scale, endY = font.ascent * scale),
                blendMode = androidx.compose.ui.graphics.BlendMode.Modulate,
            )
        }
    }
}


/**
 * Multi-line text in the game's font: wraps at word boundaries to the available width (and at '\n').
 * Falls back to [fallback] while the font is not loaded.
 */
@Composable
fun GameParagraph(text: String, height: Dp, fallback: TextStyle, modifier: Modifier = Modifier, ink: androidx.compose.ui.graphics.Color? = null) {
    val font = GameFonts.get(ThemeState.activeGame)
    if (font == null) {
        Text(text, style = if (ink != null) fallback.copy(color = ink) else fallback, modifier = modifier)
        return
    }
    androidx.compose.foundation.layout.BoxWithConstraints(modifier) {
        val density = LocalDensity.current
        val scale = with(density) { height.toPx() } / font.capHeight
        val spacing = font.capHeight * 0.06f
        fun widthOf(s: String): Float = s.fold(0f) { acc, c -> acc + (font.glyphs[c]?.let { it.w + spacing } ?: font.spaceWidth.toFloat()) } * scale
        val maxPx = if (constraints.hasBoundedWidth) constraints.maxWidth.toFloat() else Float.MAX_VALUE
        val lines = ArrayList<String>()
        for (para in text.split('\n')) {
            var line = ""
            for (word in para.split(' ')) {
                val candidate = if (line.isEmpty()) word else "$line $word"
                if (line.isNotEmpty() && widthOf(candidate) > maxPx) {
                    lines.add(line)
                    line = word
                } else line = candidate
            }
            lines.add(line)
        }
        androidx.compose.foundation.layout.Column(verticalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(height * 0.3f)) {
            for (l in lines) GameText(l, height, fallback, ink = ink)
        }
    }
}
