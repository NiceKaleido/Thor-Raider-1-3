package dev.thorraider.tr123

import android.app.Activity
import android.app.ActivityOptions
import android.content.Intent
import android.os.Bundle
import android.view.Display
import java.io.File

class RestartActivity : Activity() {
    companion object {
        const val EXTRA_PID = "pid"
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val pid = intent.getIntExtra(EXTRA_PID, -1)
        Thread {
            val deadline = System.currentTimeMillis() + 5000
            while (pid > 0 && File("/proc/$pid").exists() && System.currentTimeMillis() < deadline) Thread.sleep(50)
            runOnUiThread {
                val launch = Intent(this, LauncherActivity::class.java)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TASK)
                    .putExtra("auto", true)
                startActivity(launch, ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY).toBundle())
                finish()
                android.os.Process.killProcess(android.os.Process.myPid())
            }
        }.start()
    }
}
