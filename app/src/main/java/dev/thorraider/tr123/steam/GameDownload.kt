package dev.thorraider.tr123.steam

import android.content.Context
import android.os.PowerManager
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import `in`.dragonbra.javasteam.depotdownloader.DepotDownloader
import `in`.dragonbra.javasteam.depotdownloader.IDownloadListener
import `in`.dragonbra.javasteam.depotdownloader.data.AppItem
import `in`.dragonbra.javasteam.depotdownloader.data.DownloadItem
import java.io.File

object GameDownload {
    const val APP_ID = 2478970
    const val DEPOT_ID = 2478971
    const val MANIFEST_ID = 8119698525739072643L
    const val SIZE_BYTES = 6_200_000_000L

    var running by mutableStateOf(false)
        private set
    var progress by mutableFloatStateOf(0f)
        private set
    var status by mutableStateOf("")
        private set
    var finished by mutableStateOf(false)
        private set

    fun freeSpace(target: String): Long {
        var f: File? = File(target)
        while (f != null && !f.exists()) f = f.parentFile
        return f?.usableSpace ?: 0L
    }

    fun start(context: Context, target: String, onDone: (Boolean) -> Unit) {
        if (running) return
        running = true
        // Game files are written while they download; the game font is read again once they are complete.
        dev.thorraider.tr123.ui.GameFonts.reset()
        finished = false
        progress = 0f
        status = "Signing in..."
        val app = context.applicationContext
        SteamSession.resume { ok ->
            if (!ok) {
                status = SteamSession.message.ifEmpty { "Sign in to Steam first" }
                running = false
                onDone(false)
                return@resume
            }
            Thread({ run(app, target, onDone) }, "steam-download").start()
        }
    }

    private fun run(context: Context, target: String, onDone: (Boolean) -> Unit) {
        val power = context.getSystemService(Context.POWER_SERVICE) as PowerManager
        val lock = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "thorraider:download").apply { acquire(6 * 60 * 60 * 1000L) }
        var ok = false
        try {
            File(target).mkdirs()
            val client = SteamSession.client ?: error("Not connected to Steam")
            status = "Preparing download..."
            DepotDownloader(client, SteamSession.licenses, false, false, 6, 3, 3, true).use { dl ->
                val listener = object : IDownloadListener {
                    override fun onStatusUpdate(message: String) {
                        status = message
                    }

                    override fun onChunkCompleted(depotId: Int, depotPercentComplete: Float, compressedBytes: Long, uncompressedBytes: Long) {
                        progress = (if (depotPercentComplete > 1f) depotPercentComplete / 100f else depotPercentComplete).coerceIn(0f, 1f)
                        status = "Downloading %.1f%%".format(progress * 100f)
                    }

                    override fun onFileCompleted(depotId: Int, fileName: String, depotPercentComplete: Float) {
                        progress = (if (depotPercentComplete > 1f) depotPercentComplete / 100f else depotPercentComplete).coerceIn(0f, 1f)
                    }

                    override fun onDownloadFailed(item: DownloadItem, error: Throwable) {
                        Log.w("ThorSteam", "download failed", error)
                        status = "Download failed: ${error.message ?: error.javaClass.simpleName}"
                    }

                    override fun onDownloadCompleted(item: DownloadItem) {
                        ok = true
                    }
                }
                dl.addListener(listener)
                dl.add(
                    AppItem(
                        appId = APP_ID,
                        installDirectory = target,
                        os = "windows",
                        osArch = "64",
                        language = "english",
                        depot = listOf(DEPOT_ID),
                        manifest = listOf(MANIFEST_ID),
                        verify = true,
                    ),
                )
                dl.finishAdding()
                dl.awaitCompletion()
                dl.removeListener(listener)
            }
            if (ok) {
                progress = 1f
                status = "Download complete"
                finished = true
            }
        } catch (e: Throwable) {
            Log.w("ThorSteam", "download error", e)
            status = "Download failed: ${e.message ?: e.javaClass.simpleName}"
            ok = false
        } finally {
            if (lock.isHeld) lock.release()
            running = false
            dev.thorraider.tr123.ui.GameFonts.reset()
            onDone(ok)
        }
    }
}
