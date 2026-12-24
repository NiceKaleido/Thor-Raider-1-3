package dev.thorraider.tr123

import android.os.Bundle
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.WindowInsets
import android.view.WindowInsetsController
import androidx.activity.ComponentActivity
import kotlin.math.roundToInt

class GameActivity : ComponentActivity(), SurfaceHolder.Callback {
    private lateinit var settings: Settings
    private var buttons = 0
    private var lt = 0
    private var rt = 0
    private var lx = 0
    private var ly = 0
    private var rx = 0
    private var ry = 0
    private var hatButtons = 0
    private var surfaceHolder: SurfaceHolder? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        dev.thorraider.tr123.steam.SteamSession.init(this)
        super.onCreate(savedInstanceState)
        settings = Settings(this)
        dev.thorraider.tr123.ui.Pickers.register(this)
        current = this
        dev.thorraider.tr123.steam.SteamAchievements.syncEnabled = settings.achievementSync
        dev.thorraider.tr123.steam.SteamAchievements.tabEnabled = settings.achievementsTab
        dev.thorraider.tr123.steam.SteamAchievements.watch(settings.dataDir)
        if (settings.steamPresence) dev.thorraider.tr123.steam.SteamPresence.start()
        dev.thorraider.tr123.steam.CloudSaves.watch(settings)
        val view = SurfaceView(this)
        surfaceView = view
        view.holder.addCallback(this)
        view.isFocusable = true
        view.isFocusableInTouchMode = true
        val root = android.widget.FrameLayout(this)
        root.addView(view)
        val overlay = androidx.compose.ui.platform.ComposeView(this).apply {
            descendantFocusability = android.view.ViewGroup.FOCUS_AFTER_DESCENDANTS
            setContent { dev.thorraider.tr123.ui.ClassicTheme { dev.thorraider.tr123.ui.GameOverlay(this@GameActivity) } }
        }
        root.addView(overlay)
        overlayView = overlay
        overlay.visibility = android.view.View.INVISIBLE
        setContentView(root)
        view.requestFocus()
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        AppState.inGame = true
        onBackPressedDispatcher.addCallback(this, object : androidx.activity.OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (AppState.inGame) toggleOptions()
            }
        })
        AppState.openCompanion(this)

    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        surfaceHolder = holder
        NativeBridge.setSurface(holder.surface)
        if (!started) {
            started = true
            val fps = settings.frameRate.fps
            applyFrameRate(fps)
            AppState.launchKey = AppState.restartKey(settings)
            NativeBridge.startGame(settings.installDir, settings.dataDir, settings.cacheDir, settings.driverMode.id, settings.commandLine(), fps)
        }
    }

    fun applyFrameRate(fps: Int) {
        val surface = surfaceHolder?.surface ?: return
        if (android.os.Build.VERSION.SDK_INT >= 30 && surface.isValid) {
            runCatching { surface.setFrameRate(if (fps > 0) fps.toFloat() else 120f, android.view.Surface.FRAME_RATE_COMPATIBILITY_DEFAULT) }
        }
    }

    // The lower screen belongs to the visible game: close it when the app goes to the background (home button,
    // app switcher) and bring it back when the game returns. Until now it stayed up after minimising.
    override fun onStart() {
        super.onStart()
        AppState.openCompanion(this)
        AppState.watchDisplays(this)
    }

    override fun onStop() {
        AppState.unwatchDisplays(this)
        // Our own file browser covering the app is no reason to blank the lower screen.
        if (!dev.thorraider.tr123.ui.Pickers.open) AppState.closeCompanion(this)
        super.onStop()
    }

    override fun onDestroy() {
        AppState.closeCompanion(this)
        if (current === this) current = null
        super.onDestroy()
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {}

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        NativeBridge.setSurface(null)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (started) NativeBridge.focus(hasFocus)
    }

    private fun padBit(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_DPAD_UP -> 0x0001
        KeyEvent.KEYCODE_DPAD_DOWN -> 0x0002
        KeyEvent.KEYCODE_DPAD_LEFT -> 0x0004
        KeyEvent.KEYCODE_DPAD_RIGHT -> 0x0008
        KeyEvent.KEYCODE_BUTTON_START -> 0x0010
        KeyEvent.KEYCODE_BUTTON_SELECT -> 0x0020
        KeyEvent.KEYCODE_BUTTON_THUMBL -> 0x0040
        KeyEvent.KEYCODE_BUTTON_THUMBR -> 0x0080
        KeyEvent.KEYCODE_BUTTON_L1 -> 0x0100
        KeyEvent.KEYCODE_BUTTON_R1 -> 0x0200
        KeyEvent.KEYCODE_BUTTON_A -> if (AppState.inputLayout == InputLayout.NINTENDO) 0x2000 else 0x1000
        KeyEvent.KEYCODE_BUTTON_B -> if (AppState.inputLayout == InputLayout.NINTENDO) 0x1000 else 0x2000
        KeyEvent.KEYCODE_BUTTON_X -> if (AppState.inputLayout == InputLayout.NINTENDO) 0x8000 else 0x4000
        KeyEvent.KEYCODE_BUTTON_Y -> if (AppState.inputLayout == InputLayout.NINTENDO) 0x4000 else 0x8000
        else -> 0
    }

    private fun keyboardVk(keyCode: Int): Pair<Int, Int>? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_DPAD_CENTER -> 0x0d to 0x1c
        KeyEvent.KEYCODE_DPAD_UP -> 0x26 to 0x148
        KeyEvent.KEYCODE_DPAD_DOWN -> 0x28 to 0x150
        KeyEvent.KEYCODE_DPAD_LEFT -> 0x25 to 0x14b
        KeyEvent.KEYCODE_DPAD_RIGHT -> 0x27 to 0x14d
        KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BACK -> 0x1b to 0x01
        KeyEvent.KEYCODE_SPACE -> 0x20 to 0x39
        KeyEvent.KEYCODE_TAB -> 0x09 to 0x0f
        KeyEvent.KEYCODE_SHIFT_LEFT -> 0x10 to 0x2a
        KeyEvent.KEYCODE_CTRL_LEFT -> 0x11 to 0x1d
        KeyEvent.KEYCODE_ALT_LEFT -> 0x12 to 0x38
        in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z -> ('A'.code + keyCode - KeyEvent.KEYCODE_A) to 0
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> ('0'.code + keyCode - KeyEvent.KEYCODE_0) to 0
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12 -> (0x70 + keyCode - KeyEvent.KEYCODE_F1) to (0x3b + keyCode - KeyEvent.KEYCODE_F1)
        else -> null
    }

    fun claimFocus() {
        if (isFinishing) return
        val am = getSystemService(ACTIVITY_SERVICE) as android.app.ActivityManager
        runCatching { am.moveTaskToFront(taskId, 0) }
    }

    private var surfaceView: SurfaceView? = null
    private var overlayView: android.view.View? = null

    fun overlayFocus(visible: Boolean) {
        val surface = surfaceView ?: return
        val overlay = overlayView ?: return
        if (visible) {
            overlay.visibility = android.view.View.VISIBLE
            surface.isFocusable = false
            surface.isFocusableInTouchMode = false
            overlay.requestFocusFromTouch()
        } else {
            overlay.visibility = android.view.View.INVISIBLE
            surface.isFocusable = true
            surface.isFocusableInTouchMode = true
            surface.requestFocus()
        }
        overlay.invalidate()
    }

    private fun toggleOptions() {
        AppState.optionsOpen = !AppState.optionsOpen
        android.util.Log.i("ThorRaider", "options ${if (AppState.optionsOpen) "open" else "closed"} overlay=${dev.thorraider.tr123.ui.overlayVisible(this)} lower=${AppState.lowerScreen}")
        overlayFocus(dev.thorraider.tr123.ui.overlayVisible(this))
        if (AppState.optionsOpen) {
            buttons = 0
            hatButtons = 0
            lt = 0
            rt = 0
            lx = 0
            ly = 0
            rx = 0
            ry = 0
            sendPad()
        }
    }

    private var lastLogged = -1

    private fun sendPad() {
        val all = buttons or hatButtons
        if (all != lastLogged) {
            android.util.Log.i("ThorInput", "t=${android.os.SystemClock.uptimeMillis()} buttons=0x${Integer.toHexString(all)} keys=0x${Integer.toHexString(buttons)} hat=0x${Integer.toHexString(hatButtons)} lt=$lt rt=$rt")
            lastLogged = all
        }
        NativeBridge.pad(all, lt, rt, lx, ly, rx, ry)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean = handleKey(event)

    fun handleKey(event: KeyEvent): Boolean {
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.action != KeyEvent.ACTION_DOWN && event.action != KeyEvent.ACTION_UP) return super.dispatchKeyEvent(event)
        val deviceSources = event.device?.sources ?: 0
        val fromPad = event.isFromSource(InputDevice.SOURCE_GAMEPAD) || event.isFromSource(InputDevice.SOURCE_JOYSTICK) ||
            (deviceSources and (InputDevice.SOURCE_GAMEPAD or InputDevice.SOURCE_JOYSTICK)) != 0
        if (event.keyCode == KeyEvent.KEYCODE_BACK || event.keyCode == KeyEvent.KEYCODE_BUTTON_MODE) {
            if (down && event.repeatCount == 0) toggleOptions()
            return true
        }
        if (dev.thorraider.tr123.ui.overlayVisible(this)) {
            android.util.Log.i("ThorRaider", "overlay key ${KeyEvent.keyCodeToString(event.keyCode)} action=${event.action} focus=${currentFocus?.javaClass?.simpleName}")
            when (event.keyCode) {
                KeyEvent.KEYCODE_BUTTON_B -> {
                    if (down && event.repeatCount == 0) toggleOptions()
                    return true
                }
                KeyEvent.KEYCODE_BUTTON_A -> return super.dispatchKeyEvent(
                    KeyEvent(
                        event.downTime, event.eventTime, event.action, KeyEvent.KEYCODE_DPAD_CENTER, event.repeatCount,
                        event.metaState, event.deviceId, event.scanCode, event.flags, InputDevice.SOURCE_DPAD,
                    ),
                )
                KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT,
                KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_TAB -> return super.dispatchKeyEvent(event)
                else -> return true
            }
        }
        val bit = padBit(event.keyCode)
        if (bit != 0 && (fromPad || KeyEvent.isGamepadButton(event.keyCode))) {
            if (event.repeatCount > 0) return true
            buttons = if (down) buttons or bit else buttons and bit.inv()
            sendPad()
            return true
        }
        if (event.keyCode == KeyEvent.KEYCODE_BUTTON_L2) { lt = if (down) 255 else 0; sendPad(); return true }
        if (event.keyCode == KeyEvent.KEYCODE_BUTTON_R2) { rt = if (down) 255 else 0; sendPad(); return true }
        keyboardVk(event.keyCode)?.let { (vk, scan) ->
            if (event.repeatCount == 0) NativeBridge.key(vk, scan, down)
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (dev.thorraider.tr123.ui.overlayVisible(this)) return super.onGenericMotionEvent(event)
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK) || event.action != MotionEvent.ACTION_MOVE) return super.onGenericMotionEvent(event)
        fun axis(a: Int) = event.getAxisValue(a)
        fun s16(v: Float) = (v.coerceIn(-1f, 1f) * 32767f).roundToInt()
        lx = s16(axis(MotionEvent.AXIS_X))
        ly = -s16(axis(MotionEvent.AXIS_Y))
        rx = s16(axis(MotionEvent.AXIS_Z))
        ry = -s16(axis(MotionEvent.AXIS_RZ))
        val l = maxOf(axis(MotionEvent.AXIS_LTRIGGER), axis(MotionEvent.AXIS_BRAKE))
        val r = maxOf(axis(MotionEvent.AXIS_RTRIGGER), axis(MotionEvent.AXIS_GAS))
        lt = (l.coerceIn(0f, 1f) * 255f).roundToInt()
        rt = (r.coerceIn(0f, 1f) * 255f).roundToInt()
        val hx = axis(MotionEvent.AXIS_HAT_X)
        val hy = axis(MotionEvent.AXIS_HAT_Y)
        hatButtons = (if (hy < -0.5f) 0x1 else 0) or (if (hy > 0.5f) 0x2 else 0) or (if (hx < -0.5f) 0x4 else 0) or (if (hx > 0.5f) 0x8 else 0)
        sendPad()
        return true
    }

    companion object {
        private var started = false
        var current: GameActivity? = null
    }
}
