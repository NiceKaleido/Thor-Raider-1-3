package dev.thorraider.tr123.steam

import `in`.dragonbra.javasteam.steam.handlers.steamcloud.SteamCloud
import java.io.ByteArrayInputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.Date
import java.util.zip.ZipInputStream

object CloudSaves {
    class CloudSave(val data: ByteArray, val modified: Date?)

    fun fetch(): CloudSave {
        val client = SteamSession.client ?: error("Not connected to Steam")
        val cloud = client.getHandler(SteamCloud::class.java) ?: error("Steam Cloud unavailable")
        val list = cloud.getAppFileListChange(GameDownload.APP_ID).get()
        val prefixes = list.pathPrefixes
        val mine = SteamSession.steamId.toString()
        val file = list.files
            .filter { it.filename.endsWith("savegame.dat", ignoreCase = true) }
            .sortedWith(compareByDescending<`in`.dragonbra.javasteam.steam.handlers.steamcloud.AppFileInfo> { it.filename.contains(mine) }.thenByDescending { it.timestamp })
            .firstOrNull() ?: error("No savegame.dat in your Steam Cloud")
        val name = (prefixes.getOrNull(file.pathPrefixIndex) ?: "") + file.filename
        val info = cloud.clientFileDownload(GameDownload.APP_ID, name).get()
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
        return CloudSave(data, file.timestamp)
    }
}
