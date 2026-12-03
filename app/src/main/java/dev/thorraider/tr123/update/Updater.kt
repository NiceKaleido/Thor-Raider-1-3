package dev.thorraider.tr123.update

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.provider.Settings as AndroidSettings
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

/**
 * Updates the app from the project's GitHub releases. Every `v*` tag gets a
 * release with the signed APK attached (see .github/workflows/build.yml).
 * The APK is only installed when it is signed with the same key as the
 * installed app; Android would refuse it otherwise, and the only way round
 * that (uninstalling) would delete the app data, saves included.
 */
object Updater {
    private const val REPO = "NiceKaleido/Thor-Raider-1-3"
    private const val LATEST = "https://api.github.com/repos/$REPO/releases/latest"
    const val ACTION_INSTALL_RESULT = "dev.thorraider.tr123.UPDATE_INSTALL_RESULT"

    class Release(val version: String, val notes: String, val apkUrl: String, val apkName: String, val apkSize: Long, val page: String)

    enum class Phase { IDLE, CHECKING, UP_TO_DATE, AVAILABLE, DOWNLOADING, KEY_MISMATCH, INSTALLING, FAILED }

    var phase by mutableStateOf(Phase.IDLE)
        private set
    var release by mutableStateOf<Release?>(null)
        private set
    var progress by mutableFloatStateOf(0f)
        private set
    var message by mutableStateOf("")
        private set

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    fun installedVersion(context: Context): String =
        runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull() ?: "0"

    /** Quiet background check, once per app start (one small API request). */
    fun checkIfDue(context: Context) {
        val prefs = context.getSharedPreferences("thor", Context.MODE_PRIVATE)
        if (!prefs.getBoolean("updateCheck", true) || phase != Phase.IDLE) return
        check(context, quiet = true)
    }

    fun check(context: Context, quiet: Boolean = false) {
        if (phase == Phase.CHECKING || phase == Phase.DOWNLOADING || phase == Phase.INSTALLING) return
        val app = context.applicationContext
        phase = Phase.CHECKING
        scope.launch {
            runCatching { fetchLatest() }
                .onSuccess { r ->
                    release = r
                    phase = if (r != null && newer(r.version, installedVersion(app))) Phase.AVAILABLE else Phase.UP_TO_DATE
                    message = ""
                }
                .onFailure {
                    phase = if (quiet) Phase.IDLE else Phase.FAILED
                    message = "Could not reach GitHub: ${it.message ?: it.javaClass.simpleName}"
                }
        }
    }

    private fun fetchLatest(): Release? {
        val conn = URL(LATEST).openConnection() as HttpURLConnection
        conn.setRequestProperty("Accept", "application/vnd.github+json")
        conn.setRequestProperty("User-Agent", "ThorRaider-updater")
        conn.connectTimeout = 15000
        conn.readTimeout = 30000
        try {
            if (conn.responseCode == 404) return null
            if (conn.responseCode != 200) error("HTTP ${conn.responseCode}")
            val json = JSONObject(conn.inputStream.bufferedReader().readText())
            val assets = json.getJSONArray("assets")
            for (i in 0 until assets.length()) {
                val a = assets.getJSONObject(i)
                val name = a.getString("name")
                if (name.endsWith(".apk", ignoreCase = true)) {
                    return Release(
                        version = json.getString("tag_name").removePrefix("v"),
                        notes = json.optString("body"),
                        apkUrl = a.getString("browser_download_url"),
                        apkName = name,
                        apkSize = a.optLong("size", -1),
                        page = json.optString("html_url"),
                    )
                }
            }
            return null
        } finally {
            conn.disconnect()
        }
    }

    /** Numeric comparison of dotted versions; "0.1.10" is newer than "0.1.9". */
    fun newer(candidate: String, current: String): Boolean {
        fun parts(v: String) = v.split('.', '-', '+').map { p -> p.takeWhile { it.isDigit() }.toIntOrNull() ?: 0 }
        val a = parts(candidate)
        val b = parts(current)
        for (i in 0 until maxOf(a.size, b.size)) {
            val x = a.getOrElse(i) { 0 }
            val y = b.getOrElse(i) { 0 }
            if (x != y) return x > y
        }
        return false
    }

    fun downloadAndInstall(context: Context) {
        val r = release ?: return
        if (phase == Phase.DOWNLOADING || phase == Phase.INSTALLING) return
        val app = context.applicationContext
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && !app.packageManager.canRequestPackageInstalls()) {
            message = "Allow Thor Raider to install apps, then tap the button again."
            context.startActivity(
                Intent(AndroidSettings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:${app.packageName}"))
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
            )
            return
        }
        phase = Phase.DOWNLOADING
        progress = 0f
        message = ""
        scope.launch {
            try {
                val apk = download(app, r)
                if (!sameSigner(app, apk)) {
                    phase = Phase.KEY_MISMATCH
                    message = "Version ${r.version} is signed with a different key than the installed app, so Android cannot " +
                        "install it as an update. Installing it means uninstalling first, which deletes the app data: export your " +
                        "saves first. The download page is ${r.page}"
                    return@launch
                }
                phase = Phase.INSTALLING
                install(app, apk)
            } catch (e: Exception) {
                phase = Phase.FAILED
                message = "Update failed: ${e.message ?: e.javaClass.simpleName}"
            }
        }
    }

    private fun download(context: Context, r: Release): File {
        val dir = File(context.cacheDir, "update").apply { mkdirs() }
        dir.listFiles()?.filter { it.name != r.apkName }?.forEach { it.delete() }
        val out = File(dir, r.apkName)
        if (r.apkSize > 0 && out.length() == r.apkSize) {
            progress = 1f
            return out
        }
        val part = File(dir, r.apkName + ".part")
        var url = URL(r.apkUrl)
        var conn: HttpURLConnection
        // GitHub answers with a redirect to its asset host.
        var hops = 0
        while (true) {
            conn = url.openConnection() as HttpURLConnection
            conn.instanceFollowRedirects = false
            conn.setRequestProperty("User-Agent", "ThorRaider-updater")
            conn.connectTimeout = 15000
            conn.readTimeout = 60000
            val code = conn.responseCode
            if (code in 300..399 && hops++ < 5) {
                url = URL(url, conn.getHeaderField("Location"))
                conn.disconnect()
                continue
            }
            if (code != 200) error("HTTP $code")
            break
        }
        val total = conn.contentLengthLong.takeIf { it > 0 } ?: r.apkSize
        conn.inputStream.use { input ->
            part.outputStream().use { output ->
                val buf = ByteArray(1 shl 16)
                var done = 0L
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    output.write(buf, 0, n)
                    done += n
                    if (total > 0) progress = done.toFloat() / total
                }
            }
        }
        conn.disconnect()
        if (r.apkSize > 0 && part.length() != r.apkSize) error("download incomplete (${part.length()} of ${r.apkSize} bytes)")
        if (!part.renameTo(out)) error("could not store the download")
        return out
    }

    private fun signerDigests(signatures: Array<android.content.pm.Signature>?): Set<String> =
        signatures.orEmpty().map { s -> MessageDigest.getInstance("SHA-256").digest(s.toByteArray()).joinToString("") { "%02x".format(it) } }.toSet()

    @Suppress("DEPRECATION")
    private fun sameSigner(context: Context, apk: File): Boolean {
        val pm = context.packageManager
        val flags = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) PackageManager.GET_SIGNING_CERTIFICATES else PackageManager.GET_SIGNATURES
        val mine = pm.getPackageInfo(context.packageName, flags)
        val theirs = pm.getPackageArchiveInfo(apk.absolutePath, flags) ?: error("the download is not a valid APK")
        if (theirs.packageName != context.packageName) error("the download is a different app (${theirs.packageName})")
        val a: Set<String>
        val b: Set<String>
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            a = signerDigests(mine.signingInfo?.apkContentsSigners)
            b = signerDigests(theirs.signingInfo?.apkContentsSigners)
        } else {
            a = signerDigests(mine.signatures)
            b = signerDigests(theirs.signatures)
        }
        return a.isNotEmpty() && a == b
    }

    private fun install(context: Context, apk: File) {
        val installer = context.packageManager.packageInstaller
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply {
            setAppPackageName(context.packageName)
            setSize(apk.length())
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED)
        }
        val id = installer.createSession(params)
        installer.openSession(id).use { session ->
            session.openWrite("base.apk", 0, apk.length()).use { out ->
                apk.inputStream().use { it.copyTo(out, 1 shl 16) }
                session.fsync(out)
            }
            val intent = Intent(context, UpdateReceiver::class.java).setAction(ACTION_INSTALL_RESULT)
            val flags = PendingIntent.FLAG_UPDATE_CURRENT or (if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) PendingIntent.FLAG_MUTABLE else 0)
            session.commit(PendingIntent.getBroadcast(context, id, intent, flags).intentSender)
        }
    }

    internal fun onInstallResult(context: Context, intent: Intent) {
        when (val status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
            PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                @Suppress("DEPRECATION")
                val confirm = if (Build.VERSION.SDK_INT >= 33) intent.getParcelableExtra(Intent.EXTRA_INTENT, Intent::class.java)
                else intent.getParcelableExtra(Intent.EXTRA_INTENT)
                confirm?.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)?.let { context.startActivity(it) }
            }
            PackageInstaller.STATUS_SUCCESS -> {
                // Normally not seen: the update replaces this process.
                phase = Phase.UP_TO_DATE
                File(context.cacheDir, "update").deleteRecursively()
            }
            else -> {
                phase = Phase.FAILED
                val detail = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE).orEmpty()
                message = if (status == PackageInstaller.STATUS_FAILURE_ABORTED) "Update cancelled." else "Android did not install the update ($status) $detail".trim()
            }
        }
    }
}

class UpdateReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action == Updater.ACTION_INSTALL_RESULT) Updater.onInstallResult(context, intent)
    }
}
