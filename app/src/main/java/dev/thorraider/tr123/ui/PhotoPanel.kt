package dev.thorraider.tr123.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.NativeBridge
import dev.thorraider.tr123.Screenshots
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** One photo-mode option as the game keeps it (see thor::PhotoOption). */
class PhotoOption(val index: Int, val textId: Int, val type: Int, val value: Int, val step: Int, val min: Int, val max: Int) {
    val slider get() = type == 2 || type == 3
}

// The games' PM_* texts, by text id.
private val PHOTO_LABELS = mapOf(
    0x43 to "Roll", 0x44 to "Field of view", 0x45 to "Focal distance", 0x46 to "Aperture",
    0x47 to "Filter", 0x48 to "Filter intensity", 0x49 to "Vignette", 0x4A to "Vignette intensity",
    0x4B to "Pose", 0x4C to "Face", 0x4D to "Outfit", 0x4E to "Weapon", 0x4F to "Golden gun",
)
private val CAMERA = setOf(0x43, 0x44, 0x45, 0x46)
private val EFFECTS = setOf(0x47, 0x48, 0x49, 0x4A)

/**
 * Photo tab: enters and leaves the game's own photo mode, mirrors its settings on the lower screen and takes
 * screenshots of the upper screen. The camera itself is moved with the sticks, as in the game.
 */
@Composable
fun PhotoPanel() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var active by remember { mutableStateOf(false) }
    var options by remember { mutableStateOf<List<PhotoOption>>(emptyList()) }
    var message by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    var outfitUnlocks by remember { mutableStateOf(0) }
    LaunchedEffect(Unit) {
        while (true) {
            if (AppState.inGame) {
                active = runCatching { NativeBridge.photoActive() }.getOrDefault(false)
                val v = if (active) runCatching { NativeBridge.photoOptions() }.getOrNull() ?: IntArray(0) else IntArray(0)
                if (active) outfitUnlocks = runCatching { NativeBridge.photoOutfitUnlocks() }.getOrDefault(0)
                options = (0 until v.size / 7).map { i -> PhotoOption(v[i * 7], v[i * 7 + 1], v[i * 7 + 2], v[i * 7 + 3], v[i * 7 + 4], v[i * 7 + 5], v[i * 7 + 6]) }
            } else {
                active = false
                options = emptyList()
            }
            delay(150)
        }
    }

    Column(verticalArrangement = Arrangement.spacedBy(10.dp), modifier = Modifier.padding(4.dp)) {
        if (!AppState.inGame) {
            GameText("Not in a level", height = 16.dp, fallback = Classic.body)
            return@Column
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            GameButton(if (active) "Exit photo mode" else "Photo mode", textHeight = 15.dp) {
                Feedback.tick()
                NativeBridge.photoMode(!active)
            }
            GameButton("Screenshot", textHeight = 15.dp, enabled = !busy) {
                Feedback.tick()
                busy = true
                message = ""
                scope.launch {
                    NativeBridge.requestScreenshot()
                    var shot: IntArray? = null
                    repeat(40) {
                        if (shot == null) {
                            delay(50)
                            shot = runCatching { NativeBridge.takeScreenshot() }.getOrNull()
                        }
                    }
                    val s = shot
                    message = if (s == null || s.size < 2) "The screenshot could not be taken." else {
                        val name = withContext(Dispatchers.IO) {
                            Screenshots.save(context, s.copyOfRange(2, s.size), s[0], s[1], ThemeState.runningGame)
                        }
                        if (name != null) "Saved $name in ${Screenshots.FOLDER}" else "The screenshot could not be saved."
                    }
                    busy = false
                }
            }
        }
        if (message.isNotEmpty()) InfoText(message)
        if (!active) {
            InfoText("Photo mode freezes the game and frees the camera: move it with the sticks, set it up here, then take the screenshot. Lara has to be standing in normal play (no cutscene, fixed camera or menu).")
            return@Column
        }
        val groups = listOf(
            "Camera" to options.filter { it.textId in CAMERA },
            "Effects" to options.filter { it.textId in EFFECTS && it.max > it.min },
            "Lara" to options.filter { it.textId !in CAMERA && it.textId !in EFFECTS },
        )
        for ((title, list) in groups) {
            if (list.isEmpty()) continue
            SectionTitle(title)
            for (o in list) PhotoOptionRow(o, outfitUnlocks)
        }
    }
}

// Outfit values 14 and up (outfits 15+) are unlockables; the game only shows them once bit (value - 14) of the
// unlock mask is set, so locked ones are skipped.
private fun outfitAllowed(value: Int, unlocks: Int) = value < 14 || value - 14 > 31 || (unlocks ushr (value - 14)) and 1 == 1

@Composable
private fun PhotoOptionRow(o: PhotoOption, outfitUnlocks: Int) {
    val label = PHOTO_LABELS[o.textId] ?: "Option ${o.index + 1}"
    if (o.slider) {
        // Local value while dragging; the game's value is shown again once it has caught up.
        var dragging by remember(o.index) { mutableStateOf<Float?>(null) }
        Column {
            Row(verticalAlignment = Alignment.CenterVertically) {
                GameText(label, height = 13.dp, fallback = Classic.body, modifier = Modifier.weight(1f))
                GameText((dragging?.toInt() ?: o.value).toString(), height = 13.dp, fallback = Classic.body)
            }
            Slider(
                value = dragging ?: o.value.toFloat(),
                onValueChange = { v ->
                    val snapped = (Math.round((v - o.min) / o.step.coerceAtLeast(1).toFloat()) * o.step.coerceAtLeast(1) + o.min).toFloat()
                    dragging = snapped
                    NativeBridge.photoSet(o.index, snapped.toInt())
                },
                onValueChangeFinished = { dragging = null },
                valueRange = o.min.toFloat()..o.max.toFloat(),
                colors = SliderDefaults.colors(thumbColor = Classic.torch, activeTrackColor = Classic.bronze, inactiveTrackColor = Classic.stoneDark),
            )
        }
    } else {
        val values = (o.min..o.max).filter { o.textId != 0x4D || outfitAllowed(it, outfitUnlocks) }
        val pos = values.indexOf(o.value)
        val prev = values.lastOrNull { it < o.value }
        val next = values.firstOrNull { it > o.value }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            GameText(label, height = 13.dp, fallback = Classic.body, modifier = Modifier.weight(1f))
            GameButton("<", textHeight = 14.dp, enabled = prev != null) {
                Feedback.tick()
                if (prev != null) NativeBridge.photoSet(o.index, prev)
            }
            GameText(if (pos >= 0) "${pos + 1} / ${values.size}" else "- / ${values.size}", height = 13.dp, fallback = Classic.body, modifier = Modifier.width(64.dp))
            GameButton(">", textHeight = 14.dp, enabled = next != null) {
                Feedback.tick()
                if (next != null) NativeBridge.photoSet(o.index, next)
            }
        }
    }
}
