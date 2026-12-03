package dev.thorraider.tr123.steam

import android.util.Log
import `in`.dragonbra.javasteam.enums.EOSType
import `in`.dragonbra.javasteam.steam.handlers.steamapps.GamePlayedInfo
import `in`.dragonbra.javasteam.steam.handlers.steamapps.SteamApps
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit

/**
 * Tells Steam that Tomb Raider I-III Remastered is running, the same way the desktop client does. Friends see the
 * game as being played and Steam counts the playtime. The status is re-sent whenever the connection comes back and
 * ends when the game exits (or the process ends and Steam drops the connection).
 */
object SteamPresence {
    private const val TAG = "ThorPresence"
    private const val GAME_BUILD_ID = 25209630

    @Volatile private var playing = false
    @Volatile private var announcedClient: Any? = null
    @Volatile private var started = false

    fun start() {
        playing = true
        if (started) return
        started = true
        Thread({
            while (true) {
                if (playing) runCatching { announce() }.onFailure { Log.w(TAG, "announce failed", it) }
                Thread.sleep(60_000)
            }
        }, "steam-presence").apply { isDaemon = true }.start()
    }

    fun stop() {
        playing = false
        val client = SteamSession.client ?: return
        runCatching { client.getHandler(SteamApps::class.java)?.notifyGamesPlayed(emptyList(), EOSType.AndroidUnknown) }
        announcedClient = null
    }

    private fun announce() {
        if (!ensureConnected()) return
        val client = SteamSession.client ?: return
        if (announcedClient === client) return
        val apps = client.getHandler(SteamApps::class.java) ?: return
        apps.notifyGamesPlayed(listOf(GamePlayedInfo(
            gameId = GameDownload.APP_ID.toLong(),
            processId = android.os.Process.myPid(),
            ownerId = (SteamSession.steamId and 0xFFFFFFFFL).toInt(),
            gameBuildId = GAME_BUILD_ID,
        )), EOSType.AndroidUnknown)
        announcedClient = client
        Log.i(TAG, "playing ${GameDownload.APP_ID}")
    }

    /** Connects with the saved sign-in if needed. Blocks; call off the main thread. */
    fun ensureConnected(): Boolean {
        if (SteamSession.phase == SteamSession.Phase.SIGNED_IN && SteamSession.client != null) return true
        if (!SteamSession.hasToken) return false
        val ready = CompletableFuture<Boolean>()
        android.os.Handler(android.os.Looper.getMainLooper()).post { SteamSession.resume { ready.complete(it) } }
        return runCatching { ready.get(45, TimeUnit.SECONDS) }.getOrDefault(false) && SteamSession.client != null
    }
}
