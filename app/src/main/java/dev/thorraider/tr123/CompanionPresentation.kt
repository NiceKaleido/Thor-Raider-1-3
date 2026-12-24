package dev.thorraider.tr123

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.lifecycle.setViewTreeViewModelStoreOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.thorraider.tr123.ui.BronzePanel
import dev.thorraider.tr123.ui.Classic
import dev.thorraider.tr123.ui.ClassicTheme
import dev.thorraider.tr123.ui.GameBackdrop
import dev.thorraider.tr123.ui.GameText
import dev.thorraider.tr123.ui.HudStrip
import dev.thorraider.tr123.ui.OptionsPanel
import dev.thorraider.tr123.ui.ThemeState
import kotlinx.coroutines.delay

class CompanionPresentation(val host: ComponentActivity, display: android.view.Display) : android.app.Presentation(host, display) {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        dev.thorraider.tr123.ui.Feedback.init(host)
        val view = androidx.compose.ui.platform.ComposeView(context).apply {
            setViewTreeLifecycleOwner(host)
            setViewTreeSavedStateRegistryOwner(host)
            setViewTreeViewModelStoreOwner(host)
            setContent {
                androidx.compose.runtime.CompositionLocalProvider(androidx.activity.compose.LocalActivityResultRegistryOwner provides host) {
                    ClassicTheme { CompanionScreen(host, this@CompanionPresentation) }
                }
            }
        }
        setContentView(view)
        window?.decorView?.let {
            it.setViewTreeLifecycleOwner(host)
            it.setViewTreeSavedStateRegistryOwner(host)
            it.setViewTreeViewModelStoreOwner(host)
        }
        window?.setLayout(android.view.ViewGroup.LayoutParams.MATCH_PARENT, android.view.ViewGroup.LayoutParams.MATCH_PARENT)
        window?.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(android.graphics.Color.BLACK))
        updateFocusable()
    }

    fun updateFocusable() {
        val flag = android.view.WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
        if (AppState.inGame) window?.addFlags(flag) else window?.clearFlags(flag)
    }

    override fun dispatchKeyEvent(event: android.view.KeyEvent): Boolean {
        val game = GameActivity.current
        if (game != null && AppState.inGame && game.handleKey(event)) return true
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: android.view.MotionEvent): Boolean {
        val game = GameActivity.current
        if (game != null && AppState.inGame && event.isFromSource(android.view.InputDevice.SOURCE_JOYSTICK)) return game.onGenericMotionEvent(event)
        return super.dispatchGenericMotionEvent(event)
    }

    @Deprecated("Dialog back handling")
    override fun onBackPressed() {
        if (AppState.inGame) AppState.optionsOpen = !AppState.optionsOpen
    }
}

@Composable
fun CompanionScreen(host: android.app.Activity, presentation: CompanionPresentation) {
    val tabs = listOf("Inventory", "Map", "Saves", "Stats", "Photo").filter { it !in AppState.hiddenTabs } +
        (if (AppState.achievementsTab) listOf("Trophies") else emptyList()) + "Options"
    var tab by remember { mutableStateOf("Inventory") }
    LaunchedEffect(tabs) { if (tab !in tabs) tab = tabs.first() }
    LaunchedEffect(AppState.optionsOpen) {
        tab = if (AppState.optionsOpen) "Options" else if (tab == "Options") "Inventory" else tab
    }
    // Photo mode entered in the game (L3+R3): show the Photo tab, and go back to the previous tab afterwards.
    val currentTabs by rememberUpdatedState(tabs)
    LaunchedEffect(Unit) {
        var was = false
        var before: String? = null
        while (true) {
            val now = AppState.inGame && runCatching { NativeBridge.photoActive() }.getOrDefault(false)
            if (now && !was && "Photo" in currentTabs && tab != "Photo") {
                before = tab
                tab = "Photo"
            } else if (!now && was) {
                before?.let { if (tab == "Photo" && it in currentTabs) tab = it }
                before = null
            }
            was = now
            delay(200)
        }
    }
    LaunchedEffect(Unit) { dev.thorraider.tr123.ui.InventoryState.poll() }
    LaunchedEffect(Unit) { dev.thorraider.tr123.ui.MapState.poll() }
    LaunchedEffect(Unit) { dev.thorraider.tr123.ui.MapState.renderLoop() }
    // Without the lower screen the game's photo menu shows on the upper screen again.
    DisposableEffect(Unit) { onDispose { if (AppState.inGame) NativeBridge.setPhotoMenuHidden(false) } }
    LaunchedEffect(AppState.inGame) { presentation.updateFocusable() }
    LaunchedEffect(Unit) {
        while (true) {
            ThemeState.runningGame = if (AppState.inGame) NativeBridge.currentGame() else 0
            if (AppState.inGame) {
                NativeBridge.setGameHudHidden(AppState.gameHudHidden)
                // The game's photo menu moves to the Photo tab; with the tab switched off it stays on the upper screen.
                NativeBridge.setPhotoMenuHidden("Photo" !in AppState.hiddenTabs)
            }
            delay(500)
        }
    }
    Box(Modifier.fillMaxSize()) {
        GameBackdrop()
        Column(Modifier.fillMaxSize().padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            HudStrip()
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
                tabs.forEach { t ->
                    Column(
                        Modifier.clickable { if (tab != t) dev.thorraider.tr123.ui.Feedback.tick(); tab = t; AppState.optionsOpen = t == "Options" }.padding(horizontal = if (tabs.size > 5) 3.dp else 6.dp, vertical = 4.dp).alpha(if (t == tab) 1f else 0.45f),
                        horizontalAlignment = Alignment.CenterHorizontally,
                    ) {
                        GameText(t, height = if (tabs.size > 5) 13.dp else 16.dp, fallback = Classic.heading.copy(fontSize = if (tabs.size > 5) 13.sp else 15.sp))
                        Box(Modifier.padding(top = 3.dp).width(30.dp).height(2.dp).background(if (t == tab) Classic.torch else Color.Transparent))
                    }
                }
            }
            BronzePanel(Modifier.fillMaxWidth().weight(1f)) {
                if (tab == "Map") dev.thorraider.tr123.ui.MapPanel(Modifier.fillMaxSize()) else Box(Modifier.verticalScroll(rememberScrollState())) {
                    when (tab) {
                        "Options" -> OptionsPanel(host)
                        "Inventory" -> dev.thorraider.tr123.ui.InventoryPanel()
                        "Stats" -> dev.thorraider.tr123.ui.StatsPanel()
                        "Saves" -> dev.thorraider.tr123.ui.SavesPanel()
                        "Photo" -> dev.thorraider.tr123.ui.PhotoPanel()
                        "Trophies" -> dev.thorraider.tr123.ui.AchievementsPanel()
                        else -> GameText("Coming soon", height = 16.dp, fallback = Classic.body)
                    }
                }
            }
        }
    }
}
