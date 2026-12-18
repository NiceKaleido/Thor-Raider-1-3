package dev.thorraider.tr123.ui

import android.app.Activity
import android.graphics.Bitmap
import androidx.activity.ComponentActivity
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import com.google.zxing.BarcodeFormat
import com.google.zxing.EncodeHintType
import com.google.zxing.qrcode.QRCodeWriter
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.SaveFiles
import dev.thorraider.tr123.Settings
import dev.thorraider.tr123.steam.CloudSaves
import dev.thorraider.tr123.steam.GameDownload
import dev.thorraider.tr123.steam.SteamSession
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File

private fun qrBitmap(text: String): Bitmap {
    val m = QRCodeWriter().encode(text, BarcodeFormat.QR_CODE, 0, 0, mapOf(EncodeHintType.MARGIN to 2))
    val bmp = Bitmap.createBitmap(m.width, m.height, Bitmap.Config.ARGB_8888)
    for (y in 0 until m.height) for (x in 0 until m.width) bmp.setPixel(x, y, if (m.get(x, y)) 0xFF000000.toInt() else 0xFFFFFFFF.toInt())
    return bmp
}

@Composable
fun SteamSection(activity: Activity, settings: Settings, installDir: String, onInstallDir: (String) -> Unit) {
    val owner = activity as? ComponentActivity
    if (owner != null) {
        CompositionLocalProvider(LocalActivityResultRegistryOwner provides owner) { SteamContent(activity, settings, installDir, onInstallDir) }
    } else {
        SteamContent(activity, settings, installDir, onInstallDir)
    }
}

@Composable
private fun SteamContent(activity: Activity, settings: Settings, installDir: String, onInstallDir: (String) -> Unit) {
    LaunchedEffect(Unit) { SteamSession.init(activity) }
    val inGame = AppState.inGame

    SectionTitle("Steam")
    when (SteamSession.phase) {
        SteamSession.Phase.SIGNED_IN -> {
            GameParagraph("Signed in as ${SteamSession.accountName}", height = 13.dp, fallback = Classic.body)
            GameButton("Sign out", textHeight = 15.dp, enabled = !GameDownload.running) { SteamSession.signOut() }
        }
        SteamSession.Phase.QR -> {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                val url = SteamSession.qrUrl
                if (url != null) {
                    val bmp = remember(url) { qrBitmap(url).asImageBitmap() }
                    Image(bmp, contentDescription = null, filterQuality = FilterQuality.None, modifier = Modifier.size(180.dp))
                }
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    GameParagraph("Open the Steam app on your phone, tap the shield (Steam Guard) and scan this code.", height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
                    GameButton("Cancel", textHeight = 15.dp) { SteamSession.cancel() }
                }
            }
        }
        SteamSession.Phase.NEED_CODE -> {
            var code by remember { mutableStateOf("") }
            GameParagraph(SteamSession.codePrompt, height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
            OutlinedTextField(code, { code = it }, singleLine = true, textStyle = Classic.body, modifier = Modifier.fillMaxWidth(), label = { Text("Code", style = Classic.small) })
            FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                GameButton("Submit", textHeight = 15.dp, enabled = code.isNotBlank()) { SteamSession.submitCode(code) }
                GameButton("Cancel", textHeight = 15.dp) { SteamSession.cancel() }
            }
        }
        SteamSession.Phase.CONNECTING, SteamSession.Phase.WAITING -> {
            LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = Classic.torch)
            GameButton("Cancel", textHeight = 15.dp) { SteamSession.cancel() }
        }
        SteamSession.Phase.SIGNED_OUT -> {
            var showPassword by remember { mutableStateOf(false) }
            if (SteamSession.hasToken) {
                InfoText("Saved sign-in: ${SteamSession.accountName}")
                FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    GameButton("Connect", textHeight = 15.dp) { SteamSession.resume() }
                    GameButton("Sign out", textHeight = 15.dp) { SteamSession.signOut() }
                }
            } else {
                InfoText("Sign in to download the game and use your Steam Cloud saves. Thor Raider only talks to Steam; your password is never stored.")
                FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    GameButton("Sign in with QR code", textHeight = 15.dp) { SteamSession.loginQr() }
                    GameButton("Use password", textHeight = 15.dp) { showPassword = !showPassword }
                }
                if (showPassword) {
                    var user by remember { mutableStateOf("") }
                    var pass by remember { mutableStateOf("") }
                    OutlinedTextField(user, { user = it }, singleLine = true, textStyle = Classic.body, modifier = Modifier.fillMaxWidth(), label = { Text("Account name", style = Classic.small) })
                    OutlinedTextField(
                        pass, { pass = it }, singleLine = true, textStyle = Classic.body, modifier = Modifier.fillMaxWidth(),
                        visualTransformation = PasswordVisualTransformation(),
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                        label = { Text("Password", style = Classic.small) },
                    )
                    GameButton("Sign in", textHeight = 15.dp, enabled = user.isNotBlank() && pass.isNotEmpty()) {
                        SteamSession.loginCredentials(user, pass)
                        pass = ""
                    }
                }
            }
        }
    }
    if (SteamSession.message.isNotEmpty()) InfoText(SteamSession.message)
    var presence by remember { mutableStateOf(settings.steamPresence) }
    SwitchRow("Show as playing on Steam (counts playtime)", presence) {
        presence = it
        settings.steamPresence = it
        if (!it) dev.thorraider.tr123.steam.SteamPresence.stop() else if (AppState.inGame) dev.thorraider.tr123.steam.SteamPresence.start()
    }

    SectionTitle("Download the game")
    val free = remember(installDir, GameDownload.running) { GameDownload.freeSpace(installDir) }
    InfoText("Downloads Tomb Raider I-III Remastered (build 25209630, about 6.2 GB) from your Steam library into the game folder set under Game files. Interrupted downloads resume and existing files are verified.")
    GameParagraph("Free space there: %.1f GB".format(free / 1e9), height = 11.dp, fallback = Classic.small.copy(color = if (free < GameDownload.SIZE_BYTES) Classic.torch else Classic.muted))
    if (GameDownload.running || GameDownload.status.isNotEmpty()) {
        if (GameDownload.running) LinearProgressIndicator(progress = { GameDownload.progress }, modifier = Modifier.fillMaxWidth(), color = Classic.torch)
        InfoText(GameDownload.status)
    }
    // Verifying would put the original files back over the mod while its backup still lists them.
    val gold = remember(installDir, GoldState.busy) { dev.thorraider.tr123.GoldEdition.installed(installDir) }
    if (gold) InfoText("Gold Edition is installed. Remove it first (Options, System) to verify or repair the game files.")
    GameButton(
        if (settings.installLooksValid()) "Verify / repair game files" else "Download from Steam",
        textHeight = 15.dp,
        enabled = !gold && !GameDownload.running && !inGame && (SteamSession.phase == SteamSession.Phase.SIGNED_IN || SteamSession.hasToken),
    ) {
        Feedback.choose()
        GameDownload.start(activity, installDir) { ok ->
            if (ok) activity.runOnUiThread {
                onInstallDir(installDir)
                AppState.prepared = false
            }
        }
    }

    SaveSection(activity, settings)
}

/** Save file messages; app-wide so file browser results land even after the lower screen was rebuilt. */
private object SaveFileState {
    var message by mutableStateOf("")
    var refresh by mutableIntStateOf(0)
}

@Composable
private fun SaveSection(activity: Activity, settings: Settings) {
    val inGame = AppState.inGame
    var message by SaveFileState::message
    var refresh by SaveFileState::refresh
    var cloud by remember { mutableStateOf<CloudSaves.CloudSave?>(null) }
    var busy by remember { mutableStateOf(false) }
    var confirmUpload by remember { mutableStateOf(false) }
    val file = SaveFiles.file(settings)
    val summary = remember(refresh) { SaveFiles.describe(file) }

    // Results arrive after the lower screen may have been rebuilt: they only touch SaveFileState.
    val app = activity.applicationContext
    val importDone: (android.net.Uri?) -> Unit = { uri ->
        if (uri != null) {
            SaveFileState.message = runCatching { SaveFiles.import(app, settings, uri) }.getOrElse { "Import failed: ${it.message}" }
            SaveFileState.refresh++
        }
    }
    val exportDone: (android.net.Uri?) -> Unit = { uri ->
        if (uri != null) SaveFileState.message = runCatching { SaveFiles.export(app, settings, uri) }.getOrElse { "Export failed: ${it.message}" }
    }

    SectionTitle("Save file")
    InfoText("This device: $summary")
    if (inGame) InfoText("Close the game to import saves; the running game would overwrite them.")
    FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        GameButton("Import file", textHeight = 15.dp, enabled = !inGame) { Pickers.openDocument(arrayOf("*/*"), importDone)?.let { message = it } }
        GameButton("Export file", textHeight = 15.dp, enabled = file.isFile) { Pickers.createDocument("savegame.dat", exportDone)?.let { message = it } }
        GameButton("To Steam Cloud", textHeight = 15.dp, enabled = file.isFile && !busy && (SteamSession.phase == SteamSession.Phase.SIGNED_IN || SteamSession.hasToken)) {
            confirmUpload = true
            cloud = null
        }
        GameButton("From Steam Cloud", textHeight = 15.dp, enabled = !inGame && !busy && (SteamSession.phase == SteamSession.Phase.SIGNED_IN || SteamSession.hasToken)) {
            busy = true
            message = "Fetching your cloud save..."
            SteamSession.resume { ok ->
                if (!ok) {
                    busy = false
                    message = SteamSession.message.ifEmpty { "Sign in to Steam first" }
                    return@resume
                }
                Thread {
                    val r = runCatching { CloudSaves.fetch() }
                    activity.runOnUiThread {
                        busy = false
                        r.onSuccess {
                            val bad = SaveFiles.validate(it.data)
                            if (bad != null) message = bad else {
                                cloud = it
                                message = ""
                            }
                        }.onFailure { message = it.message ?: "Cloud download failed" }
                    }
                }.start()
            }
        }
    }
    cloud?.let { c ->
        Column(
            Modifier.fillMaxWidth().background(Color.Black.copy(alpha = 0.35f), RoundedCornerShape(6.dp)).padding(10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            GameParagraph("Steam Cloud: ${SaveFiles.usedSlots(c.data)} saves" + (c.modified?.let { ", changed ${java.text.SimpleDateFormat("yyyy-MM-dd HH:mm", java.util.Locale.getDefault()).format(it)}" } ?: ""), height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
            GameParagraph("This device: $summary", height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
            InfoText("Replace the saves on this device with the cloud ones? The current file is backed up.")
            FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                GameButton("Use cloud saves", textHeight = 15.dp) {
                    message = SaveFiles.write(settings, c.data)
                    CloudSaves.markSynced(settings, c.data)
                    cloud = null
                    refresh++
                }
                GameButton("Keep mine", textHeight = 15.dp) { cloud = null }
            }
        }
    }
    if (confirmUpload) {
        Column(
            Modifier.fillMaxWidth().background(Color.Black.copy(alpha = 0.35f), RoundedCornerShape(6.dp)).padding(10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            GameParagraph("This device: $summary", height = 11.dp, fallback = Classic.small.copy(color = Classic.parchment))
            InfoText("Replace your Steam Cloud saves with the ones on this device? The current cloud file is backed up on this device first.")
            FlowRow(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                GameButton("Upload", textHeight = 15.dp, enabled = !busy) {
                    busy = true
                    message = "Uploading to Steam Cloud..."
                    Thread {
                        val r = runCatching {
                            if (!dev.thorraider.tr123.steam.SteamPresence.ensureConnected()) "Sign in to Steam first" else CloudSaves.upload(settings, force = true)
                        }
                        activity.runOnUiThread {
                            busy = false
                            confirmUpload = false
                            message = r.getOrElse { "Upload failed: ${it.message ?: it.javaClass.simpleName}" }
                        }
                    }.start()
                }
                GameButton("Cancel", textHeight = 15.dp) { confirmUpload = false }
            }
        }
    }
    var autoUpload by remember { mutableStateOf(settings.cloudAutoUpload) }
    SwitchRow("Upload saves to Steam Cloud while playing", autoUpload) {
        autoUpload = it
        settings.cloudAutoUpload = it
    }
    InfoText("Uploads a few seconds after the game saves. If the cloud saves changed on another device, nothing is overwritten and you choose here.")
    if (CloudSaves.conflict) GameParagraph("Steam Cloud has newer saves from another device. Use \"From Steam Cloud\" to take them, or \"To Steam Cloud\" to replace them with these.", height = 11.dp, fallback = Classic.small.copy(color = Classic.torch))
    if (CloudSaves.autoStatus.isNotEmpty()) InfoText(CloudSaves.autoStatus)
    if (message.isNotEmpty()) InfoText(message)
}
