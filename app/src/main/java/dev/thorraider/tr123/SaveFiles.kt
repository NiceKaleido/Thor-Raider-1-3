package dev.thorraider.tr123

import android.content.Context
import android.net.Uri
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

object SaveFiles {
    const val HEADER = 0x2004
    const val SLOT = 0x6800
    const val GAME_ID = "76561197960287930"
    private const val KEEP_BACKUPS = 5

    fun file(settings: Settings): File = File(settings.dataDir, "AppData/Roaming/TRX/$GAME_ID/savegame.dat")

    fun usedSlots(data: ByteArray): Int {
        var n = 0
        var off = HEADER
        while (off + SLOT <= data.size) {
            if ((0 until 64).any { data[off + it].toInt() != 0 }) n++
            off += SLOT
        }
        return n
    }

    fun validate(data: ByteArray): String? = when {
        data.size < HEADER + SLOT -> "Not a Tomb Raider I-III Remastered save file (too small)"
        (data.size - HEADER) % SLOT != 0 -> "Not a Tomb Raider I-III Remastered save file (unexpected size)"
        else -> null
    }

    fun describe(f: File): String {
        if (!f.isFile) return "No save file yet"
        val slots = usedSlots(f.readBytes())
        return "$slots saves, changed ${SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.getDefault()).format(Date(f.lastModified()))}"
    }

    fun write(settings: Settings, data: ByteArray): String {
        validate(data)?.let { return it }
        val f = file(settings)
        f.parentFile?.mkdirs()
        if (f.isFile) {
            val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date())
            f.copyTo(File(f.parentFile, "savegame.dat.bak-$stamp"), overwrite = true)
            f.parentFile?.listFiles { x -> x.name.startsWith("savegame.dat.bak-") }
                ?.sortedByDescending { it.name }?.drop(KEEP_BACKUPS)?.forEach { it.delete() }
        }
        val tmp = File(f.parentFile, "savegame.dat.tmp")
        tmp.writeBytes(data)
        if (!tmp.renameTo(f)) {
            f.writeBytes(data)
            tmp.delete()
        }
        return "Imported ${usedSlots(data)} saves (old file backed up)"
    }

    fun import(context: Context, settings: Settings, uri: Uri): String {
        val data = context.contentResolver.openInputStream(uri)?.use { it.readBytes() } ?: return "Could not read the file"
        return write(settings, data)
    }

    fun export(context: Context, settings: Settings, uri: Uri): String {
        val f = file(settings)
        if (!f.isFile) return "No save file to export"
        context.contentResolver.openOutputStream(uri, "w")?.use { it.write(f.readBytes()) } ?: return "Could not write the file"
        return "Exported ${usedSlots(f.readBytes())} saves"
    }
}
