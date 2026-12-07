package dev.thorraider.tr123.ui

import android.net.Uri
import android.provider.DocumentsContract
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.GoldEdition
import java.io.File

/** Install / remove state; lives outside the panel so it survives tab switches while files are copied. */
object GoldState {
    var busy by mutableStateOf(false)
    var progress by mutableStateOf(0f)
    var status by mutableStateOf("")
    var message by mutableStateOf("")
    var source by mutableStateOf("")
}

/** Options, System: install the Gold Edition mod from its zip or folder, or remove it again. */
@Composable
fun GoldSection(installDir: String) {
    val inGame = AppState.inGame
    val installed = remember(installDir, GoldState.busy) { GoldEdition.installed(installDir) }
    val pickZip = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) pathOf(uri, tree = false)?.let { GoldState.source = it } ?: run { GoldState.message = UNREADABLE }
    }
    val pickFolder = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) pathOf(uri, tree = true)?.let { GoldState.source = it } ?: run { GoldState.message = UNREADABLE }
    }

    SectionTitle("Gold Edition")
    if (installed) {
        InfoText("Installed. The original files it replaced are kept in the game folder and come back with Remove.")
    } else {
        InfoText("Remastered textures, models, sounds and videos (Nexus mod 945, about 15 GB). Choose the downloaded zip (either package) or the unpacked folder; it is copied into the game folder. The original files are kept, so it can be removed again.")
        FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            GameButton("Choose zip…", textHeight = 15.dp, enabled = !GoldState.busy) { GoldState.message = ""; pickZip.launch(arrayOf("application/zip", "application/x-zip-compressed", "application/octet-stream")) }
            GameButton("Choose folder…", textHeight = 15.dp, enabled = !GoldState.busy) { GoldState.message = ""; pickFolder.launch(null) }
        }
        OutlinedTextField(
            value = GoldState.source,
            onValueChange = { GoldState.source = it },
            modifier = Modifier.fillMaxWidth(),
            singleLine = true,
            textStyle = Classic.body,
            label = { Text("Gold Edition zip or folder", style = Classic.small) },
            enabled = !GoldState.busy,
        )
    }
    if (GoldState.busy) {
        LinearProgressIndicator(progress = { GoldState.progress }, modifier = Modifier.fillMaxWidth(), color = Classic.torch)
        if (GoldState.status.isNotEmpty()) InfoText(GoldState.status)
    }
    if (GoldState.message.isNotEmpty()) GameParagraph(GoldState.message, height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
    if (inGame) InfoText("Exit the game to install or remove it.")
    FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (!installed) {
            GameButton("Install", textHeight = 15.dp, enabled = !GoldState.busy && !inGame && GoldState.source.isNotBlank()) {
                Feedback.choose()
                run(installDir, "Installing") { GoldEdition.install(File(GoldState.source.trim()), installDir, it) }
            }
        } else {
            GameButton("Remove Gold Edition", textHeight = 15.dp, enabled = !GoldState.busy && !inGame) {
                Feedback.choose()
                run(installDir, "Removing") { _ -> GoldEdition.remove(installDir) }
            }
        }
    }
}

private const val UNREADABLE = "That location can't be read directly. Choose the file through the SD card or internal storage entry in the file browser."

/**
 * File path behind a picked document: the install reads zips with random access, so it needs the real file
 * (the app has all-files access). Works for documents from the storage volumes ("primary:Download/x.zip",
 * "6EEF-3CFC:x.zip") and for raw paths; other providers return null.
 */
private fun pathOf(uri: Uri, tree: Boolean): String? {
    val id = runCatching { if (tree) DocumentsContract.getTreeDocumentId(uri) else DocumentsContract.getDocumentId(uri) }.getOrNull() ?: return null
    if (id.startsWith("raw:")) return id.removePrefix("raw:")
    val volume = id.substringBefore(':', "")
    if (volume.isEmpty()) return null
    val rel = id.substringAfter(':')
    val base = if (volume == "primary") "/storage/emulated/0" else "/storage/$volume"
    return File(base, rel).path.takeIf { File(it).exists() }
}

private fun run(installDir: String, what: String, work: ((GoldEdition.Progress) -> Unit) -> String?) {
    GoldState.busy = true
    GoldState.message = ""
    GoldState.progress = 0f
    GoldState.status = "$what…"
    Thread {
        val err = work { p ->
            val f = if (p.total > 0) (p.done.toFloat() / p.total).coerceIn(0f, 1f) else 0f
            android.os.Handler(android.os.Looper.getMainLooper()).post {
                GoldState.progress = f
                GoldState.status = "$what… %d%%".format((f * 100).toInt()) + if (p.file.isNotEmpty()) "  ${p.file}" else ""
            }
        }
        android.os.Handler(android.os.Looper.getMainLooper()).post {
            GoldState.busy = false
            GoldState.status = ""
            // New game binaries: the next start translates them (once; the cache keeps both versions).
            AppState.prepared = false
            GoldState.message = err ?: if (what == "Installing") "Gold Edition installed. The first start translates its game files once." else "Gold Edition removed; the original files are back."
        }
    }.apply { name = "gold-edition" }.start()
}
