package dev.thorraider.tr123.ui

import android.content.Context
import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.Settings
import dev.thorraider.tr123.steam.SteamAchievements
import dev.thorraider.tr123.steam.SteamSession
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.text.DateFormat
import java.util.Date

@Composable
fun AchievementsPanel() {
    val context = LocalContext.current
    val settings = remember { Settings(context) }
    LaunchedEffect(Unit) {
        SteamSession.init(context)
        SteamAchievements.readLocal(settings.dataDir)
        SteamAchievements.watch(settings.dataDir)
        SteamAchievements.refresh()
    }
    val list = SteamAchievements.achievements
    val local = SteamAchievements.localUnlocked
    Column(verticalArrangement = Arrangement.spacedBy(10.dp), modifier = Modifier.padding(6.dp)) {
        if (list.isEmpty()) {
            if (SteamAchievements.loading) LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = Classic.torch)
            if (SteamAchievements.status.isNotEmpty()) GameParagraph(SteamAchievements.status, height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
            if (local.isNotEmpty()) {
                SectionTitle("Unlocked here")
                local.sorted().forEach { GameParagraph(it, height = 13.dp, fallback = Classic.body) }
            } else if (!SteamAchievements.loading) {
                GameText("No achievements yet", height = 16.dp, fallback = Classic.body)
            }
            return@Column
        }
        val unlocked = list.count { it.unlockedOnSteam || it.apiName in local }
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            GameText("Unlocked", height = 17.dp, fallback = Classic.heading, modifier = Modifier.weight(1f))
            GameText("$unlocked / ${list.size}", height = 17.dp, fallback = Classic.heading)
        }
        if (SteamAchievements.loading) LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = Classic.torch)
        if (SteamAchievements.status.isNotEmpty()) GameParagraph(SteamAchievements.status, height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
        val pending = SteamAchievements.pending.size
        if (pending > 0 && !settings.achievementSync) {
            GameParagraph("$pending unlocked here but not on Steam. Turn on Steam sync in Options to send them.", height = 11.dp, fallback = Classic.small)
        }
        list.sortedWith(compareByDescending<SteamAchievements.Achievement> { it.unlockedOnSteam || it.apiName in local }.thenByDescending { it.steamUnlockTime })
            .forEach { AchievementRow(it, it.apiName in local) }
    }
}

@Composable
private fun AchievementRow(a: SteamAchievements.Achievement, unlockedHere: Boolean) {
    val unlocked = a.unlockedOnSteam || unlockedHere
    val secret = a.hidden && !unlocked
    Row(
        Modifier.fillMaxWidth()
            .background(Classic.stoneDark.copy(alpha = 0.55f), RoundedCornerShape(6.dp))
            .padding(8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        val icon = achievementIcon(a.iconUrl(unlocked))
        Box(Modifier.size(48.dp).clip(RoundedCornerShape(4.dp)).background(Classic.stone).alpha(if (unlocked) 1f else 0.6f)) {
            if (icon != null) Image(icon, contentDescription = null, modifier = Modifier.size(48.dp))
        }
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            GameParagraph(if (secret) "Hidden achievement" else a.name.ifEmpty { a.apiName }, height = 13.dp, fallback = Classic.body.copy(color = if (unlocked) Classic.bronzeLight else Classic.parchment))
            if (!secret && a.description.isNotEmpty()) GameParagraph(a.description, height = 11.dp, fallback = Classic.small)
            val state = when {
                a.unlockedOnSteam -> "Unlocked " + DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(a.steamUnlockTime * 1000L))
                unlockedHere -> "Unlocked here, not on Steam yet"
                else -> null
            }
            if (state != null) GameParagraph(state, height = 11.dp, fallback = Classic.small.copy(color = Classic.torch))
        }
    }
}

@Composable
private fun achievementIcon(url: String): ImageBitmap? {
    val context = LocalContext.current
    val image by produceState<ImageBitmap?>(null, url) { value = withContext(Dispatchers.IO) { AchievementIcons.load(context, url) } }
    return image
}

private object AchievementIcons {
    private val memory = HashMap<String, ImageBitmap>()

    fun load(context: Context, url: String): ImageBitmap? {
        synchronized(memory) { memory[url]?.let { return it } }
        val name = url.substringAfterLast('/').ifEmpty { return null }
        val dir = File(context.cacheDir, "achievement-icons").apply { mkdirs() }
        val file = File(dir, name)
        if (!file.isFile) {
            runCatching {
                val conn = URL(url).openConnection() as HttpURLConnection
                conn.connectTimeout = 10000
                conn.readTimeout = 15000
                val bytes = conn.inputStream.use { it.readBytes() }
                conn.disconnect()
                val tmp = File(dir, "$name.part")
                tmp.writeBytes(bytes)
                tmp.renameTo(file)
            }
        }
        val bmp = runCatching { BitmapFactory.decodeFile(file.absolutePath)?.asImageBitmap() }.getOrNull() ?: return null
        synchronized(memory) { memory[url] = bmp }
        return bmp
    }
}
