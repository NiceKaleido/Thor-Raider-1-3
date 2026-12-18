package dev.thorraider.tr123.ui

import androidx.compose.animation.animateContentSize
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.thorraider.tr123.AppState
import dev.thorraider.tr123.NativeBridge
import kotlinx.coroutines.delay

enum class InvCategory(val label: String) { WEAPONS("Weapons"), KEYS("Key items"), OTHER("Other") }

data class InvItem(
    val ring: Int,
    val objectId: Int,
    val qty: Int,
    val name: String,
    val model: String,
    val ringPitch: Int = 0,
    val itemPitch: Int = 0,
    val itemYaw: Int = 0,
) {
    val base: String get() = name.removeSuffix("_OPTION")
    val isAmmo: Boolean get() = base.endsWith("_AMMO")
    val gunName: String? get() = base.takeIf { ring == 0 && it in gunBases }

    val category: InvCategory
        get() = when {
            ring == 1 -> InvCategory.KEYS
            gunName != null || isAmmo -> InvCategory.WEAPONS
            else -> InvCategory.OTHER
        }

    fun gunType(game: Int): Int {
        val gun = gunName ?: return 0
        return gunTypes[game]?.indexOf(gun)?.takeIf { it > 0 } ?: 0
    }

    val isMedi: Boolean get() = base == "MEDI" || base == "BIGMEDI"
    val isStatsItem: Boolean get() = base == "MAP"

    val usable: Boolean
        get() = ring == 0 && (gunName != null || base == "MEDI" || base == "BIGMEDI" || base == "FLAREBOX" || base == "FLARES" || base == "FLARE")

    fun title(game: Int): String {
        val g = game.coerceIn(1, 3) - 1
        Regex("^(KEY|PUZZLE|PICKUP|ICON_PICKUP)(\\d)").find(base)?.let { m ->
            val kind = m.groupValues[1]
            val n = m.groupValues[2]
            return when (kind) {
                "KEY" -> "Key $n"
                "PUZZLE" -> "Puzzle $n"
                "PICKUP" -> "Pickup $n"
                else -> listOf("Infada Stone", "Element 115", "Eye of Isis", "Ora Dagger").getOrElse(n.toInt() - 1) { "Artefact" }
            }
        }
        return when (base) {
            "GUN" -> "Pistols"
            "SHOTGUN" -> "Shotgun"
            "MAGNUM" -> listOf("Magnums", "Automatic Pistols", "Desert Eagle")[g]
            "UZI" -> "Uzis"
            "HARPOON" -> "Harpoon Gun"
            "M16" -> listOf("M16", "M16", "MP5")[g]
            "ROCKET" -> listOf("Rocket Launcher", "Grenade Launcher", "Rocket Launcher")[g]
            "GRENADE" -> "Grenade Launcher"
            "GUN_AMMO" -> "Pistol Clips"
            "SG_AMMO" -> "Shotgun Shells"
            "MAG_AMMO" -> listOf("Magnum Clips", "Automatic Pistol Clips", "Desert Eagle Clips")[g]
            "UZI_AMMO" -> "Uzi Clips"
            "HARPOON_AMMO" -> "Harpoons"
            "M16_AMMO" -> listOf("M16 Clips", "M16 Clips", "MP5 Clips")[g]
            "ROCKET_AMMO" -> listOf("Rockets", "Grenades", "Rockets")[g]
            "GRENADE_AMMO" -> "Grenades"
            "MEDI" -> "Small Medi Pack"
            "BIGMEDI" -> "Large Medi Pack"
            "FLAREBOX", "FLARES", "FLARE" -> "Flares"
            "MAP" -> listOf("Compass", "Stopwatch", "Statistics")[g]
            "SAVEGAME_CRYSTAL" -> "Save Crystal"
            "LEADBAR" -> "Lead Bar"
            "SCION" -> "Scion"
            else -> base.lowercase().split('_').joinToString(" ") { w -> w.replaceFirstChar { it.uppercase() } }
        }
    }

    companion object {
        private val gunBases = setOf("GUN", "SHOTGUN", "MAGNUM", "UZI", "HARPOON", "M16", "ROCKET", "GRENADE")
        private val gunTypes = mapOf(
            1 to listOf("", "GUN", "MAGNUM", "UZI", "SHOTGUN"),
            2 to listOf("", "GUN", "MAGNUM", "UZI", "SHOTGUN", "M16", "ROCKET", "HARPOON"),
            3 to listOf("", "GUN", "MAGNUM", "UZI", "SHOTGUN", "M16", "ROCKET", "GRENADE", "HARPOON"),
        )

        fun parse(row: String): InvItem? {
            val p = row.split('|')
            if (p.size < 5) return null
            return InvItem(
                p[0].toIntOrNull() ?: return null, p[1].toIntOrNull() ?: return null, p[2].toIntOrNull() ?: 0, p[3], p[4],
                p.getOrNull(5)?.toIntOrNull() ?: 0, p.getOrNull(6)?.toIntOrNull() ?: 0, p.getOrNull(7)?.toIntOrNull() ?: 0,
            )
        }
    }
}

object InventoryState {
    var items by mutableStateOf<List<InvItem>>(emptyList())
    var levelFile by mutableStateOf("")

    private var levelSince = 0L

    suspend fun poll() {
        while (true) {
            val inLevel = AppState.inGame && StatusState.status?.inLevel == true
            val now = System.currentTimeMillis()
            if (!inLevel) levelSince = 0L else if (levelSince == 0L) levelSince = now
            val settled = inLevel && now - levelSince > SETTLE_MS
            items = if (settled) runCatching { NativeBridge.inventory().mapNotNull(InvItem::parse) }.getOrDefault(emptyList()) else emptyList()
            if (settled) runCatching { NativeBridge.levelFile(ThemeState.runningGame) }.getOrNull()?.let { if (it != levelFile) levelFile = it }
            delay(300)
        }
    }

    private const val SETTLE_MS = 1500L

    fun weapon(game: Int, gunType: Int): InvItem? = items.firstOrNull { it.gunType(game) == gunType && gunType > 0 }

    fun drawOrHolster(game: Int, status: LaraStatus) {
        val item = weapon(game, status.gunType) ?: return
        Feedback.choose()
        if (status.gunStatus == GUN_READY) NativeBridge.holster() else NativeBridge.useItem(item.objectId)
    }

    fun use(item: InvItem, game: Int, status: LaraStatus) {
        val type = item.gunType(game)
        if (type > 0 && type == status.gunType) {
            drawOrHolster(game, status)
            return
        }
        Feedback.choose()
        NativeBridge.useItem(item.objectId)
    }

    const val GUN_READY = 4
}

fun actionLabel(item: InvItem, game: Int, status: LaraStatus): String {
    val type = item.gunType(game)
    return when {
        type > 0 && type == status.gunType -> if (status.gunStatus == InventoryState.GUN_READY) "Holster" else "Draw"
        type > 0 -> "Equip"
        else -> "Use"
    }
}

@Composable
fun InventoryPanel() {
    var category by remember { mutableStateOf(InvCategory.WEAPONS) }
    var selected by remember { mutableStateOf<Int?>(null) }
    val items = InventoryState.items.filterNot { it.isStatsItem }
    val game = ThemeState.activeGame
    val status = StatusState.status

    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(22.dp, Alignment.CenterHorizontally)) {
            InvCategory.entries.forEach { c ->
                Column(
                    Modifier.clickable {
                        if (category != c) Feedback.tick()
                        category = c
                        selected = null
                    }.alpha(if (c == category) 1f else 0.5f),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    GameText(c.label, height = 15.dp, fallback = Classic.heading.copy(fontSize = 15.sp))
                    Box(Modifier.padding(top = 3.dp).width(26.dp).height(2.dp).background(if (c == category) Classic.torch else Color.Transparent))
                }
            }
        }

        if (!AppState.inGame || status == null || !status.inLevel) {
            GameText("Not in a level", height = 16.dp, fallback = Classic.body, modifier = Modifier.padding(8.dp))
            return@Column
        }

        val shown = items.filter { it.category == category }
        if (shown.isEmpty()) GameText("Nothing here", height = 15.dp, fallback = Classic.body, modifier = Modifier.padding(8.dp))
        FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            shown.forEach { item ->
                ItemCard(item, game, status, item.objectId == selected) {
                    Feedback.tick()
                    selected = if (selected == item.objectId) null else item.objectId
                }
            }
        }
    }
}

fun countText(item: InvItem, game: Int, status: LaraStatus): String? {
    val type = item.gunType(game)
    if (type > 0) {
        val a = status.ammo.getOrNull(type) ?: return null
        return if (a < 0) "\u221e" else a.toString()
    }
    return if (item.qty > 1) item.qty.toString() else null
}

@Composable
private fun ItemCard(item: InvItem, game: Int, status: LaraStatus, expanded: Boolean, onClick: () -> Unit) {
    val equipped = item.gunType(game).let { it > 0 && it == status.gunType }
    val shape = RoundedCornerShape(6.dp)
    val frame = Modifier
        .background(Color.Black.copy(alpha = if (expanded) 0.45f else 0.25f), shape)
        .border(if (expanded || equipped) 2.dp else 1.dp, if (expanded) Classic.torch else if (equipped) Classic.bronzeLight else Classic.bronze.copy(alpha = 0.5f), shape)
        .animateContentSize()
    if (!expanded) {
        Column(frame.width(90.dp).clickable(onClick = onClick).padding(6.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Box(Modifier.size(66.dp), contentAlignment = Alignment.Center) {
                val view = modelView(item)
                modelKey(game, item.objectId, item.model, aligned = item.gunName == null)?.let { RotatingModel(it, 66.dp, spin = false, yaw0 = view.yaw, pitch = view.pitch, objectPitch = view.objectPitch) }
                countText(item, game, status)?.let {
                    GameParagraph(it, height = 13.dp, fallback = Classic.body.copy(fontSize = 14.sp, color = Classic.parchment), modifier = Modifier.align(Alignment.BottomEnd))
                }
            }
            GameParagraph(item.title(game), height = 10.dp, fallback = Classic.small.copy(color = Classic.parchment, fontSize = 12.sp))
        }
        return
    }
    Row(
        frame.widthIn(min = 90.dp, max = 340.dp).clickable(onClick = onClick).padding(8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        val view = modelView(item)
        modelKey(game, item.objectId, item.model, aligned = item.gunName == null)?.let { RotatingModel(it, 80.dp, yaw0 = view.yaw, pitch = view.pitch, objectPitch = view.objectPitch) }
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            GameParagraph(item.title(game), height = 19.dp, fallback = Classic.heading)
            countText(item, game, status)?.let { GameParagraph(if (item.gunType(game) > 0) "Ammo $it" else "Quantity $it", height = 11.dp, fallback = Classic.small) }
            when {
                item.usable -> GameButton(actionLabel(item, game, status), enabled = status.health > 0) { InventoryState.use(item, game, status) }
                item.category == InvCategory.KEYS -> {
                    GameButton("Use", enabled = status.health > 0) {
                        Feedback.choose()
                        NativeBridge.chooseItem(item.objectId)
                    }
                    GameParagraph("Stand at the lock or slot, then press Use", height = 11.dp, fallback = Classic.small)
                }
                else -> {}
            }
        }
    }
}
