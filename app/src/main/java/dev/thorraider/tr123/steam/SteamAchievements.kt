package dev.thorraider.tr123.steam

import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import `in`.dragonbra.javasteam.base.ClientMsgProtobuf
import `in`.dragonbra.javasteam.base.IPacketMsg
import `in`.dragonbra.javasteam.enums.EMsg
import `in`.dragonbra.javasteam.enums.EResult
import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesClientserverUserstats.CMsgClientStoreUserStats2
import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesClientserverUserstats.CMsgClientStoreUserStatsResponse
import `in`.dragonbra.javasteam.steam.handlers.ClientMsgHandler
import `in`.dragonbra.javasteam.steam.handlers.steamuserstats.SteamUserStats
import `in`.dragonbra.javasteam.types.KeyValue
import `in`.dragonbra.javasteam.types.SteamID
import java.io.File
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit

/**
 * Steam achievements for the running collection.
 *
 * The translated game records unlocks in `steam_achievements.txt` (one API name per line) in the data folder. This
 * object reads the achievement schema and the account's unlock state from Steam, and, when sync is enabled, sends
 * local unlocks that Steam does not have yet. Achievements live in bit-field stats: each stat id holds up to 32
 * achievements, one per bit. A store only ever ORs new bits into the value Steam reported, so it can never clear an
 * achievement.
 */
object SteamAchievements {
    const val APP_ID = 2478970
    private const val TAG = "ThorAchievements"
    private const val ACHIEVEMENT_BITS_TYPE = 4

    data class Achievement(
        val apiName: String,
        val statId: Int,
        val bit: Int,
        val name: String,
        val description: String,
        val icon: String,
        val iconGray: String,
        val hidden: Boolean,
        val steamUnlockTime: Int,
    ) {
        val unlockedOnSteam: Boolean get() = steamUnlockTime != 0
        fun iconUrl(unlocked: Boolean): String =
            "https://cdn.akamai.steamstatic.com/steamcommunity/public/images/apps/$APP_ID/${if (unlocked || iconGray.isEmpty()) icon else iconGray}"
    }

    var achievements by mutableStateOf<List<Achievement>>(emptyList())
        private set
    var localUnlocked by mutableStateOf<Set<String>>(emptySet())
        private set
    var status by mutableStateOf("")
        private set
    var loading by mutableStateOf(false)
        private set

    @Volatile var syncEnabled = false
    @Volatile var tabEnabled = false
    @Volatile private var watching = false

    private var crcStats = 0
    private var statValues: Map<Int, Int> = emptyMap()
    private var localStamp = -1L
    @Volatile private var working = false
    private val failed = mutableSetOf<String>()

    /** API names Steam does not have yet but the game unlocked here. */
    val pending: List<Achievement> get() = achievements.filter { !it.unlockedOnSteam && it.apiName in localUnlocked && it.apiName !in failed }

    fun readLocal(dataDir: String) {
        val f = File(dataDir, "steam_achievements.txt")
        val stamp = if (f.isFile) f.lastModified() xor f.length() else 0L
        if (stamp == localStamp) return
        localStamp = stamp
        localUnlocked = if (f.isFile) f.readLines().map { it.trim() }.filter { it.isNotEmpty() }.toSet() else emptySet()
    }

    /**
     * Polls the local unlock file for the life of the process. A new unlock refreshes from Steam (and syncs it when
     * sync is on), whether or not the achievements tab is on screen.
     */
    fun watch(dataDir: String) {
        if (watching) return
        watching = true
        Thread({
            readLocal(dataDir)
            var seen = localUnlocked
            while (true) {
                Thread.sleep(3000)
                readLocal(dataDir)
                if (localUnlocked != seen) {
                    seen = localUnlocked
                    if (syncEnabled || tabEnabled) refresh()
                }
            }
        }, "achievement-watch").apply { isDaemon = true }.start()
    }

    /** Loads schema and unlock state from Steam, then syncs pending unlocks if enabled. Runs on its own thread. */
    fun refresh() {
        if (working) return
        working = true
        loading = true
        Thread({
            try {
                if (!connected()) return@Thread
                fetch()
                if (syncEnabled && pending.isNotEmpty()) push()
            } catch (e: Throwable) {
                Log.w(TAG, "refresh failed", e)
                status = "Steam achievements: ${e.message ?: e.javaClass.simpleName}"
            } finally {
                loading = false
                working = false
            }
        }, "steam-achievements").start()
    }

    private fun connected(): Boolean {
        if (SteamSession.phase == SteamSession.Phase.SIGNED_IN && SteamSession.client != null) return true
        if (!SteamSession.hasToken) {
            status = "Sign in to Steam in Options to see achievement names and sync unlocks."
            return false
        }
        status = "Connecting to Steam..."
        val ready = CompletableFuture<Boolean>()
        android.os.Handler(android.os.Looper.getMainLooper()).post { SteamSession.resume { ready.complete(it) } }
        val ok = runCatching { ready.get(45, TimeUnit.SECONDS) }.getOrDefault(false)
        if (!ok || SteamSession.client == null) {
            status = "Could not reach Steam."
            return false
        }
        status = ""
        return true
    }

    private fun fetch() {
        val client = SteamSession.client ?: error("Not connected to Steam")
        val stats = client.getHandler(SteamUserStats::class.java) ?: error("Steam user stats unavailable")
        val cb = stats.getUserStats(APP_ID, SteamID(SteamSession.steamId)).toFuture().get(30, TimeUnit.SECONDS)
        if (cb.result != EResult.OK) error("Steam returned ${cb.result}")
        crcStats = cb.crcStats
        val unlockTimes = HashMap<Pair<Int, Int>, Int>()
        val values = HashMap<Int, Int>()
        for (block in cb.achievementBlocks) {
            var mask = 0
            block.unlockTime.forEachIndexed { bit, t ->
                if (t != 0) {
                    unlockTimes[block.achievementId to bit] = t
                    if (bit < 32) mask = mask or (1 shl bit)
                }
            }
            values[block.achievementId] = mask
        }
        for (s in cb.stats) values[s.statId] = values[s.statId]?.or(s.statValue) ?: s.statValue
        statValues = values
        achievements = parseSchema(cb.schemaKeyValues, unlockTimes)
        if (achievements.isEmpty()) status = "Steam sent no achievements for this game."
    }

    private fun parseSchema(root: KeyValue?, unlockTimes: Map<Pair<Int, Int>, Int>): List<Achievement> {
        if (root == null) return emptyList()
        val statsNode = root.children.firstOrNull { it.name.equals("stats", true) }
            ?: root.children.firstOrNull()?.children?.firstOrNull { it.name.equals("stats", true) }
            ?: return emptyList()
        val out = mutableListOf<Achievement>()
        for (stat in statsNode.children) {
            val statId = stat.name?.toIntOrNull() ?: continue
            val type = stat["type"].value
            if (type != ACHIEVEMENT_BITS_TYPE.toString() && !type.equals("ACHIEVEMENTS", true)) continue
            for (bitNode in stat["bits"].children) {
                val bit = bitNode.name?.toIntOrNull() ?: continue
                val display = bitNode["display"]
                out += Achievement(
                    apiName = bitNode["name"].value ?: continue,
                    statId = statId,
                    bit = bit,
                    name = localized(display["name"]),
                    description = localized(display["desc"]),
                    icon = display["icon"].value ?: "",
                    iconGray = display["icon_gray"].value ?: "",
                    hidden = display["hidden"].value == "1",
                    steamUnlockTime = unlockTimes[statId to bit] ?: 0,
                )
            }
        }
        return out.sortedWith(compareBy({ it.statId }, { it.bit }))
    }

    private fun localized(node: KeyValue): String = node["english"].value ?: node.value ?: node.children.firstOrNull()?.value ?: ""

    private fun push() {
        val todo = pending
        if (todo.isEmpty()) return
        status = "Sending ${todo.size} achievement${if (todo.size == 1) "" else "s"} to Steam..."
        var response = store(todo)
        if (response.statsOutOfDate) {
            fetch()
            val retry = pending
            if (retry.isEmpty()) return done()
            response = store(retry)
        }
        val result = EResult.from(response.eresult)
        if (result != EResult.OK) {
            status = "Steam did not accept the achievements ($result)."
            Log.w(TAG, "store failed: $result failedValidation=${response.statsFailedValidationList.map { it.statId }}")
            return
        }
        val rejected = response.statsFailedValidationList.map { it.statId }.toSet()
        if (rejected.isNotEmpty()) {
            todo.filter { it.statId in rejected }.forEach { failed += it.apiName }
            Log.w(TAG, "Steam rejected stats $rejected")
        }
        fetch()
        done()
    }

    private fun done() {
        val left = pending.size
        status = if (left == 0) "" else "$left achievement${if (left == 1) "" else "s"} could not be sent to Steam."
    }

    private fun store(todo: List<Achievement>): CMsgClientStoreUserStatsResponse {
        val client = SteamSession.client ?: error("Not connected to Steam")
        val handler = client.getHandler(StoreHandler::class.java) ?: StoreHandler().also { client.addHandler(it) }
        val masks = HashMap<Int, Int>()
        for (a in todo) masks[a.statId] = (masks[a.statId] ?: statValues[a.statId] ?: 0) or (1 shl a.bit)
        val msg = ClientMsgProtobuf<CMsgClientStoreUserStats2.Builder>(CMsgClientStoreUserStats2::class.java, EMsg.ClientStoreUserStats2)
        msg.body.setGameId(APP_ID.toLong())
            .setSettorSteamId(SteamSession.steamId)
            .setSetteeSteamId(SteamSession.steamId)
            .setCrcStats(crcStats)
            .setExplicitReset(false)
        for ((statId, value) in masks) msg.body.addStats(CMsgClientStoreUserStats2.Stats.newBuilder().setStatId(statId).setStatValue(value))
        Log.i(TAG, "storing ${todo.map { it.apiName }} as ${masks.mapValues { Integer.toHexString(it.value) }}")
        val future = CompletableFuture<CMsgClientStoreUserStatsResponse>()
        handler.pending = future
        client.send(msg)
        return future.get(30, TimeUnit.SECONDS)
    }

    private class StoreHandler : ClientMsgHandler() {
        @Volatile var pending: CompletableFuture<CMsgClientStoreUserStatsResponse>? = null

        override fun handleMsg(packetMsg: IPacketMsg) {
            if (packetMsg.msgType != EMsg.ClientStoreUserStatsResponse) return
            val msg = ClientMsgProtobuf<CMsgClientStoreUserStatsResponse.Builder>(CMsgClientStoreUserStatsResponse::class.java, packetMsg)
            pending?.complete(msg.body.build())
            pending = null
        }
    }

}
