package dev.thorraider.tr123.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlin.random.Random

data class Palette(
    val stoneDark: Color,
    val stone: Color,
    val accent: Color,
    val accentLight: Color,
    val accentDeep: Color,
    val highlight: Color,
    val text: Color,
    val muted: Color,
    val fontTint: List<Color>? = null,
)

object ThemeState {
    var choice by mutableIntStateOf(0)
    var runningGame by mutableIntStateOf(0)
    var classic by mutableStateOf(false)
    var preferredGame by mutableIntStateOf(1)

    val activeGame: Int
        get() = when {
            choice in 1..3 -> choice
            runningGame in 1..3 -> runningGame
            preferredGame in 1..3 -> preferredGame
            else -> 1
        }

    val palette: Palette get() = palettes[activeGame - 1]

    private val palettes = listOf(
        Palette(Color(0xFF15110D), Color(0xFF2A221A), Color(0xFFB0823F), Color(0xFFE2B86A), Color(0xFF6E4E22), Color(0xFFF2A33A), Color(0xFFE8DCC0), Color(0xFF9C8E76)),
        Palette(Color(0xFF0B130D), Color(0xFF1A2A1D), Color(0xFF3F9C46), Color(0xFF8EDC7E), Color(0xFF1F5426), Color(0xFFC6F08A), Color(0xFFDDEBD8), Color(0xFF86A08A)),
        Palette(Color(0xFF140B08), Color(0xFF2C1810), Color(0xFFC8662A), Color(0xFFF6EDE3), Color(0xFF6E2E12), Color(0xFFFF9A3C), Color(0xFFF1E4D6), Color(0xFFA88F7E), listOf(Color(0xFFFFE39A), Color(0xFFF5A648), Color(0xFFC9581E))),
    )
}

object Classic {
    val stoneDark get() = ThemeState.palette.stoneDark
    val stone get() = ThemeState.palette.stone
    val bronze get() = ThemeState.palette.accent
    val bronzeLight get() = ThemeState.palette.accentLight
    val torch get() = ThemeState.palette.highlight
    val parchment get() = ThemeState.palette.text
    val muted get() = ThemeState.palette.muted

    val title get() = TextStyle(fontFamily = FontFamily.Serif, fontWeight = FontWeight.Bold, fontSize = 34.sp, letterSpacing = 4.sp, color = bronzeLight)
    val heading get() = TextStyle(fontFamily = FontFamily.Serif, fontWeight = FontWeight.SemiBold, fontSize = 20.sp, letterSpacing = 2.sp, color = bronzeLight)
    val body get() = TextStyle(fontFamily = FontFamily.Serif, fontSize = 16.sp, color = parchment)
    val small get() = TextStyle(fontFamily = FontFamily.Serif, fontSize = 13.sp, color = muted)
}

@Composable
fun ClassicTheme(content: @Composable () -> Unit) {
    val p = ThemeState.palette
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = p.accent,
            onPrimary = p.stoneDark,
            secondary = p.highlight,
            background = p.stoneDark,
            surface = p.stone,
            onSurface = p.text,
            onBackground = p.text,
            outline = p.accentDeep,
        ),
        content = content,
    )
}

fun Modifier.stoneBackground(seed: Int = 7): Modifier = this.drawBehind {
    val p = ThemeState.palette
    drawRect(Brush.verticalGradient(listOf(p.stone, p.stoneDark)))
    val rnd = Random(seed)
    repeat(900) {
        val x = rnd.nextFloat() * size.width
        val y = rnd.nextFloat() * size.height
        val a = rnd.nextFloat() * 0.08f
        drawCircle(if (rnd.nextBoolean()) Color.Black.copy(alpha = a) else Color.White.copy(alpha = a * 0.5f), radius = 1f + rnd.nextFloat() * 3f, center = Offset(x, y))
    }
    val rows = 9
    for (r in 1 until rows) {
        val y = size.height * r / rows
        drawLine(Color.Black.copy(alpha = 0.25f), Offset(0f, y), Offset(size.width, y), strokeWidth = 2f)
    }
}

@Composable
fun BronzePanel(modifier: Modifier = Modifier, content: @Composable BoxScope.() -> Unit) {
    val p = ThemeState.palette
    val shape = CutCornerShape(10.dp)
    Box(
        modifier
            .border(BorderStroke(2.dp, Brush.linearGradient(listOf(p.accentLight, p.accent, p.accentDeep))), shape)
            .background(p.stoneDark.copy(alpha = 0.82f), shape)
            .padding(18.dp),
        content = content,
    )
}
