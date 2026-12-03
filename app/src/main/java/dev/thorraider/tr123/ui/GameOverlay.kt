package dev.thorraider.tr123.ui

import android.app.Activity
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.NativeBridge
import kotlinx.coroutines.delay

fun overlayVisible(activity: Activity): Boolean =
    AppState.optionsOpen && !(AppState.lowerScreen && AppState.secondDisplay(activity) != null)

@Composable
fun GameOverlay(activity: Activity) {
    val visible = overlayVisible(activity)
    LaunchedEffect(visible) {
        if (AppState.inGame) NativeBridge.setPaused(visible)
        (activity as? dev.thorraider.tr123.GameActivity)?.overlayFocus(visible)
    }
    DisposableEffect(Unit) { onDispose { NativeBridge.setPaused(false) } }
    if (!visible) return
    val first = remember { FocusRequester() }
    val view = androidx.compose.ui.platform.LocalView.current
    LaunchedEffect(Unit) {
        repeat(10) {
            delay(50)
            view.requestFocusFromTouch()
            if (runCatching { first.requestFocus() }.isSuccess && view.hasFocus()) return@LaunchedEffect
        }
    }
    Box(Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.6f)), contentAlignment = Alignment.Center) {
        BronzePanel(Modifier.widthIn(max = 720.dp).fillMaxHeight().padding(vertical = 16.dp)) {
            Box(Modifier.verticalScroll(rememberScrollState())) { OptionsPanel(activity, first) }
        }
    }
}
