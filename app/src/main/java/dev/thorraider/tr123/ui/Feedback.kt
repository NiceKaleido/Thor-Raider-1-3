package dev.thorraider.tr123.ui

import android.content.Context
import android.os.Build
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import dev.thorraider.tr123.Settings

object Feedback {
    var vibration = true
    private var vibrator: Vibrator? = null

    fun init(context: Context) {
        val settings = Settings(context)
        vibration = settings.feedbackVibration
        vibrator = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            (context.getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as? VibratorManager)?.defaultVibrator
        } else {
            @Suppress("DEPRECATION")
            context.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
        }
    }

    fun tick() = vibrate(12)

    fun choose() = vibrate(28)

    private fun vibrate(ms: Long) {
        if (vibration) runCatching {
            val v = vibrator ?: return@runCatching
            if (v.hasVibrator()) v.vibrate(VibrationEffect.createOneShot(ms, VibrationEffect.DEFAULT_AMPLITUDE))
        }
    }
}
