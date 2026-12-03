package dev.thorraider.tr123.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

@Composable
fun GameButton(
    label: String,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    textHeight: Dp = 18.dp,
    onClick: () -> Unit,
) {
    val interaction = remember { MutableInteractionSource() }
    val focused by interaction.collectIsFocusedAsState()
    val shape = CutCornerShape(7.dp)
    val glow = focused && enabled
    Box(
        modifier
            .alpha(if (enabled) 1f else 0.4f)
            .background(
                Brush.verticalGradient(
                    if (glow) listOf(Classic.bronze.copy(alpha = 0.55f), Classic.stoneDark.copy(alpha = 0.9f))
                    else listOf(Classic.stone.copy(alpha = 0.85f), Classic.stoneDark.copy(alpha = 0.95f)),
                ),
                shape,
            )
            .border(if (glow) 2.dp else 1.dp, if (glow) Classic.torch else Classic.bronze, shape)
            .clickable(interactionSource = interaction, indication = null, enabled = enabled, onClick = onClick)
            .padding(horizontal = 18.dp, vertical = 9.dp),
        contentAlignment = Alignment.Center,
    ) {
        GameText(label, height = textHeight, fallback = Classic.heading.copy(fontSize = 17.sp))
    }
}
