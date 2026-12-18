package dev.thorraider.tr123.ui

import android.net.Uri
import androidx.activity.ComponentActivity
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver

/**
 * System file browser (open file, open folder, create file) for screens that may sit on the lower screen.
 *
 * The launchers are registered by each activity in onCreate, not remembered by a composable: the lower screen is a
 * Presentation that is torn down while the file browser covers the app, so a launcher remembered there would be
 * gone, and its result dropped, by the time the chosen file comes back. Result callbacks must therefore write to
 * app-wide state, not to state remembered in the composable that launched them.
 */
object Pickers {
    private class Launchers(
        val open: ActivityResultLauncher<Array<String>>,
        val tree: ActivityResultLauncher<Uri?>,
        val create: ActivityResultLauncher<String>,
    )

    private var current: Launchers? = null
    private var pending: ((Uri?) -> Unit)? = null

    /** A file browser the app opened is in front: the activities keep the lower screen up meanwhile. */
    val open: Boolean get() = pending != null

    fun register(activity: ComponentActivity) {
        val deliver: (Uri?) -> Unit = { uri -> pending.also { pending = null }?.invoke(uri) }
        val l = Launchers(
            activity.registerForActivityResult(ActivityResultContracts.OpenDocument(), deliver),
            activity.registerForActivityResult(ActivityResultContracts.OpenDocumentTree(), deliver),
            activity.registerForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream"), deliver),
        )
        // The activity in front owns the pickers (launcher and game activity each register their own).
        activity.lifecycle.addObserver(LifecycleEventObserver { _, e ->
            when (e) {
                Lifecycle.Event.ON_START -> current = l
                Lifecycle.Event.ON_DESTROY -> if (current === l) current = null
                else -> {}
            }
        })
    }

    /** Opens a file; returns an error message if the browser could not be started. */
    fun openDocument(types: Array<String>, onResult: (Uri?) -> Unit): String? = launch(onResult) { it.open.launch(types) }
    fun openFolder(onResult: (Uri?) -> Unit): String? = launch(onResult) { it.tree.launch(null) }
    fun createDocument(name: String, onResult: (Uri?) -> Unit): String? = launch(onResult) { it.create.launch(name) }

    private fun launch(onResult: (Uri?) -> Unit, start: (Launchers) -> Unit): String? {
        val l = current ?: return "The file browser is not available right now."
        pending = onResult
        return runCatching { start(l) }.exceptionOrNull()?.let {
            pending = null
            "Could not open the file browser: ${it.message ?: it.javaClass.simpleName}"
        }
    }
}
