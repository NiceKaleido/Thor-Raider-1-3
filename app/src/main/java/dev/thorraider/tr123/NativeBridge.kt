package dev.thorraider.tr123

import android.view.Surface

object NativeBridge {
    init {
        System.loadLibrary("thorraider")
    }

    fun interface ProgressListener {
        fun onProgress(module: String, progress: Float)
    }

    external fun pretranslate(installDir: String, cacheDir: String, listener: ProgressListener): String?
    external fun setSurface(surface: Surface?)
    external fun startGame(installDir: String, dataDir: String, cacheDir: String, driverMode: Int, args: String, fps: Int)
    external fun currentGame(): Int
    external fun setFps(fps: Int)
    external fun setControllerType(type: Int)
    external fun setGameHudHidden(hidden: Boolean)
    external fun setPhotoMenuHidden(hidden: Boolean)
    external fun laraStatus(): IntArray
    external fun inventory(): Array<String>
    external fun useItem(objectId: Int)
    external fun playSound(sfx: Int)
    external fun holster()
    external fun chooseItem(objectId: Int)
    external fun saveSlots(game: Int): Array<String>
    external fun mapState(): IntArray
    external fun room(room: Int): IntArray
    external fun mapItems(): IntArray
    external fun photoMode(on: Boolean)
    external fun photoActive(): Boolean
    external fun photoOptions(): IntArray
    external fun photoSet(option: Int, value: Int)
    external fun photoOutfitUnlocks(): Int
    external fun requestScreenshot()
    external fun takeScreenshot(): IntArray?
    external fun levelSprite(installDir: String, game: Int, level: String, objectId: Int): IntArray?
    external fun quickSave(slot: Int)
    external fun quickLoad(slot: Int)
    external fun titleLoad(slot: Int)
    external fun levelStats(): IntArray
    external fun setPaused(paused: Boolean)
    external fun loadModel(path: String, textureDir: String): Int
    external fun levelFile(game: Int): String
    external fun levelSecrets(installDir: String, game: Int, levelFile: String): IntArray
    external fun renderLevelMap(installDir: String, game: Int, levelFile: String, x: Int, y: Int, z: Int, iso: Boolean): IntArray?
    external fun loadAlignedModel(path: String, textureDir: String, installDir: String, game: Int, levelFile: String, objectId: Int): Int
    external fun loadClassicModel(installDir: String, game: Int, levelFile: String, objectId: Int): Int
    external fun renderModel(handle: Int, yaw: Float, pitch: Float, objectPitch: Float, size: Int, pixels: java.nio.ByteBuffer): Boolean
    external fun loadImage(path: String, maxWidth: Int, pixels: java.nio.ByteBuffer): IntArray?
    external fun loadFont(path: String, pixels: java.nio.ByteBuffer?): IntArray?
    external fun key(vk: Int, scan: Int, down: Boolean)
    external fun pad(buttons: Int, lt: Int, rt: Int, lx: Int, ly: Int, rx: Int, ry: Int)
    external fun focus(gained: Boolean)
    external fun glInfo(): String
}
