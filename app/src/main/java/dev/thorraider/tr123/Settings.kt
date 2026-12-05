package dev.thorraider.tr123

import android.content.Context
import java.io.File

enum class DriverMode(val id: Int, val label: String, val available: Boolean) {
    SYSTEM(0, "System (Qualcomm GLES)", true),
    ZINK_SYSTEM(1, "Zink on system Vulkan", false),
    ZINK_CUSTOM(2, "Zink on custom driver (Turnip)", false),
}

enum class InputLayout(val id: Int, val label: String, val steamType: Int) {
    XBOX(0, "Xbox", 3),
    PLAYSTATION(1, "PlayStation", 13),
    NINTENDO(2, "Nintendo", 10),
}

enum class FrameRate(val fps: Int, val label: String) {
    FPS_60(60, "60"),
    FPS_120(120, "120"),
    UNLIMITED(0, "Unlimited"),
}

class Settings(context: Context) {
    private val prefs = context.getSharedPreferences("thor", Context.MODE_PRIVATE)
    private val appContext = context.applicationContext

    var installDir: String
        get() = prefs.getString("installDir", null) ?: File(appContext.getExternalFilesDir(null), "game").absolutePath
        set(v) = prefs.edit().putString("installDir", v).apply()

    var driverMode: DriverMode
        get() = DriverMode.entries.firstOrNull { it.id == prefs.getInt("driverMode", 0) } ?: DriverMode.SYSTEM
        set(v) = prefs.edit().putInt("driverMode", v.id).apply()

    var skipIntro: Boolean
        get() = prefs.getBoolean("skipIntro", true)
        set(v) = prefs.edit().putBoolean("skipIntro", v).apply()

    var skipLauncher: Boolean
        get() = prefs.getBoolean("skipLauncher", false)
        set(v) = prefs.edit().putBoolean("skipLauncher", v).apply()

    var startGame: Int
        get() = prefs.getInt("startGame", 0)
        set(v) = prefs.edit().putInt("startGame", v).apply()

    var frameRate: FrameRate
        get() = FrameRate.entries.firstOrNull { it.fps == prefs.getInt("fps", 60) } ?: FrameRate.FPS_60
        set(v) = prefs.edit().putInt("fps", v.fps).apply()

    var inputLayout: InputLayout
        get() = InputLayout.entries.firstOrNull { it.id == prefs.getInt("inputLayout", InputLayout.NINTENDO.id) } ?: InputLayout.NINTENDO
        set(v) = prefs.edit().putInt("inputLayout", v.id).apply()

    var lowerScreen: Boolean
        get() = prefs.getBoolean("lowerScreen", true)
        set(v) = prefs.edit().putBoolean("lowerScreen", v).apply()

    var feedbackVibration: Boolean
        get() = prefs.getBoolean("feedbackVibration", true)
        set(v) = prefs.edit().putBoolean("feedbackVibration", v).apply()

    var hideGameHud: Boolean
        get() = prefs.getBoolean("hideGameHud", true)
        set(v) = prefs.edit().putBoolean("hideGameHud", v).apply()

    // Lower-screen tabs the player switched off (Options always stays).
    var hiddenTabs: Set<String>
        get() = prefs.getStringSet("hiddenTabs", emptySet())?.toSet() ?: emptySet()
        set(v) = prefs.edit().putStringSet("hiddenTabs", v).apply()

    var achievementsTab: Boolean
        get() = prefs.getBoolean("achievementsTab", false)
        set(v) = prefs.edit().putBoolean("achievementsTab", v).apply()

    var achievementSync: Boolean
        get() = prefs.getBoolean("achievementSync", false)
        set(v) = prefs.edit().putBoolean("achievementSync", v).apply()

    var updateCheck: Boolean
        get() = prefs.getBoolean("updateCheck", true)
        set(v) = prefs.edit().putBoolean("updateCheck", v).apply()

    var steamPresence: Boolean
        get() = prefs.getBoolean("steamPresence", true)
        set(v) = prefs.edit().putBoolean("steamPresence", v).apply()

    var cloudAutoUpload: Boolean
        get() = prefs.getBoolean("cloudAutoUpload", false)
        set(v) = prefs.edit().putBoolean("cloudAutoUpload", v).apply()

    /** SHA-1 of the save file this device last downloaded from or uploaded to Steam Cloud. */
    var cloudSyncedSha: String?
        get() = prefs.getString("cloudSyncedSha", null)
        set(v) = prefs.edit().putString("cloudSyncedSha", v).apply()

    var theme: Int
        get() = prefs.getInt("theme", 0)
        set(v) = prefs.edit().putInt("theme", v).apply()

    val dataDir: String get() = File(appContext.getExternalFilesDir(null), "data").absolutePath
    val cacheDir: String get() = File(appContext.filesDir, "xlate-cache").absolutePath

    fun commandLine(): String = buildList {
        if (skipIntro) add("-nolegal")
        if (startGame in 1..3) add("-$startGame")
        if (frameRate == FrameRate.UNLIMITED) add("-novsync")
    }.joinToString(" ")

    fun installLooksValid(): Boolean {
        val d = File(installDir)
        return File(d, "tomb123.exe").isFile && File(d, "1/tomb1.dll").isFile &&
            File(d, "2/tomb2.dll").isFile && File(d, "3/tomb3.dll").isFile
    }
}
