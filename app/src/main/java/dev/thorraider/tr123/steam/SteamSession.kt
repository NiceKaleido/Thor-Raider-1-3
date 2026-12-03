package dev.thorraider.tr123.steam

import android.content.Context
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import `in`.dragonbra.javasteam.enums.EResult
import `in`.dragonbra.javasteam.steam.authentication.AuthSessionDetails
import `in`.dragonbra.javasteam.steam.authentication.IAuthenticator
import `in`.dragonbra.javasteam.steam.handlers.steamapps.License
import `in`.dragonbra.javasteam.steam.handlers.steamapps.callback.LicenseListCallback
import `in`.dragonbra.javasteam.steam.handlers.steamuser.LogOnDetails
import `in`.dragonbra.javasteam.steam.handlers.steamuser.SteamUser
import `in`.dragonbra.javasteam.steam.handlers.steamuser.callback.LoggedOffCallback
import `in`.dragonbra.javasteam.steam.handlers.steamuser.callback.LoggedOnCallback
import `in`.dragonbra.javasteam.steam.steamclient.SteamClient
import `in`.dragonbra.javasteam.steam.steamclient.callbackmgr.CallbackManager
import `in`.dragonbra.javasteam.steam.steamclient.callbacks.ConnectedCallback
import `in`.dragonbra.javasteam.steam.steamclient.callbacks.DisconnectedCallback
import java.util.concurrent.CompletableFuture

object SteamSession {
    enum class Phase { SIGNED_OUT, CONNECTING, QR, WAITING, NEED_CODE, SIGNED_IN }

    private enum class Mode { QR, CREDENTIALS, TOKEN }

    var phase by mutableStateOf(Phase.SIGNED_OUT)
        private set
    var qrUrl by mutableStateOf<String?>(null)
        private set
    var codePrompt by mutableStateOf("")
        private set
    var message by mutableStateOf("")
        private set
    var accountName by mutableStateOf("")
        private set
    var hasToken by mutableStateOf(false)
        private set
    var licensesReady by mutableStateOf(false)
        private set

    @Volatile var client: SteamClient? = null
        private set
    @Volatile var licenses: List<License> = emptyList()
        private set

    private lateinit var store: TokenStore
    private var manager: CallbackManager? = null
    @Volatile private var running = false
    private var mode = Mode.TOKEN
    private var user = ""
    private var pass = ""
    private var pendingCode: CompletableFuture<String>? = null
    private val listeners = mutableListOf<(Boolean) -> Unit>()

    fun init(context: Context) {
        if (::store.isInitialized) return
        System.setProperty("kotlinx.coroutines.io.parallelism", "12")
        if (java.security.Security.getProvider("BC") !is org.bouncycastle.jce.provider.BouncyCastleProvider) {
            java.security.Security.removeProvider("BC")
            java.security.Security.insertProviderAt(org.bouncycastle.jce.provider.BouncyCastleProvider(), 1)
        }
        store = TokenStore(context.applicationContext)
        accountName = store.accountName
        hasToken = store.refreshToken != null
    }

    val steamId: Long get() = if (::store.isInitialized) store.steamId else 0L

    fun loginQr() = start(Mode.QR)

    fun loginCredentials(username: String, password: String) {
        user = username.trim()
        pass = password
        start(Mode.CREDENTIALS)
    }

    fun resume(onReady: ((Boolean) -> Unit)? = null) {
        if (phase == Phase.SIGNED_IN && licensesReady) {
            onReady?.invoke(true)
            return
        }
        onReady?.let { synchronized(listeners) { listeners += it } }
        if (phase == Phase.SIGNED_OUT && hasToken) start(Mode.TOKEN)
        else if (!hasToken) notifyReady(false)
    }

    fun submitCode(code: String) {
        pendingCode?.complete(code.trim())
        pendingCode = null
        phase = Phase.WAITING
        message = "Checking code..."
    }

    fun cancel() {
        pendingCode?.cancel(true)
        pendingCode = null
        stop()
        phase = Phase.SIGNED_OUT
        message = ""
        notifyReady(false)
    }

    fun signOut() {
        runCatching { client?.getHandler(SteamUser::class.java)?.logOff() }
        stop()
        store.clear()
        hasToken = false
        accountName = ""
        licensesReady = false
        licenses = emptyList()
        phase = Phase.SIGNED_OUT
        message = "Signed out"
    }

    private fun notifyReady(ok: Boolean) {
        val l = synchronized(listeners) { listeners.toList().also { listeners.clear() } }
        l.forEach { it(ok) }
    }

    private fun start(m: Mode) {
        stop()
        mode = m
        phase = Phase.CONNECTING
        message = "Connecting to Steam..."
        licensesReady = false
        val c = SteamClient()
        val cm = CallbackManager(c)
        client = c
        manager = cm
        cm.subscribe(ConnectedCallback::class.java) { onConnected(c) }
        cm.subscribe(DisconnectedCallback::class.java) { onDisconnected(c) }
        cm.subscribe(LoggedOnCallback::class.java) { onLoggedOn(it) }
        cm.subscribe(LoggedOffCallback::class.java) {
            phase = Phase.SIGNED_OUT
            message = "Logged off: ${it.result}"
        }
        cm.subscribe(LicenseListCallback::class.java) {
            licenses = it.licenseList
            licensesReady = true
            notifyReady(true)
        }
        running = true
        Thread({
            c.connect()
            while (running && client === c) runCatching { cm.runWaitCallbacks(1000L) }
        }, "steam-callbacks").start()
    }

    private fun stop() {
        running = false
        val c = client
        client = null
        manager = null
        runCatching { c?.disconnect() }
    }

    private fun onConnected(c: SteamClient) {
        if (mode == Mode.TOKEN) {
            logOn(c, store.accountName, store.refreshToken ?: return fail("No saved sign-in"))
            return
        }
        Thread({
            try {
                val details = AuthSessionDetails().apply {
                    deviceFriendlyName = "Thor Raider (AYN Thor)"
                    persistentSession = true
                    authenticator = authenticator()
                    if (mode == Mode.CREDENTIALS) {
                        username = user
                        password = pass
                    }
                }
                val auth = c.authentication
                val result = if (mode == Mode.QR) {
                    val session = auth.beginAuthSessionViaQR(details).get()
                    qrUrl = session.challengeUrl
                    phase = Phase.QR
                    message = "Scan with the Steam app on your phone"
                    session.challengeUrlChanged = object : `in`.dragonbra.javasteam.steam.authentication.IChallengeUrlChanged {
                        override fun onChanged(qrAuthSession: `in`.dragonbra.javasteam.steam.authentication.QrAuthSession?) {
                            qrUrl = qrAuthSession?.challengeUrl
                        }
                    }
                    session.pollingWaitForResult().get()
                } else {
                    phase = Phase.WAITING
                    message = "Signing in..."
                    auth.beginAuthSessionViaCredentials(details).get().pollingWaitForResult().get()
                }
                pass = ""
                qrUrl = null
                store.accountName = result.accountName
                store.refreshToken = result.refreshToken
                hasToken = true
                accountName = result.accountName
                logOn(c, result.accountName, result.refreshToken)
            } catch (e: Throwable) {
                Log.w("ThorSteam", "auth failed", e)
                if (client === c) fail(describe(e))
            }
        }, "steam-auth").start()
    }

    private fun authenticator() = object : IAuthenticator {
        override fun getDeviceCode(previousCodeWasIncorrect: Boolean): CompletableFuture<String> =
            ask(if (previousCodeWasIncorrect) "That code was wrong. Enter the Steam Guard code from the Steam app" else "Enter the Steam Guard code from the Steam app")

        override fun getEmailCode(email: String?, previousCodeWasIncorrect: Boolean): CompletableFuture<String> =
            ask(if (previousCodeWasIncorrect) "That code was wrong. Enter the code sent to ${email ?: "your email"}" else "Enter the code sent to ${email ?: "your email"}")

        override fun acceptDeviceConfirmation(): CompletableFuture<Boolean> {
            message = "Approve the sign-in in the Steam app, or enter a code"
            return CompletableFuture.completedFuture(true)
        }
    }

    private fun ask(prompt: String): CompletableFuture<String> {
        val f = CompletableFuture<String>()
        pendingCode = f
        codePrompt = prompt
        phase = Phase.NEED_CODE
        message = ""
        return f
    }

    private fun logOn(c: SteamClient, account: String, token: String) {
        phase = Phase.WAITING
        message = "Logging on..."
        val details = LogOnDetails().apply {
            username = account
            accessToken = token
            shouldRememberPassword = true
            loginID = 0x54524131
        }
        c.getHandler(SteamUser::class.java)?.logOn(details)
    }

    private fun onLoggedOn(cb: LoggedOnCallback) {
        if (cb.result != EResult.OK) {
            if (cb.result == EResult.InvalidPassword || cb.result == EResult.AccessDenied || cb.result == EResult.Expired) {
                store.refreshToken = null
                hasToken = false
            }
            fail("Steam refused the sign-in (${cb.result})")
            return
        }
        store.steamId = cb.clientSteamID?.convertToUInt64() ?: 0L
        accountName = store.accountName
        phase = Phase.SIGNED_IN
        message = ""
    }

    private fun onDisconnected(c: SteamClient) {
        if (client !== c) return
        when (phase) {
            Phase.QR -> start(Mode.QR)
            Phase.SIGNED_IN -> {
                phase = Phase.SIGNED_OUT
                licensesReady = false
                message = "Disconnected from Steam"
                running = false
            }
            else -> if (phase != Phase.SIGNED_OUT) fail("Could not reach Steam")
        }
    }

    private fun fail(text: String) {
        message = text
        phase = Phase.SIGNED_OUT
        qrUrl = null
        stop()
        notifyReady(false)
    }

    private fun describe(e: Throwable): String {
        var t: Throwable = e
        while (t.cause != null && t.cause !== t) t = t.cause!!
        return when {
            t is java.util.concurrent.CancellationException -> "Sign-in timed out"
            t.message?.contains("InvalidPassword") == true -> "Wrong account name or password"
            else -> "Sign-in failed: ${t.message ?: t.javaClass.simpleName}"
        }
    }
}
