package dev.thorraider.tr123.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.NativeBridge
import kotlinx.coroutines.delay

private const val FRAMES_PER_SECOND = 30
private const val UNITS_PER_METRE = 419

@Composable
fun StatsPanel() {
    var stats by remember { mutableStateOf<IntArray?>(null) }
    LaunchedEffect(Unit) {
        while (true) {
            stats = if (AppState.inGame) runCatching { NativeBridge.levelStats() }.getOrNull()?.takeIf { it[0] == 1 } else null
            delay(500)
        }
    }
    val s = stats
    Column(verticalArrangement = Arrangement.spacedBy(12.dp), modifier = Modifier.padding(6.dp)) {
        if (s == null) {
            GameText("Not in a level", height = 16.dp, fallback = Classic.body)
            return@Column
        }
        val seconds = s[1] / FRAMES_PER_SECOND
        val time = "%d:%02d:%02d".format(seconds / 3600, seconds / 60 % 60, seconds % 60)
        val medi = s[7] / 2.0
        StatRow("Time taken", time)
        StatRow("Secrets found", s[6].toString())
        StatRow("Kills", s[5].toString())
        StatRow("Ammo used", s[2].toString())
        StatRow("Hits", s[3].toString())
        StatRow("Health packs used", if (s[7] % 2 == 0) "%.0f".format(medi) else "%.1f".format(medi))
        StatRow("Distance travelled", "${s[4] / UNITS_PER_METRE}m")
    }
}

@Composable
private fun StatRow(label: String, value: String) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        GameText(label, height = 17.dp, fallback = Classic.body, modifier = Modifier.weight(1f))
        GameText(value, height = 17.dp, fallback = Classic.body)
    }
}
