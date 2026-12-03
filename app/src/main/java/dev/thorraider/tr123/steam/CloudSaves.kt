package dev.thorraider.tr123.steam

import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import dev.thorraider.tr123.SaveFiles
import dev.thorraider.tr123.Settings
import `in`.dragonbra.javasteam.enums.EResult
import `in`.dragonbra.javasteam.steam.handlers.steamcloud.AppFileInfo
import `in`.dragonbra.javasteam.steam.handlers.steamcloud.SteamCloud
import java.io.ByteArrayInputStream
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.TimeUnit
import java.util.zip.ZipInputStream

/**
 * Steam Cloud for `savegame.dat`: download (import) and upload.
 *
 * Uploads replace the cloud file under the exact name Steam already uses for it. Before any upload the current cloud
 * file is downloaded and kept in `cloud-backups/` next to the save. Automatic uploads only go through when the cloud
 * file is still the one this device last synced (same SHA-1); if it changed elsewhere they stop and report a conflict,
 * and the user decides from the Save file section.
 */
object CloudSaves {
    private const val TAG = "ThorCloud"
    private const val MACHINE_NAME = "Thor Raider (AYN Thor)"
    private const val BUILD_ID = 25209630L
    private const val ALL_PLATFORMS = -1
    private const val KEEP_BACKUPS = 5

    class CloudSave(val data: ByteArray, val modified: Date?, val name: String = "", val sha: String = "")

    class RemoteFile(val name: String, val sha: String, val modified: Date?)

    var autoStatus by mutableStateOf("")
        private set
    var conflict by mutableStateOf(false)
        private set

    private fun cloud(): SteamCloud {
        val client = SteamSession.client ?: error("Not connected to Steam")
        return client.getHandler(SteamCloud::class.java) ?: error("Steam Cloud unavailable")
    }

    /** The cloud `savegame.dat` for this account, or null if the cloud has none. */
    fun remote(): RemoteFile? {
        val list = cloud().getAppFileListChange(GameDownload.APP_ID).get(30, TimeUnit.SECONDS)
        val mine = SteamSession.steamId.toString()
        val file = list.files
            .filter { it.filename.endsWith("savegame.dat", ignoreCase = true) }
            .sortedWith(compareByDescending<AppFileInfo> { it.filename.contains(mine) }.thenByDescending { it.timestamp })
            .firstOrNull() ?: return null
        val name = (list.pathPrefixes.getOrNull(file.pathPrefixIndex) ?: "") + file.filename
        return RemoteFile(name, hex(file.shaFile), file.timestamp)
    }

    fun fetch(): CloudSave {
        val r = remote() ?: error("No savegame.dat in your Steam Cloud")
        val info = cloud().clientFileDownload(GameDownload.APP_ID, r.name).get(30, TimeUnit.SECONDS)
        if (info.urlHost.isNullOrEmpty()) error("Steam Cloud did not return the file")
        val conn = URL((if (info.useHttps) "https://" else "http://") + info.urlHost + info.urlPath).openConnection() as HttpURLConnection
        info.requestHeaders.forEach { conn.setRequestProperty(it.name, it.value) }
        conn.connectTimeout = 15000
        conn.readTimeout = 60000
        val raw = conn.inputStream.use { it.readBytes() }
        conn.disconnect()
        val data = if (info.rawFileSize > 0 && raw.size != info.rawFileSize) {
            ZipInputStream(ByteArrayInputStream(raw)).use { z -> z.nextEntry ?: error("Bad cloud archive"); z.readBytes() }
        } else raw
        return CloudSave(data, r.modified, r.name, sha1(data))
    }

    /** Call after the local file was replaced with the cloud one, so later uploads know the cloud matched it. */
    fun markSynced(settings: Settings, data: ByteArray) {
        settings.cloudSyncedSha = sha1(data)
        conflict = false
    }

    /**
     * Uploads the local save. With [force] false (automatic uploads) it refuses when the cloud changed since the last
     * sync or this device never synced. Returns a message for the user.
     */
    fun upload(settings: Settings, force: Boolean): String {
        val file = SaveFiles.file(settings)
        if (!file.isFile) return "No save file to upload"
        val data = file.readBytes()
        SaveFiles.validate(data)?.let { return it }
        val sha = sha1(data)
        val remote = remote()
        if (remote != null && remote.sha.equals(sha, true)) {
            settings.cloudSyncedSha = sha
            conflict = false
            return "Steam Cloud already has these saves"
        }
        val synced = settings.cloudSyncedSha
        if (!force && remote != null && (synced == null || !remote.sha.equals(synced, true))) {
            conflict = true
            return "Your Steam Cloud saves changed on another device. Open Options → Save file to choose which to keep."
        }
        // The game's cloud path is only known from an existing cloud file; without one we would have to guess it.
        if (remote == null) return "Your Steam Cloud has no save for this game yet. Save once on a PC with Steam Cloud on, then upload from here."
        backupRemote(settings)
        val name = remote.name
        val steamCloud = cloud()
        val batch = steamCloud.beginAppUploadBatch(
            appId = GameDownload.APP_ID,
            machineName = MACHINE_NAME,
            filesToUpload = listOf(name),
            filesToDelete = emptyList(),
            clientId = 0L,
            appBuildId = BUILD_ID,
        ).get(30, TimeUnit.SECONDS)
        var result = EResult.Fail
        try {
            val shaBytes = MessageDigest.getInstance("SHA-1").digest(data)
            val info = steamCloud.beginFileUpload(
                appId = GameDownload.APP_ID,
                fileSize = data.size,
                rawFileSize = data.size,
                fileSha = shaBytes,
                timestamp = Date(file.lastModified()),
                filename = name,
                platformsToSync = ALL_PLATFORMS,
                cellId = 0,
                canEncrypt = false,
                isSharedFile = false,
                deprecatedRealm = null,
                uploadBatchId = batch.batchID,
            ).get(30, TimeUnit.SECONDS)
            var ok = true
            for (block in info.blockRequests) {
                val body = block.explicitBodyData?.takeIf { it.isNotEmpty() }
                    ?: data.copyOfRange(block.blockOffset.toInt(), (block.blockOffset + block.blockLength).toInt())
                val conn = URL((if (block.useHttps) "https://" else "http://") + block.urlHost + block.urlPath).openConnection() as HttpURLConnection
                conn.requestMethod = if (block.httpMethod == 3) "POST" else "PUT"
                conn.doOutput = true
                conn.connectTimeout = 15000
                conn.readTimeout = 60000
                block.requestHeaders.forEach { conn.setRequestProperty(it.name, it.value) }
                conn.setFixedLengthStreamingMode(body.size)
                conn.outputStream.use { it.write(body) }
                val code = conn.responseCode
                conn.disconnect()
                if (code !in 200..299) {
                    Log.w(TAG, "block upload failed: HTTP $code")
                    ok = false
                    break
                }
            }
            val committed = steamCloud.commitFileUpload(ok, GameDownload.APP_ID, shaBytes, name).get(30, TimeUnit.SECONDS)
            if (!ok || !committed) return "Steam Cloud did not accept the upload"
            result = EResult.OK
        } finally {
            runCatching { steamCloud.completeAppUploadBatch(GameDownload.APP_ID, batch.batchID, result).get(30, TimeUnit.SECONDS) }
        }
        settings.cloudSyncedSha = sha
        conflict = false
        Log.i(TAG, "uploaded $name (${data.size} bytes)")
        return "Uploaded ${SaveFiles.usedSlots(data)} saves to Steam Cloud"
    }

    private fun backupRemote(settings: Settings) {
        val current = fetch()
        val dir = File(SaveFiles.file(settings).parentFile, "cloud-backups").apply { mkdirs() }
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date())
        File(dir, "savegame.dat.cloud-$stamp").writeBytes(current.data)
        dir.listFiles()?.sortedByDescending { it.name }?.drop(KEEP_BACKUPS)?.forEach { it.delete() }
    }

    @Volatile private var watching = false

    /**
     * While the game runs, uploads `savegame.dat` a little after the game last wrote it, when automatic upload is on.
     */
    fun watch(settings: Settings) {
        if (watching) return
        watching = true
        Thread({
            val file = SaveFiles.file(settings)
            var seen = if (file.isFile) file.lastModified() else 0L
            while (true) {
                Thread.sleep(5000)
                val now = if (file.isFile) file.lastModified() else 0L
                if (now == seen || !settings.cloudAutoUpload) continue
                if (System.currentTimeMillis() - now < 15000) continue
                seen = now
                if (conflict) continue
                autoStatus = "Uploading saves to Steam Cloud..."
                autoStatus = runCatching {
                    if (!SteamPresence.ensureConnected()) "Could not reach Steam; saves were not uploaded" else upload(settings, force = false)
                }.getOrElse { "Cloud upload failed: ${it.message ?: it.javaClass.simpleName}" }
                Log.i(TAG, autoStatus)
            }
        }, "cloud-save-watch").apply { isDaemon = true }.start()
    }

    fun sha1(data: ByteArray): String = hex(MessageDigest.getInstance("SHA-1").digest(data))

    private fun hex(b: ByteArray?): String = b?.joinToString("") { "%02x".format(it) } ?: ""
}
