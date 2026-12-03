package dev.thorraider.tr123.ui

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.Settings as AndroidSettings
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.RadioButtonDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.ClassicButton
import dev.thorraider.tr123.DriverMode
import dev.thorraider.tr123.FrameRate
import dev.thorraider.tr123.InputLayout
import dev.thorraider.tr123.Settings
import dev.thorraider.tr123.update.Updater.Phase

@Composable
fun Modifier.focusFrame(): Modifier {
    var focused by remember { mutableStateOf(false) }
    return this
        .onFocusChanged { focused = it.hasFocus }
        .border(2.dp, if (focused) Classic.torch else androidx.compose.ui.graphics.Color.Transparent, androidx.compose.foundation.shape.RoundedCornerShape(6.dp))
}

@Composable
fun SectionTitle(text: String) {
    GameText(text, height = Dp(18f), fallback = Classic.heading, modifier = Modifier.padding(top = 6.dp))
}

@Composable
fun <T> ChoiceRow(options: List<Pair<T, String>>, selected: T, enabled: Boolean = true, onSelect: (T) -> Unit) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        options.forEach { (value, label) ->
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.focusFrame().clickable(enabled = enabled) { onSelect(value) }.padding(end = 10.dp),
            ) {
                RadioButton(
                    selected = selected == value,
                    onClick = null,
                    enabled = enabled,
                    colors = RadioButtonDefaults.colors(selectedColor = Classic.torch, unselectedColor = Classic.muted),
                )
                Text(label, style = Classic.body)
            }
        }
    }
}

@Composable
fun SwitchRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.focusFrame().clickable { onChange(!checked) }.padding(end = 8.dp)) {
        Switch(
            checked = checked,
            onCheckedChange = null,
            colors = SwitchDefaults.colors(
                checkedTrackColor = Classic.bronze,
                checkedThumbColor = Classic.bronzeLight,
                uncheckedTrackColor = Classic.stoneDark,
                uncheckedThumbColor = Classic.muted,
                uncheckedBorderColor = Classic.muted,
            ),
        )
        Text("  $label", style = Classic.body)
    }
}

@Composable
fun OptionsPanel(activity: Activity, firstFocus: FocusRequester? = null) {
    val settings = remember { Settings(activity) }
    var installDir by remember { mutableStateOf(settings.installDir) }
    var driver by remember { mutableStateOf(settings.driverMode) }
    var skipIntro by remember { mutableStateOf(settings.skipIntro) }
    var skipLauncher by remember { mutableStateOf(settings.skipLauncher) }
    var startGame by remember { mutableStateOf(settings.startGame) }
    var fps by remember { mutableStateOf(settings.frameRate) }
    var theme by remember { mutableStateOf(settings.theme) }
    var layout by remember { mutableStateOf(settings.inputLayout) }
    var hideHud by remember { mutableStateOf(settings.hideGameHud) }
    var fbVibration by remember { mutableStateOf(settings.feedbackVibration) }
    var achievementSync by remember { mutableStateOf(settings.achievementSync) }
    val hasAccess = Build.VERSION.SDK_INT < Build.VERSION_CODES.R || Environment.isExternalStorageManager()
    val inGame = AppState.inGame

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (inGame) {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                GameButton("Resume", if (firstFocus != null) Modifier.focusRequester(firstFocus) else Modifier) { AppState.optionsOpen = false }
                GameButton("Exit game") { AppState.exitGame(activity) }
            }
            val launched = AppState.launchKey
            if (launched != null && launched != AppState.restartKey(skipIntro, startGame, driver, installDir)) {
                Column(
                    Modifier.fillMaxWidth()
                        .background(Classic.stoneDark.copy(alpha = 0.85f), RoundedCornerShape(6.dp))
                        .border(2.dp, Classic.torch, RoundedCornerShape(6.dp))
                        .padding(10.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    GameText("Restart required", height = 17.dp, fallback = Classic.heading)
                    Text("Some changed settings only apply when the game starts. Unsaved progress since your last save is lost on restart.", style = Classic.small.copy(color = Classic.parchment))
                    GameButton("Restart game") { AppState.restartGame(activity) }
                }
            }
        }
        SectionTitle("Theme")
        ChoiceRow(listOf(0 to "Automatic", 1 to "I", 2 to "II", 3 to "III"), theme) {
            theme = it
            settings.theme = it
            ThemeState.choice = it
        }

        SectionTitle("Lower screen")
        SwitchRow("Hide the game's bars on the upper screen", hideHud) {
            hideHud = it
            settings.hideGameHud = it
            AppState.hideGameHud = it
        }
        SwitchRow("Use the lower screen", AppState.lowerScreen) { AppState.setLowerScreen(activity, it) }

        SectionTitle("Achievements")
        SwitchRow("Show the achievements tab", AppState.achievementsTab) {
            settings.achievementsTab = it
            AppState.achievementsTab = it
            dev.thorraider.tr123.steam.SteamAchievements.tabEnabled = it
        }
        SwitchRow("Send unlocks to my Steam account", achievementSync) {
            achievementSync = it
            settings.achievementSync = it
            dev.thorraider.tr123.steam.SteamAchievements.syncEnabled = it
            if (it) dev.thorraider.tr123.steam.SteamAchievements.refresh()
        }
        Text("Needs the Steam sign-in below. Unlocks you earn here are added to your Steam profile; Thor Raider never removes achievements.", style = Classic.small)

        SectionTitle("Feedback")
        SwitchRow("Vibration", fbVibration) {
            fbVibration = it
            settings.feedbackVibration = it
            Feedback.vibration = it
            if (it) Feedback.tick()
        }

        SectionTitle("Controller layout")
        ChoiceRow(InputLayout.entries.map { it to it.label }, layout) {
            layout = it
            settings.inputLayout = it
            AppState.inputLayout = it
        }

        SectionTitle("Frame rate")
        ChoiceRow(FrameRate.entries.map { it to it.label }, fps) {
            fps = it
            settings.frameRate = it
            if (inGame) AppState.applyFrameRate(it.fps)
        }

        SectionTitle("Startup")
        SwitchRow("Skip the launcher", skipLauncher) { skipLauncher = it; settings.skipLauncher = it }
        SwitchRow("Skip logos and legal screens", skipIntro) { skipIntro = it; settings.skipIntro = it }
        Text("Boot into", style = Classic.small)
        ChoiceRow(listOf(0 to "Game select", 1 to "I", 2 to "II", 3 to "III"), startGame) {
            startGame = it
            settings.startGame = it
            ThemeState.preferredGame = if (it in 1..3) it else 1
        }

        if (inGame) Text("Skip logos, boot into and game folder need a restart.", style = Classic.small)

        SectionTitle("Game files")
        OutlinedTextField(
            value = installDir,
            onValueChange = { installDir = it; settings.installDir = it; AppState.prepared = false; GameFonts.installDir = it },
            modifier = Modifier.fillMaxWidth(),
            singleLine = true,
            textStyle = Classic.body,
            label = { Text("Folder containing tomb123.exe", style = Classic.small) },
            enabled = !inGame,
        )
        Text(if (settings.installLooksValid()) "Game files found" else "tomb123.exe and the folders 1, 2, 3 are required", style = Classic.small)
        if (!hasAccess) {
            ClassicButton("Allow folder access") {
                activity.startActivity(Intent(AndroidSettings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:${activity.packageName}")))
            }
        }

        SteamSection(activity, settings, installDir) { installDir = it; settings.installDir = it; GameFonts.installDir = it }

        UpdateSection(activity, settings)

        SectionTitle("Translation")
        if (AppState.busy) LinearProgressIndicator(progress = { AppState.progress }, modifier = Modifier.fillMaxWidth(), color = Classic.torch)
        if (AppState.status.isNotEmpty()) Text(AppState.status, style = Classic.small)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            ClassicButton("Prepare", enabled = !AppState.busy && !inGame && settings.installLooksValid()) { AppState.prepare(activity) }
            ClassicButton("Re-translate", enabled = !AppState.busy && !inGame && settings.installLooksValid()) {
                AppState.clearCache(activity)
                AppState.prepare(activity)
            }
            ClassicButton("Clear cache", enabled = !AppState.busy && !inGame) { AppState.clearCache(activity) }
        }
    }
}

@Composable
fun UpdateSection(activity: Activity, settings: Settings) {
    val U = dev.thorraider.tr123.update.Updater
    var autoCheck by remember { mutableStateOf(settings.updateCheck) }
    val installed = remember { U.installedVersion(activity) }
    SectionTitle("App updates")
    Text("Installed: $installed", style = Classic.small)
    val r = U.release
    when (U.phase) {
        Phase.CHECKING -> LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = Classic.torch)
        Phase.UP_TO_DATE -> Text("You have the latest version" + (r?.let { " (${it.version})" } ?: "") + ".", style = Classic.small)
        Phase.AVAILABLE, Phase.KEY_MISMATCH, Phase.FAILED -> if (r != null && U.newer(r.version, installed)) {
            Text("Version ${r.version} is available.", style = Classic.body)
            val notes = r.notes.lines().filter { it.isNotBlank() && !it.startsWith(">") }.take(8).joinToString("\n")
            if (notes.isNotBlank()) Text(notes, style = Classic.small)
        }
        Phase.DOWNLOADING -> {
            Text("Downloading ${r?.version ?: ""}…", style = Classic.small)
            LinearProgressIndicator(progress = { U.progress }, modifier = Modifier.fillMaxWidth(), color = Classic.torch)
        }
        Phase.INSTALLING -> Text("Installing… Android may ask you to confirm.", style = Classic.small)
        Phase.IDLE -> {}
    }
    if (U.message.isNotEmpty()) Text(U.message, style = Classic.small.copy(color = Classic.parchment))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        val busy = U.phase == Phase.CHECKING || U.phase == Phase.DOWNLOADING || U.phase == Phase.INSTALLING
        ClassicButton("Check now", enabled = !busy) { U.check(activity) }
        if (r != null && U.newer(r.version, installed) && U.phase != Phase.KEY_MISMATCH) {
            ClassicButton("Download and install", enabled = !busy && !AppState.inGame) { U.downloadAndInstall(activity) }
        }
    }
    if (AppState.inGame && r != null && U.newer(r.version, installed)) Text("Exit the game to install the update.", style = Classic.small)
    SwitchRow("Check for updates when the app starts", autoCheck) { autoCheck = it; settings.updateCheck = it }
}
