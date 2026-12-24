package dev.thorraider.tr123

import android.app.Activity
import android.app.ActivityOptions
import android.content.Context
import android.content.Intent
import android.hardware.display.DisplayManager
import android.view.Display
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.File

object AppState {
    var progress by mutableFloatStateOf(0f)
    var status by mutableStateOf("")
    var busy by mutableStateOf(false)
    var inGame by mutableStateOf(false)
    var prepared by mutableStateOf(false)
    private var layoutState = mutableStateOf(InputLayout.NINTENDO)
    var optionsOpen by mutableStateOf(false)

    fun exitGame(activity: Activity) {
        runCatching { dev.thorraider.tr123.steam.SteamPresence.stop() }
        activity.finishAffinity()
        android.os.Process.killProcess(android.os.Process.myPid())
    }
    var inputLayout: InputLayout
        get() = layoutState.value
        set(v) {
            layoutState.value = v
            runCatching { NativeBridge.setControllerType(v.steamType) }
        }
    var lowerScreen by mutableStateOf(true)
    var hideGameHud by mutableStateOf(true)
    var achievementsTab by mutableStateOf(false)
    var hiddenTabs by mutableStateOf<Set<String>>(emptySet())

    val gameHudHidden: Boolean get() = lowerScreen && hideGameHud

    fun applyFrameRate(fps: Int) {
        NativeBridge.setFps(fps)
        GameActivity.current?.applyFrameRate(fps)
    }

    fun prepare(context: Context, then: (() -> Unit)? = null) {
        if (busy) return
        val settings = Settings(context)
        busy = true
        progress = 0f
        status = "Translating game code for this device…"
        val app = context.applicationContext
        Thread {
            val start = System.currentTimeMillis()
            val err = NativeBridge.pretranslate(settings.installDir, settings.cacheDir) { module, p ->
                progress = p
                status = "Translating $module…"
            }
            val secs = (System.currentTimeMillis() - start) / 1000.0
            busy = false
            prepared = err == null
            status = err ?: if (secs > 3) "Ready — translation took %.0f s".format(secs) else "Ready"
            android.util.Log.i("ThorRaider", "prepare finished in ${secs}s error=$err")
            if (err == null && then != null) android.os.Handler(app.mainLooper).post(then)
        }.start()
    }

    fun play(activity: Activity) {
        prepare(activity) {
            inGame = true
            val options = ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY)
            val intent = Intent(activity, GameActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            activity.startActivity(intent, options.toBundle())
        }
    }

    fun clearCache(context: Context) {
        File(Settings(context).cacheDir).deleteRecursively()
        prepared = false
        status = "Translation cache cleared"
    }

    fun init(context: Context) {
        val s = Settings(context)
        dev.thorraider.tr123.ui.GameFonts.installDir = s.installDir
        dev.thorraider.tr123.ui.ThemeState.choice = s.theme
        dev.thorraider.tr123.ui.ThemeState.preferredGame = if (s.startGame in 1..3) s.startGame else 1
        inputLayout = s.inputLayout
        lowerScreen = s.lowerScreen
        hideGameHud = s.hideGameHud
        achievementsTab = s.achievementsTab
        hiddenTabs = s.hiddenTabs
        dev.thorraider.tr123.steam.SteamAchievements.tabEnabled = s.achievementsTab
        dev.thorraider.tr123.steam.SteamAchievements.syncEnabled = s.achievementSync
    }

    /** The Thor's built-in lower screen, only while it is switched on (as in A Thor In Time). */
    fun secondDisplay(context: Context): Display? {
        val dm = context.getSystemService(Context.DISPLAY_SERVICE) as DisplayManager
        return dm.displays.firstOrNull { d ->
            d.displayId != Display.DEFAULT_DISPLAY && d.state == Display.STATE_ON && builtIn(d) &&
                (d.flags and Display.FLAG_PRIVATE) == 0
        }
    }

    // Display.getType() is hidden: TYPE_INTERNAL = 1 (2 is HDMI, then wifi, overlay, virtual).
    private fun builtIn(d: Display): Boolean =
        runCatching { Display::class.java.getMethod("getType").invoke(d) as Int == 1 }.getOrDefault(true)

    /** True while the lower screen is there and on; follows the display listener (watchDisplays). */
    var secondScreen by mutableStateOf(false)
        private set
    private var displayListener: DisplayManager.DisplayListener? = null
    private var watching: Activity? = null

    /**
     * Follows the lower screen being switched off, on, or disconnected while [activity] is in front: without
     * it the lower screen closes and the game's own HUD and photo menu return to the upper screen.
     */
    fun watchDisplays(activity: Activity) {
        unwatchDisplays()
        watching = activity
        val l = object : DisplayManager.DisplayListener {
            override fun onDisplayAdded(displayId: Int) = displaysChanged()
            override fun onDisplayRemoved(displayId: Int) = displaysChanged()
            override fun onDisplayChanged(displayId: Int) = displaysChanged()
        }
        (activity.getSystemService(Context.DISPLAY_SERVICE) as DisplayManager)
            .registerDisplayListener(l, android.os.Handler(android.os.Looper.getMainLooper()))
        displayListener = l
        displaysChanged()
    }

    /** Stops following displays; with [activity] only if that activity is the one watching. */
    fun unwatchDisplays(activity: Activity? = null) {
        if (activity != null && watching !== activity) return
        val l = displayListener ?: return
        (watching?.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager)?.unregisterDisplayListener(l)
        displayListener = null
        watching = null
    }

    private fun displaysChanged() {
        val activity = watching ?: return
        val second = secondDisplay(activity)
        secondScreen = second != null
        val c = companion
        if (c != null && c.display?.displayId != second?.displayId) {
            closeCompanion()
            if (inGame) {
                NativeBridge.setGameHudHidden(false)
                NativeBridge.setPhotoMenuHidden(false)
            }
        }
        if (companion == null && second != null && (activity is GameActivity || !inGame)) openCompanion(activity)
    }

    var launchKey by mutableStateOf<String?>(null)

    fun restartKey(skipIntro: Boolean, startGame: Int, driver: DriverMode, installDir: String) = "$skipIntro|$startGame|${driver.id}|$installDir"

    fun restartKey(s: Settings) = restartKey(s.skipIntro, s.startGame, s.driverMode, s.installDir)

    fun restartGame(activity: Activity) {
        val intent = Intent(activity, RestartActivity::class.java)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            .putExtra(RestartActivity.EXTRA_PID, android.os.Process.myPid())
        val options = ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY)
        activity.startActivity(intent, options.toBundle())
        closeCompanion()
        activity.finishAffinity()
        android.os.Process.killProcess(android.os.Process.myPid())
    }

    fun focusTopScreen(activity: Activity) {
        val target = if (inGame) GameActivity::class.java else LauncherActivity::class.java
        val intent = Intent(activity, target).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_REORDER_TO_FRONT).putExtra("noauto", true)
        val options = ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY)
        runCatching { activity.startActivity(intent, options.toBundle()) }
    }

    fun setLowerScreen(activity: Activity, enabled: Boolean) {
        Settings(activity).lowerScreen = enabled
        lowerScreen = enabled
        if (enabled) {
            openCompanion(activity)
        } else {
            closeCompanion()
            if (inGame) {
                NativeBridge.setGameHudHidden(false)
                NativeBridge.setPhotoMenuHidden(false)
            }
            focusTopScreen(activity)
        }
    }

    var companion: CompanionPresentation? = null
        private set

    fun openCompanion(activity: Activity) {
        val host = activity as? androidx.activity.ComponentActivity ?: return
        if (!Settings(activity).lowerScreen) return
        val second = secondDisplay(activity) ?: return
        if (companion?.host === host && companion?.isShowing == true) return
        closeCompanion()
        companion = CompanionPresentation(host, second).also { p ->
            runCatching { p.show() }.onFailure { companion = null }
        }
    }

    fun closeCompanion(host: Activity? = null) {
        val c = companion ?: return
        if (host != null && c.host !== host) return
        runCatching { c.dismiss() }
        companion = null
    }
}
