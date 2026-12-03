package dev.thorraider.tr123.ui

import android.graphics.Bitmap
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.NativeBridge
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.max
import kotlin.random.Random

object GameArt {
    private val images = mutableStateMapOf<String, ImageBitmap>()
    private val loading = mutableSetOf<String>()

    fun get(relative: String, maxWidth: Int = 1024): ImageBitmap? {
        images[relative]?.let { return it }
        val dir = GameFonts.installDir
        if (dir.isEmpty() || !loading.add(relative)) return null
        Thread {
            val buffer = ByteBuffer.allocateDirect(maxWidth * maxWidth * 4).order(ByteOrder.nativeOrder())
            val dims = runCatching { NativeBridge.loadImage(File(dir, relative).absolutePath, maxWidth, buffer) }.getOrNull() ?: return@Thread
            val bmp = Bitmap.createBitmap(dims[0], dims[1], Bitmap.Config.ARGB_8888)
            buffer.rewind()
            bmp.copyPixelsFromBuffer(buffer)
            images[relative] = bmp.asImageBitmap()
        }.start()
        return null
    }
}

private fun meanderTile(s: Float): Path = Path().apply {
    val u = s / 8f
    moveTo(0f, 7 * u)
    lineTo(0f, u)
    lineTo(6 * u, u)
    lineTo(6 * u, 5 * u)
    lineTo(2 * u, 5 * u)
    lineTo(2 * u, 3 * u)
    lineTo(4 * u, 3 * u)
    moveTo(0f, 7 * u)
    lineTo(8 * u, 7 * u)
}

@Composable
fun GameBackdrop(modifier: Modifier = Modifier) {
    val game = ThemeState.activeGame
    val p = ThemeState.palette
    Box(
        modifier.fillMaxSize().drawWithCache {
            val tile = 44.dp.toPx()
            val line = 1.6.dp.toPx()
            val motif = p.accent.copy(alpha = 0.16f)
            val motifDeep = Color.Black.copy(alpha = 0.35f)
            val rnd = Random(game * 7919)
            val specks = List(1400) {
                Triple(Offset(rnd.nextFloat() * size.width, rnd.nextFloat() * size.height), 0.6f + rnd.nextFloat() * 2.2f, rnd.nextFloat())
            }
            val motifPath = Path()
            when (game) {
                1 -> {
                    val band = meanderTile(tile)
                    var y = tile * 0.5f
                    while (y < size.height) {
                        var x = 0f
                        while (x < size.width) {
                            motifPath.addPath(band, Offset(x, y))
                            x += tile
                        }
                        y += tile * 3.2f
                    }
                }
                2 -> {
                    var y = -tile
                    while (y < size.height + tile) {
                        var x = -tile
                        while (x < size.width + tile) {
                            motifPath.moveTo(x, y + tile / 2)
                            motifPath.lineTo(x + tile / 2, y)
                            motifPath.lineTo(x + tile, y + tile / 2)
                            motifPath.lineTo(x + tile / 2, y + tile)
                            motifPath.close()
                            motifPath.addOval(androidx.compose.ui.geometry.Rect(Offset(x + tile / 2, y + tile / 2), tile * 0.12f))
                            x += tile
                        }
                        y += tile
                    }
                }
                else -> {
                    var y = 0f
                    var row = 0
                    while (y < size.height + tile) {
                        var x = if (row % 2 == 0) 0f else -tile / 2
                        motifPath.moveTo(x, y + tile * 0.35f)
                        while (x < size.width + tile) {
                            motifPath.lineTo(x + tile / 2, y)
                            motifPath.lineTo(x + tile, y + tile * 0.35f)
                            x += tile
                        }
                        y += tile * 0.9f
                        row++
                    }
                }
            }
            onDrawBehind {
                drawRect(Brush.verticalGradient(listOf(p.stone, p.stoneDark)))
                for ((o, r, a) in specks) {
                    drawCircle(if (a > 0.5f) Color.Black.copy(alpha = a * 0.22f) else p.accentLight.copy(alpha = a * 0.06f), radius = r, center = o)
                }
                translate(line, line) {
                    drawPath(motifPath, motifDeep, style = Stroke(width = line * 1.4f, cap = StrokeCap.Square, join = StrokeJoin.Miter))
                }
                drawPath(motifPath, motif, style = Stroke(width = line, cap = StrokeCap.Square, join = StrokeJoin.Miter))
                drawRect(
                    Brush.radialGradient(
                        listOf(Color.Transparent, Color.Black.copy(alpha = 0.7f)),
                        center = Offset(size.width / 2, size.height / 2),
                        radius = max(size.width, size.height) * 0.72f,
                    ),
                )
            }
        },
    )
}
