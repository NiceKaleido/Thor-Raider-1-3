package dev.thorraider.tr123

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.thorraider.tr123.ui.BronzePanel
import dev.thorraider.tr123.ui.Classic
import dev.thorraider.tr123.ui.ClassicTheme
import dev.thorraider.tr123.ui.GameText
import dev.thorraider.tr123.ui.OptionsPanel
import dev.thorraider.tr123.ui.stoneBackground

class LauncherActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        dev.thorraider.tr123.steam.SteamSession.init(this)
        super.onCreate(savedInstanceState)
        AppState.init(this)
        dev.thorraider.tr123.update.Updater.checkIfDue(this)
        setContent { ClassicTheme { LauncherScreen() } }
        val settings = Settings(this)
        val auto = intent.getBooleanExtra("auto", false) || (settings.skipLauncher && savedInstanceState == null && !intent.getBooleanExtra("noauto", false))
        if (auto && settings.installLooksValid()) AppState.play(this)
    }

    override fun onStart() {
        super.onStart()
        if (!AppState.inGame) AppState.openCompanion(this)
    }

    override fun onStop() {
        AppState.closeCompanion(this)
        super.onStop()
    }

    override fun onResume() {
        super.onResume()
        AppState.inGame = false
    }

    @Composable
    private fun LauncherScreen() {
        val settings = remember { Settings(this) }
        val hasSecond = AppState.lowerScreen && remember { AppState.secondDisplay(this) != null }
        var showOptions by remember { mutableStateOf(false) }

        Box(Modifier.fillMaxSize().stoneBackground(), contentAlignment = Alignment.Center) {
            Row(
                Modifier.fillMaxSize().padding(horizontal = 32.dp, vertical = 20.dp),
                horizontalArrangement = Arrangement.spacedBy(28.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    GameText("Thor Raider", height = 40.dp, fallback = Classic.title.copy(fontSize = 44.sp))
                    GameText("Remastered I  II  III", height = 18.dp, fallback = Classic.heading)
                    Text(
                        when {
                            !settings.installLooksValid() -> "Choose your game folder in the options" + if (hasSecond) " on the lower screen." else "."
                            AppState.status.isNotEmpty() -> AppState.status
                            else -> "Game files found."
                        },
                        style = Classic.body,
                    )
                    if (AppState.busy) LinearProgressIndicator(progress = { AppState.progress }, modifier = Modifier.fillMaxWidth(), color = Classic.torch)
                    if (hasSecond) Text("Options are on the lower screen.", style = Classic.small)
                    val update = dev.thorraider.tr123.update.Updater.release
                    if (update != null && dev.thorraider.tr123.update.Updater.newer(update.version, dev.thorraider.tr123.update.Updater.installedVersion(this@LauncherActivity))) {
                        Text("Version ${update.version} is available: Options → App updates.", style = Classic.small.copy(color = Classic.torch))
                    }
                }
                Column(Modifier.width(300.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                    BigButton("Play", enabled = !AppState.busy && settings.installLooksValid()) { AppState.play(this@LauncherActivity) }
                    BigButton("Prepare", enabled = !AppState.busy && settings.installLooksValid()) { AppState.prepare(this@LauncherActivity) }
                    if (!hasSecond) BigButton("Options", enabled = true) { showOptions = !showOptions }
                }
            }
            if (showOptions) {
                BronzePanel(Modifier.fillMaxHeight().padding(16.dp)) {
                    Column(Modifier.verticalScroll(rememberScrollState())) {
                        OptionsPanel(this@LauncherActivity)
                        ClassicButton("Close") { showOptions = false }
                    }
                }
            }
        }
    }
}

@Composable
fun BigButton(label: String, enabled: Boolean, onClick: () -> Unit) {
    Button(
        onClick = onClick,
        enabled = enabled,
        modifier = Modifier.fillMaxWidth().height(72.dp),
        colors = ButtonDefaults.buttonColors(containerColor = Classic.bronze, contentColor = Classic.stoneDark),
        shape = CutCornerShape(10.dp),
    ) {
        Text(label.uppercase(), style = Classic.heading.copy(color = Classic.stoneDark, fontSize = 24.sp))
    }
}

@Composable
fun ClassicButton(label: String, enabled: Boolean = true, onClick: () -> Unit) {
    Button(
        onClick = onClick,
        enabled = enabled,
        colors = ButtonDefaults.buttonColors(containerColor = Classic.bronze, contentColor = Classic.stoneDark),
        shape = CutCornerShape(6.dp),
    ) {
        Text(label.uppercase(), style = Classic.body.copy(color = Classic.stoneDark))
    }
}
