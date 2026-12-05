package dev.thorraider.tr123.ui

import androidx.compose.foundation.Canvas
import androidx.compose.ui.unit.sp
import androidx.compose.ui.draw.alpha
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.composed
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.foundation.BorderStroke
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.dp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.NativeBridge
import kotlinx.coroutines.delay
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.sin

private const val SECTOR = 1024
private const val WALL = Int.MIN_VALUE
private const val SAME_LAYER = 1280
private const val STEP = 1024
private const val BITMAP_CELL = 12
private const val FLOOR_STEP = 2048
private const val ISO_TILE = 10f
private const val ISO_ABOVE = 1536
private const val ISO_BELOW = 6144
private const val ISO_DROP = 2048
private const val CLIMB = 768
private val NEIGHBOURS = listOf(1 to 0, -1 to 0, 0 to 1, 0 to -1)

private val DOOR_CLOSED = Color(0xFF9A2E1C)
private val DOOR_OPEN = Color(0xFF3E6B2E)
private val INTERACT = Color(0xFF2C5C86)
private val PICKUP = Color(0xFFFFC94A)
private const val SECRET_REVEAL = 3f

class RoomGeometry(val x: Int, val y: Int, val z: Int, val xs: Int, val zs: Int, val floors: IntArray) {
    fun floor(xi: Int, zi: Int): Int = if (xi in 0 until xs && zi in 0 until zs) floors[xi * zs + zi] else WALL

    companion object {
        fun from(v: IntArray): RoomGeometry? {
            if (v.size < 5) return null
            val xs = v[3]
            val zs = v[4]
            if (v.size < 5 + xs * zs) return null
            return RoomGeometry(v[0], v[1], v[2], xs, zs, v.copyOfRange(5, 5 + xs * zs))
        }
    }
}

class MapItem(val kind: Int, val objectId: Int, val x: Int, val y: Int, val z: Int, val state: Int)

data class CacheKey(val map: LevelMap, val region: Int, val band: Int, val iso: Boolean)

class MapCache(val key: CacheKey, val image: androidx.compose.ui.graphics.ImageBitmap, val originX: Float, val originY: Float)

class MapColors(val regionHigh: Int, val regionLow: Int, val above: Int, val below: Int, val edge: Int, val faint: Int)

private fun lerp(a: Int, b: Int, t: Float): Int {
    val f = t.coerceIn(0f, 1f)
    fun ch(s: Int) = (((a shr s) and 0xff) + ((((b shr s) and 0xff) - ((a shr s) and 0xff)) * f)).toInt()
    return (0xff shl 24) or (ch(16) shl 16) or (ch(8) shl 8) or ch(0)
}

private fun darken(c: Int, f: Float): Int {
    fun ch(s: Int) = (((c shr s) and 0xff) * f).toInt()
    return (c and 0xff000000.toInt()) or (ch(16) shl 16) or (ch(8) shl 8) or ch(0)
}

private fun withAlpha(c: Int, a: Float) = ((a.coerceIn(0f, 1f) * 255).toInt() shl 24) or (c and 0xffffff)

class LevelMap(private val cells: Map<Long, IntArray>, val minX: Int, val maxX: Int, val minZ: Int, val maxZ: Int) {
    fun nearest(cx: Int, cz: Int, y: Int): Int? = cells[key(cx, cz)]?.minByOrNull { abs(it - y) }

    private var regionKey = Long.MIN_VALUE
    private var regionCache: Map<Long, Int> = emptyMap()

    var regionVersion = 0
        private set

    fun region(cx: Int, cz: Int, y: Int): Map<Long, Int> {
        val k = key(cx, cz) xor (y / 256).toLong().shl(48)
        if (k == regionKey) return regionCache
        regionCache[key(cx, cz)]?.let { h ->
            if (abs(h - y) <= CLIMB) {
                regionKey = k
                return regionCache
            }
        }
        val start = nearest(cx, cz, y)
        val out = HashMap<Long, Int>()
        if (start != null) {
            val queue = ArrayDeque<Long>()
            out[key(cx, cz)] = start
            queue.add(key(cx, cz))
            while (queue.isNotEmpty() && out.size < 30000) {
                val c = queue.removeFirst()
                val h = out[c] ?: continue
                val x = (c shr 32).toInt()
                val z = c.toInt()
                for ((dx, dz) in NEIGHBOURS) {
                    val n = key(x + dx, z + dz)
                    if (out.containsKey(n)) continue
                    val nh = nearest(x + dx, z + dz, h) ?: continue
                    if (abs(nh - h) <= CLIMB) {
                        out[n] = nh
                        queue.add(n)
                    }
                }
            }
        }
        regionKey = k
        regionCache = out
        regionVersion++
        return out
    }

    class Iso(val bitmap: android.graphics.Bitmap, val originX: Float, val originY: Float, val tile: Float, val heightScale: Float)

    fun renderIso(region: Map<Long, Int>, ly: Int, tile: Float, colors: MapColors): Iso {
        val hs = tile * 0.8f / SECTOR
        data class Cell(val cx: Int, val cz: Int, val h: Int, val inRegion: Boolean)
        val visible = ArrayList<Cell>()
        for ((k, list) in cells) {
            val cx = (k shr 32).toInt()
            val cz = k.toInt()
            val r = region[k]
            if (r != null) {
                visible.add(Cell(cx, cz, r, true))
                continue
            }
            val h = list.filter { it - ly in -ISO_ABOVE..ISO_BELOW }.minByOrNull { abs(it - ly) } ?: continue
            visible.add(Cell(cx, cz, h, false))
        }
        if (visible.isEmpty()) return Iso(android.graphics.Bitmap.createBitmap(1, 1, android.graphics.Bitmap.Config.ARGB_8888), 0f, 0f, tile, hs)
        fun sx(cx: Float, cz: Float) = (cx - cz) * tile
        fun sy(cx: Float, cz: Float, h: Int) = (cx + cz) * tile / 2 + (h - ly) * hs
        var minX = Float.MAX_VALUE
        var maxX = -Float.MAX_VALUE
        var minY = Float.MAX_VALUE
        var maxY = -Float.MAX_VALUE
        for (c in visible) {
            minX = minOf(minX, sx(c.cx.toFloat(), c.cz + 1f))
            maxX = maxOf(maxX, sx(c.cx + 1f, c.cz.toFloat()))
            minY = minOf(minY, sy(c.cx.toFloat(), c.cz.toFloat(), c.h))
            maxY = maxOf(maxY, sy(c.cx + 1f, c.cz + 1f, c.h) + ISO_DROP * hs)
        }
        val w = (maxX - minX + 4).toInt().coerceIn(1, 4096)
        val h = (maxY - minY + 4).toInt().coerceIn(1, 4096)
        val bmp = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888)
        val canvas = android.graphics.Canvas(bmp)
        canvas.translate(-minX + 2, -minY + 2)
        val paint = android.graphics.Paint().apply { isAntiAlias = true }
        val line = android.graphics.Paint().apply { isAntiAlias = true; style = android.graphics.Paint.Style.STROKE; strokeWidth = 1.2f; color = colors.edge }
        val path = android.graphics.Path()
        val heights = HashMap<Long, Int>(visible.size * 2)
        for (c in visible) heights[key(c.cx, c.cz)] = c.h
        val regionMin = region.values.minOrNull() ?: ly
        val regionMax = region.values.maxOrNull() ?: ly
        visible.sortWith(compareBy<Cell>({ it.cx + it.cz }, { -it.h }))
        fun quad(x0: Float, y0: Float, x1: Float, y1: Float, x2: Float, y2: Float, x3: Float, y3: Float, color: Int, outline: Boolean) {
            path.reset()
            path.moveTo(x0, y0)
            path.lineTo(x1, y1)
            path.lineTo(x2, y2)
            path.lineTo(x3, y3)
            path.close()
            paint.color = color
            canvas.drawPath(path, paint)
            if (outline) canvas.drawPath(path, line)
        }
        for (c in visible) {
            val top = if (c.inRegion) {
                val t = if (regionMax > regionMin) (c.h - regionMin).toFloat() / (regionMax - regionMin) else 0f
                lerp(colors.regionHigh, colors.regionLow, t)
            } else {
                val dy = c.h - ly
                withAlpha(if (dy > 0) colors.below else colors.above, 0.85f - 0.5f * (abs(dy) / ISO_BELOW.toFloat()).coerceIn(0f, 1f))
            }
            val x = c.cx.toFloat()
            val z = c.cz.toFloat()
            val n = sx(x, z) to sy(x, z, c.h)
            val e = sx(x + 1, z) to sy(x + 1, z, c.h)
            val so = sx(x + 1, z + 1) to sy(x + 1, z + 1, c.h)
            val wv = sx(x, z + 1) to sy(x, z + 1, c.h)
            val dropX = ((heights[key(c.cx + 1, c.cz)] ?: (c.h + ISO_DROP)) - c.h).coerceAtLeast(0) * hs
            val dropZ = ((heights[key(c.cx, c.cz + 1)] ?: (c.h + ISO_DROP)) - c.h).coerceAtLeast(0) * hs
            val alpha = (top ushr 24) / 255f
            if (dropX > 0.5f) quad(e.first, e.second, so.first, so.second, so.first, so.second + dropX, e.first, e.second + dropX, withAlpha(darken(top, 0.62f), alpha), c.inRegion)
            if (dropZ > 0.5f) quad(wv.first, wv.second, so.first, so.second, so.first, so.second + dropZ, wv.first, wv.second + dropZ, withAlpha(darken(top, 0.78f), alpha), c.inRegion)
            quad(n.first, n.second, e.first, e.second, so.first, so.second, wv.first, wv.second, top, false)
        }
        return Iso(bmp, -minX + 2, -minY + 2, tile, hs)
    }

    fun render(region: Map<Long, Int>, ly: Int, px: Int, colors: MapColors): android.graphics.Bitmap {
        val w = (maxX - minX + 1) * px
        val h = (maxZ - minZ + 1) * px
        val bmp = android.graphics.Bitmap.createBitmap(w.coerceAtLeast(1), h.coerceAtLeast(1), android.graphics.Bitmap.Config.ARGB_8888)
        val c = android.graphics.Canvas(bmp)
        val paint = android.graphics.Paint()
        val edge = android.graphics.Paint().apply { color = colors.edge; strokeWidth = (px / 4f).coerceAtLeast(1.5f) }
        val faint = android.graphics.Paint().apply { color = colors.faint; strokeWidth = 1f }
        val regionMin = region.values.minOrNull() ?: ly
        val regionMax = region.values.maxOrNull() ?: ly
        for ((k, list) in cells) {
            val cx = (k shr 32).toInt()
            val cz = k.toInt()
            val inRegion = region[k]
            val hgt = inRegion ?: list.minByOrNull { abs(it - ly) } ?: continue
            val left = ((cx - minX) * px).toFloat()
            val top = ((maxZ - cz) * px).toFloat()
            if (inRegion != null) {
                val t = if (regionMax > regionMin) (hgt - regionMin).toFloat() / (regionMax - regionMin) else 0f
                paint.color = lerp(colors.regionHigh, colors.regionLow, t)
                c.drawRect(left, top, left + px, top + px, paint)
                if (!region.containsKey(key(cx, cz + 1))) c.drawLine(left, top, left + px, top, edge)
                if (!region.containsKey(key(cx, cz - 1))) c.drawLine(left, top + px, left + px, top + px, edge)
                if (!region.containsKey(key(cx - 1, cz))) c.drawLine(left, top, left, top + px, edge)
                if (!region.containsKey(key(cx + 1, cz))) c.drawLine(left + px, top, left + px, top + px, edge)
                continue
            }
            val dy = hgt - ly
            val t = (abs(dy) / 6000f).coerceIn(0f, 1f)
            paint.color = withAlpha(if (dy > 0) colors.below else colors.above, 0.75f - 0.45f * t)
            c.drawRect(left, top, left + px, top + px, paint)
            fun cliff(nx: Int, nz: Int): Boolean {
                val n = nearest(nx, nz, hgt) ?: return true
                return abs(n - hgt) > STEP
            }
            if (cliff(cx, cz + 1)) c.drawLine(left, top, left + px, top, faint)
            if (cliff(cx, cz - 1)) c.drawLine(left, top + px, left + px, top + px, faint)
            if (cliff(cx - 1, cz)) c.drawLine(left, top, left, top + px, faint)
            if (cliff(cx + 1, cz)) c.drawLine(left + px, top, left + px, top + px, faint)
        }
        return bmp
    }

    companion object {
        fun key(cx: Int, cz: Int): Long = (cx.toLong() shl 32) or (cz.toLong() and 0xffffffffL)

        fun build(rooms: List<RoomGeometry>): LevelMap {
            val tmp = HashMap<Long, MutableList<Int>>()
            var minX = Int.MAX_VALUE
            var maxX = Int.MIN_VALUE
            var minZ = Int.MAX_VALUE
            var maxZ = Int.MIN_VALUE
            for (r in rooms) {
                for (xi in 1 until r.xs - 1) for (zi in 1 until r.zs - 1) {
                    val h = r.floor(xi, zi)
                    if (h == WALL) continue
                    val cx = r.x / SECTOR + xi
                    val cz = r.z / SECTOR + zi
                    val list = tmp.getOrPut(key(cx, cz)) { mutableListOf() }
                    if (list.none { abs(it - h) < 128 }) list.add(h)
                    minX = minOf(minX, cx)
                    maxX = maxOf(maxX, cx)
                    minZ = minOf(minZ, cz)
                    maxZ = maxOf(maxZ, cz)
                }
            }
            return LevelMap(tmp.mapValues { it.value.toIntArray() }, minX, maxX, minZ, maxZ)
        }
    }
}

class MapImage(val image: androidx.compose.ui.graphics.ImageBitmap, val originX: Float, val originY: Float, val tile: Float, val heightScale: Float, val ly: Int, val iso: Boolean)

class MapSecret(val cx: Int, val cz: Int, val h: Int, val index: Int)

/** In-game sprites of pickups (TR1-3 draw pickups as sprites), loaded from the level file once per object. */
object MapSprites {
    private val cache = androidx.compose.runtime.mutableStateMapOf<String, androidx.compose.ui.graphics.ImageBitmap?>()
    private val loading = mutableSetOf<String>()

    fun get(game: Int, level: String, objectId: Int): androidx.compose.ui.graphics.ImageBitmap? {
        val key = "$game:$level:$objectId"
        if (cache.containsKey(key)) return cache[key]
        if (level.isEmpty() || !loading.add(key)) return null
        Thread {
            cache[key] = runCatching {
                val v = NativeBridge.levelSprite(GameFonts.installDir, game, level, objectId) ?: return@runCatching null
                android.graphics.Bitmap.createBitmap(v, 2, v[0], v[0], v[1], android.graphics.Bitmap.Config.ARGB_8888).asImageBitmap()
            }.getOrNull()
        }.start()
        return null
    }
}

object MapState {
    var floorOffset by mutableIntStateOf(0)
    var secrets by mutableStateOf<List<MapSecret>>(emptyList())
    var secretFlags by mutableIntStateOf(0)
    private var secretsFor = ""
    var zoom by mutableFloatStateOf(1f)
    var pan by mutableStateOf(Offset.Zero)
    var follow by mutableStateOf(true)
    var image by mutableStateOf<MapImage?>(null)
    var iso by mutableStateOf(false)

    suspend fun renderLoop() {
        while (true) {
            val l = lara
            val level = InventoryState.levelFile
            val game = ThemeState.runningGame
            if (l != null && level.isNotEmpty() && game in 1..3) {
                if (secretsFor != "$game:$level") {
                    secretsFor = "$game:$level"
                    val v = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                        runCatching { NativeBridge.levelSecrets(GameFonts.installDir, game, level) }.getOrNull() ?: IntArray(0)
                    }
                    secrets = (0 until v.size / 4).map { MapSecret(v[it * 4], v[it * 4 + 1], v[it * 4 + 2], v[it * 4 + 3]) }
                }
                runCatching { NativeBridge.levelStats() }.getOrNull()?.let { if (it.size > 8 && it[0] == 1) secretFlags = it[8] }
                val wantIso = iso
                val data = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                    runCatching { NativeBridge.renderLevelMap(GameFonts.installDir, game, level, l[2], l[3] + floorOffset, l[4], wantIso) }.getOrNull()
                }
                if (data != null && data.size > 6) {
                    val w = data[0]
                    val h = data[1]
                    val bmp = android.graphics.Bitmap.createBitmap(data, 6, w, w, h, android.graphics.Bitmap.Config.ARGB_8888)
                    image = MapImage(bmp.asImageBitmap(), data[2] / 100f, data[3] / 100f, data[4] / 1000f, data[5] / 1000000f, l[3] + floorOffset, wantIso)
                } else if (image?.iso != wantIso) {
                    image = null
                }
            }
            delay(250)
        }
    }

    private var game = 0
    private var level = -1
    private var roomCount = 0
    private var itemPoll = 0
    var map by mutableStateOf<LevelMap?>(null)
    var items by mutableStateOf<List<MapItem>>(emptyList())
    var lara by mutableStateOf<IntArray?>(null)

    private suspend fun load() {
        val count = roomCount
        map = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
            LevelMap.build((0 until count).mapNotNull { r -> runCatching { RoomGeometry.from(NativeBridge.room(r)) }.getOrNull() })
        }
    }

    private fun loadItems() {
        val v = runCatching { NativeBridge.mapItems() }.getOrNull() ?: return
        items = (0 until v.size / 7).map { i -> MapItem(v[i * 7], v[i * 7 + 1], v[i * 7 + 2], v[i * 7 + 3], v[i * 7 + 4], v[i * 7 + 5]) }
    }

    suspend fun poll() {
        while (true) {
            androidx.compose.runtime.withFrameNanos { }
            val s = if (AppState.inGame) runCatching { NativeBridge.mapState() }.getOrNull() else null
            if (s != null && s[0] == 1) {
                val g = ThemeState.runningGame
                if (g != game || s[1] != level || s[7] != roomCount || map == null) {
                    game = g
                    level = s[1]
                    roomCount = s[7]
                    load()
                    loadItems()
                }
                if (++itemPoll % 60 == 0) loadItems()
                if (!s.contentEquals(lara)) lara = s
            } else {
                lara = null
                if (!AppState.inGame) {
                    map = null
                    level = -1
                }
            }
        }
    }
}

@Composable
fun MapPanel(modifier: Modifier = Modifier) {
    var zoom by MapState::zoom
    var pan by MapState::pan
    var follow by MapState::follow
    val lara = MapState.lara
    val map = MapState.map
    var cache by remember { mutableStateOf<MapCache?>(null) }
    val iso = MapState.iso
    val mapColors = remember(ThemeState.activeGame) {
        MapColors(0xFFF2E3C2.toInt(), 0xFFC9B28A.toInt(), 0xFF8C806A.toInt(), 0xFF5E4E3A.toInt(), 0xFF22180F.toInt(), 0x66221810)
    }
    val items = MapState.items
    val edge = Classic.stoneDark
    val marker = Classic.torch
    val floorNear = Color(0xFFE9D8B4)
    val floorLow = Color(0xFF8C7656)
    val floorHigh = Color(0xFFC8B48E)

    val torn = remember { TornShape() }
    Box(
        modifier
            .drawWithCache {
                val outline = torn.createOutline(size, layoutDirection, this)
                val path = (outline as androidx.compose.ui.graphics.Outline.Generic).path
                onDrawBehind { drawParchment(path) }
            }
            .clip(torn),
    ) {
        if (lara == null) {
            GameText("Not in a level", height = 16.dp, fallback = Classic.body, modifier = Modifier.padding(8.dp))
            return@Box
        }
        Canvas(
            Modifier.fillMaxSize().pointerInput(Unit) {
                detectTransformGestures { _, p, z, _ ->
                    zoom = (zoom * z).coerceIn(0.2f, 6f)
                    pan += p
                    follow = false
                }
            },
        ) {
            val cell = 14f * zoom
            val lx = lara[2] / SECTOR.toFloat()
            val lz = lara[4] / SECTOR.toFloat()
            val ly = lara[3]
            val shift = if (follow) Offset.Zero else pan
            val center = Offset(size.width / 2, size.height / 2) + shift
            val hs = ISO_TILE * 0.8f / SECTOR
            fun project(wx: Float, wz: Float, wy: Int): Offset = if (iso) {
                Offset(
                    center.x + ((wx - wz) - (lx - lz)) * ISO_TILE * zoom,
                    center.y + (((wx + wz) - (lx + lz)) * ISO_TILE / 2 + (wy - ly) * hs) * zoom,
                )
            } else {
                Offset(center.x + (wx - lx) * cell, center.y - (wz - lz) * cell)
            }

            val mi = MapState.image
            if (mi != null) {
                val anchor = if (mi.iso) {
                    Offset(((lx - lz) * mi.tile + mi.originX), ((lx + lz) * mi.tile / 2 + (ly - mi.ly) * mi.heightScale + mi.originY))
                } else {
                    Offset(lx * mi.tile + mi.originX, -lz * mi.tile + mi.originY)
                }
                val s2 = zoom * (if (mi.iso) ISO_TILE else 14f) / mi.tile
                drawImage(
                    mi.image,
                    dstOffset = androidx.compose.ui.unit.IntOffset((center.x - anchor.x * s2).toInt(), (center.y - anchor.y * s2).toInt()),
                    dstSize = androidx.compose.ui.unit.IntSize((mi.image.width * s2).toInt(), (mi.image.height * s2).toInt()),
                    filterQuality = androidx.compose.ui.graphics.FilterQuality.Low,
                )
            }

            val viewY = ly + MapState.floorOffset
            fun near(x: Float, z: Float, y: Int) = abs(x - lx) <= SECRET_REVEAL && abs(z - lz) <= SECRET_REVEAL && abs(y - ly) <= SAME_LAYER * 2
            for (sec in MapState.secrets) {
                if (abs(sec.h - viewY) > SAME_LAYER * 2) continue
                val found = (MapState.secretFlags shr sec.index) and 1 == 1
                if (!found && !near(sec.cx + 0.5f, sec.cz + 0.5f, sec.h)) continue
                val p = project(sec.cx + 0.5f, sec.cz + 0.5f, sec.h)
                val r = (cell * 0.38f).coerceAtLeast(5f)
                drawStar(p, r, PICKUP, found)
            }
            val game = ThemeState.runningGame
            val levelFile = InventoryState.levelFile
            for (it in items) {
                if (abs(it.y - viewY) > SAME_LAYER * 2) continue
                if (it.kind == 7 && !near(it.x / SECTOR.toFloat(), it.z / SECTOR.toFloat(), it.y)) continue
                val p = project(it.x / SECTOR.toFloat(), it.z / SECTOR.toFloat(), it.y)
                val r = ((if (iso) ISO_TILE * zoom else cell) * 0.32f).coerceAtLeast(4f)
                // Pickups appear as their in-game sprite on a soft glow, like an object catching the light.
                val sprite = if (it.kind >= 5) MapSprites.get(game, levelFile, it.objectId) else null
                if (sprite != null) {
                    val size = (r * 3.4f).coerceAtLeast(30f)
                    drawCircle(Brush.radialGradient(listOf(PICKUP.copy(alpha = 0.7f), PICKUP.copy(alpha = 0.25f), Color.Transparent), center = p, radius = size * 0.8f), size * 0.8f, p)
                    drawCircle(INK.copy(alpha = 0.55f), size * 0.56f, p, style = Stroke(1.5f))
                    val sw = size * sprite.width / maxOf(sprite.width, sprite.height)
                    val sh = size * sprite.height / maxOf(sprite.width, sprite.height)
                    drawImage(
                        sprite,
                        dstOffset = androidx.compose.ui.unit.IntOffset((p.x - sw / 2).toInt(), (p.y - sh / 2).toInt()),
                        dstSize = androidx.compose.ui.unit.IntSize(sw.toInt().coerceAtLeast(1), sh.toInt().coerceAtLeast(1)),
                        filterQuality = androidx.compose.ui.graphics.FilterQuality.Low,
                    )
                    continue
                }
                when (it.kind) {
                    1 -> drawDoor(p, r * 1.1f, if (it.state == 0) DOOR_CLOSED else DOOR_OPEN)
                    2 -> drawBadge(p, r * 1.15f, INTERACT)
                    3 -> drawDiamond(p, r * 1.15f, INTERACT)
                    4 -> drawSwitch(p, r * 1.1f, INTERACT)
                    5 -> drawPickup(p, r * 0.7f, PICKUP)
                    6 -> drawPickup(p, r * 0.85f, PICKUP)
                    7 -> drawStar(p, r * 1.15f, PICKUP, false)
                }
            }

            val p = project(lx, lz, ly)
            val yaw = lara[5] / 32768f * Math.PI.toFloat()
            val dx = sin(yaw)
            val dz = cos(yaw)
            val raw = if (iso) Offset(dx - dz, (dx + dz) / 2) else Offset(dx, -dz)
            val len = kotlin.math.sqrt(raw.x * raw.x + raw.y * raw.y).coerceAtLeast(0.001f)
            val s = ((if (iso) ISO_TILE * zoom else cell) * 0.9f).coerceAtLeast(11f)
            drawLaraMarker(p, raw / len, s, marker)
            if (!iso) drawCompass(Offset(size.width - 28.dp.toPx(), 46.dp.toPx()), 15.dp.toPx())
        }
        if (!iso) GameText("N", height = 13.dp, fallback = Classic.heading, ink = INK, modifier = Modifier.align(Alignment.TopEnd).padding(top = 12.dp, end = 22.dp))
        FlowRow(
            Modifier.align(Alignment.TopStart).padding(10.dp).mapPlate().padding(horizontal = 8.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Legend("Closed door") { p, r -> drawDoor(p, r, DOOR_CLOSED) }
            Legend("Open door") { p, r -> drawDoor(p, r, DOOR_OPEN) }
            Legend("Lock") { p, r -> drawBadge(p, r * 0.9f, INTERACT) }
            Legend("Switch") { p, r -> drawSwitch(p, r * 0.9f, INTERACT) }
            Legend("Pickup") { p, r -> drawPickup(p, r * 0.65f, PICKUP) }
        }
        Column(Modifier.align(Alignment.BottomEnd).padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp), horizontalAlignment = Alignment.End) {
            MapButton(MapIcon.UP) {
                Feedback.tick()
                MapState.floorOffset -= FLOOR_STEP
            }
            MapButton(MapIcon.DOWN) {
                Feedback.tick()
                MapState.floorOffset += FLOOR_STEP
            }
            MapButton(MapIcon.PLUS) { zoom = (zoom * 1.4f).coerceAtMost(6f) }
            MapButton(MapIcon.MINUS) { zoom = (zoom / 1.4f).coerceAtLeast(0.2f) }
            MapButton(MapIcon.FOLLOW, enabled = !follow || MapState.floorOffset != 0) {
                Feedback.tick()
                follow = true
                pan = Offset.Zero
                MapState.floorOffset = 0
            }
        }
    }
}

// Door: an ink-drawn door leaf, red-brown when closed and green when open.
private fun DrawScope.drawDoor(p: Offset, r: Float, c: Color) {
    val tl = p - Offset(r * 0.6f, r)
    val sz = Size(r * 1.2f, r * 2f)
    drawRect(c, topLeft = tl, size = sz)
    drawRect(INK, topLeft = tl, size = sz, style = Stroke(r * 0.22f))
    drawCircle(PARCHMENT_LIGHT, r * 0.16f, p + Offset(r * 0.28f, r * 0.1f))
}

private fun DrawScope.drawPickup(p: Offset, r: Float, c: Color) {
    drawCircle(INK, r + 1.5f, p)
    drawCircle(c, r, p)
}

private fun DrawScope.drawStar(p: Offset, r: Float, c: Color, hollow: Boolean) {
    val path = Path()
    for (i in 0 until 10) {
        val a = Math.PI.toFloat() / 5f * i - Math.PI.toFloat() / 2f
        val rr = if (i % 2 == 0) r else r * 0.45f
        val x = p.x + kotlin.math.cos(a) * rr
        val y = p.y + kotlin.math.sin(a) * rr
        if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
    }
    path.close()
    if (!hollow) drawPath(path, c)
    drawPath(path, if (hollow) c else Color.Black, style = Stroke(if (hollow) 2f else 1.5f))
}

// Lock / keyhole: an ink keyhole on a blue seal.
private fun DrawScope.drawBadge(p: Offset, r: Float, c: Color) {
    drawCircle(c, r, p)
    drawCircle(INK, r, p, style = Stroke(r * 0.22f))
    drawCircle(PARCHMENT_LIGHT, r * 0.3f, p - Offset(0f, r * 0.2f))
    val hole = Path().apply {
        moveTo(p.x, p.y - r * 0.1f)
        lineTo(p.x + r * 0.22f, p.y + r * 0.55f)
        lineTo(p.x - r * 0.22f, p.y + r * 0.55f)
        close()
    }
    drawPath(hole, PARCHMENT_LIGHT)
}

// Puzzle receptacle: an ink diamond seal.
private fun DrawScope.drawDiamond(p: Offset, r: Float, c: Color) {
    val path = Path().apply {
        moveTo(p.x, p.y - r)
        lineTo(p.x + r, p.y)
        lineTo(p.x, p.y + r)
        lineTo(p.x - r, p.y)
        close()
    }
    drawPath(path, c)
    drawPath(path, INK, style = Stroke(r * 0.22f))
    drawCircle(PARCHMENT_LIGHT, r * 0.25f, p)
}

// Switch: an ink lever on a base plate.
private fun DrawScope.drawSwitch(p: Offset, r: Float, c: Color) {
    val base = Size(r * 1.6f, r * 0.7f)
    drawRect(c, topLeft = p + Offset(-r * 0.8f, r * 0.15f), size = base)
    drawRect(INK, topLeft = p + Offset(-r * 0.8f, r * 0.15f), size = base, style = Stroke(r * 0.2f))
    drawLine(INK, p + Offset(0f, r * 0.2f), p + Offset(r * 0.55f, -r * 0.85f), r * 0.28f, StrokeCap.Round)
    drawCircle(c, r * 0.24f, p + Offset(r * 0.55f, -r * 0.85f))
}

private enum class MapIcon { UP, DOWN, PLUS, MINUS, FOLLOW }

private val plateShape = CutCornerShape(6.dp)

// Controls on the map look like scraps of the same parchment, inked at the edge.
private fun Modifier.mapPlate(): Modifier = composed {
    this.shadow(3.dp, plateShape)
        .background(Brush.verticalGradient(listOf(PARCHMENT_LIGHT, PARCHMENT_DARK)), plateShape)
        .border(BorderStroke(1.5.dp, INK.copy(alpha = 0.85f)), plateShape)
}

@Composable
private fun MapButton(icon: MapIcon, enabled: Boolean = true, onClick: () -> Unit) {
    val tint = INK
    val deep = PARCHMENT_LIGHT
    Box(
        Modifier.size(38.dp)
            .alpha(if (enabled) 1f else 0.4f)
            .mapPlate()
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.size(20.dp)) {
            val w = size.width
            val c = center
            val stroke = Stroke(width = w * 0.14f, cap = StrokeCap.Round, join = StrokeJoin.Round)
            fun glyph(color: Color, o: Offset) {
                when (icon) {
                    MapIcon.UP, MapIcon.DOWN -> {
                        val d = if (icon == MapIcon.UP) -1f else 1f
                        val path = Path().apply {
                            moveTo(c.x - w * 0.36f + o.x, c.y - d * w * 0.14f + o.y)
                            lineTo(c.x + o.x, c.y + d * w * 0.24f + o.y)
                            lineTo(c.x + w * 0.36f + o.x, c.y - d * w * 0.14f + o.y)
                        }
                        drawPath(path, color, style = stroke)
                    }
                    MapIcon.PLUS, MapIcon.MINUS -> {
                        drawLine(color, Offset(c.x - w * 0.36f, c.y) + o, Offset(c.x + w * 0.36f, c.y) + o, w * 0.14f, StrokeCap.Round)
                        if (icon == MapIcon.PLUS) drawLine(color, Offset(c.x, c.y - w * 0.36f) + o, Offset(c.x, c.y + w * 0.36f) + o, w * 0.14f, StrokeCap.Round)
                    }
                    MapIcon.FOLLOW -> {
                        val path = Path().apply {
                            moveTo(c.x + o.x, c.y - w * 0.42f + o.y)
                            lineTo(c.x + w * 0.3f + o.x, c.y + w * 0.34f + o.y)
                            lineTo(c.x + o.x, c.y + w * 0.18f + o.y)
                            lineTo(c.x - w * 0.3f + o.x, c.y + w * 0.34f + o.y)
                            close()
                        }
                        drawPath(path, color)
                    }
                }
            }
            glyph(deep, Offset(1.5f, 1.5f))
            glyph(tint, Offset.Zero)
        }
    }
}

@Composable
private fun Legend(label: String, mark: DrawScope.(Offset, Float) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        Canvas(Modifier.size(11.dp)) { mark(center, size.width * 0.42f) }
        GameText(label, height = 9.dp, fallback = Classic.small, ink = INK)
    }
}


/** A sheet of paper with torn, uneven edges: small random notches along every side and clipped corners. */
class TornShape(private val seed: Int = 11) : androidx.compose.ui.graphics.Shape {
    override fun createOutline(size: Size, layoutDirection: androidx.compose.ui.unit.LayoutDirection, density: androidx.compose.ui.unit.Density): androidx.compose.ui.graphics.Outline {
        val rnd = kotlin.random.Random(seed)
        val step = with(density) { 9.dp.toPx() }
        val depth = with(density) { 5.dp.toPx() }
        val path = Path()
        fun edge(x0: Float, y0: Float, x1: Float, y1: Float, nx: Float, ny: Float, first: Boolean) {
            val len = kotlin.math.hypot(x1 - x0, y1 - y0)
            val n = (len / step).toInt().coerceAtLeast(2)
            for (i in 0..n) {
                val t = i / n.toFloat()
                // Mostly small jitter, now and then a deeper tear.
                val d = depth * (rnd.nextFloat() * 0.8f + if (rnd.nextFloat() < 0.12f) 1.4f else 0f)
                val x = x0 + (x1 - x0) * t + nx * d
                val y = y0 + (y1 - y0) * t + ny * d
                if (first && i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
        }
        val w = size.width
        val h = size.height
        val c = depth * 2.2f
        edge(c, 0f, w - c, 0f, 0f, 1f, true)
        edge(w, c, w, h - c, -1f, 0f, false)
        edge(w - c, h, c, h, 0f, -1f, false)
        edge(0f, h - c, 0f, c, 1f, 0f, false)
        path.close()
        return androidx.compose.ui.graphics.Outline.Generic(path)
    }
}

// Parchment per theme: I warm tan, II a cooler olive paper, III reddish clay.
private val PARCHMENT_LIGHT get() = when (ThemeState.activeGame) { 2 -> Color(0xFFD9D4A8); 3 -> Color(0xFFE6C6A0); else -> Color(0xFFE2CC9C) }
private val PARCHMENT_DARK get() = when (ThemeState.activeGame) { 2 -> Color(0xFF9E9A64); 3 -> Color(0xFFB27A52); else -> Color(0xFFB08C58) }
private val INK get() = when (ThemeState.activeGame) { 2 -> Color(0xFF1E2010); 3 -> Color(0xFF2E140A); else -> Color(0xFF2B1B0D) }

/** Aged parchment: warm gradient, a faint masonry pattern, stains and a burnt rim along the torn edge. */
private fun DrawScope.drawParchment(outline: Path) {
    drawPath(outline, Brush.radialGradient(listOf(PARCHMENT_LIGHT, PARCHMENT_DARK), center = center, radius = maxOf(size.width, size.height) * 0.7f))
    val rnd = kotlin.random.Random(5)
    val brick = 22.dp.toPx()
    var y = 0f
    var row = 0
    while (y < size.height) {
        drawLine(INK.copy(alpha = 0.06f), Offset(0f, y), Offset(size.width, y), 1f)
        var x = if (row % 2 == 0) 0f else brick
        while (x < size.width) {
            drawLine(INK.copy(alpha = 0.05f), Offset(x, y), Offset(x, y + brick), 1f)
            x += brick * 2
        }
        y += brick
        row++
    }
    repeat(14) {
        val c = Offset(rnd.nextFloat() * size.width, rnd.nextFloat() * size.height)
        val r = (18 + rnd.nextFloat() * 70).dp.toPx()
        drawCircle(Brush.radialGradient(listOf(Color(0x22704A1E), Color.Transparent), center = c, radius = r), r, c)
    }
    drawPath(outline, Brush.radialGradient(listOf(Color.Transparent, Color(0x55301806)), center = center, radius = maxOf(size.width, size.height) * 0.62f))
    drawPath(outline, Color(0xAA3A2210), style = Stroke(width = 3.dp.toPx()))
    drawPath(outline, Color(0x55130800), style = Stroke(width = 7.dp.toPx()))
}

private fun DrawScope.drawCompass(at: Offset, s: Float) {
    val needle = Path().apply {
        moveTo(at.x, at.y - s)
        lineTo(at.x + s * 0.32f, at.y + s * 0.15f)
        lineTo(at.x, at.y - s * 0.05f)
        lineTo(at.x - s * 0.32f, at.y + s * 0.15f)
        close()
    }
    drawPath(needle, INK)
    drawLine(INK, Offset(at.x, at.y), Offset(at.x, at.y + s * 0.7f), s * 0.12f, StrokeCap.Round)
}

/** Lara: a white arrowhead with an ink outline, a soft light around her and a faint cone where she looks. */
private fun DrawScope.drawLaraMarker(p: Offset, dir: Offset, s: Float, accent: Color) {
    val side = Offset(-dir.y, dir.x)
    val cone = Path().apply {
        moveTo(p.x, p.y)
        val a = p + dir * (s * 3.2f) + side * (s * 1.7f)
        val b = p + dir * (s * 3.2f) - side * (s * 1.7f)
        lineTo(a.x, a.y)
        lineTo(b.x, b.y)
        close()
    }
    drawPath(cone, Brush.radialGradient(listOf(Color.White.copy(alpha = 0.35f), Color.Transparent), center = p, radius = s * 3.4f))
    drawCircle(Brush.radialGradient(listOf(accent.copy(alpha = 0.55f), Color.Transparent), center = p, radius = s * 1.6f), s * 1.6f, p)
    val tip = p + dir * s
    val path = Path().apply {
        moveTo(tip.x, tip.y)
        val l = p - dir * (s * 0.7f) + side * (s * 0.75f)
        val notch = p - dir * (s * 0.25f)
        val r = p - dir * (s * 0.7f) - side * (s * 0.75f)
        lineTo(l.x, l.y)
        lineTo(notch.x, notch.y)
        lineTo(r.x, r.y)
        close()
    }
    drawPath(path, INK, style = Stroke(width = s * 0.32f, join = StrokeJoin.Round))
    drawPath(path, Color.White)
}
