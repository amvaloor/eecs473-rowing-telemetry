package com.rowing.telemetry.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

val rowerColors = listOf(
    Color.Blue,
    Color.Red,
    Color.Yellow,
    Color.Green,
    Color.Cyan,
    Color.Magenta,
    Color.LightGray,
    Color.DarkGray,
)

@Composable
fun ForceCurve(
    modifier: Modifier = Modifier.Companion,
    forceCurves: Map<Int, List<Offset>> = emptyMap(),
    user: Int,
) {
    val path = remember { Path() }
    Box(
        modifier = modifier.fillMaxSize()
    ) {
        Canvas(
            modifier = modifier.fillMaxSize()
        ) {
            val canvasWidth = size.width
            val canvasHeight = size.height

            val strokeWidth = 2.dp.toPx()
            val adjustment = canvasHeight / 10f

            // x-axis
            drawLine(
                color = Color.Gray,
                start = Offset(adjustment, canvasHeight - adjustment),
                end = Offset(canvasWidth - adjustment, canvasHeight - adjustment),
                strokeWidth = strokeWidth
            )

            // y-axis
            drawLine(
                color = Color.Gray,
                start = Offset(x = adjustment, y = adjustment),
                end = Offset(x = adjustment, y = canvasHeight - adjustment),
                strokeWidth = strokeWidth
            )

            if (user == 0) {
                // coach
                forceCurves
                    .entries
                    .sortedBy { it.key }
                    .forEach { (rowerNum, curveData) ->
                        val curveColor =
                            rowerColors[(rowerNum - 1).coerceAtLeast(0) % rowerColors.size]
                        updateSingleCurve(
                            data = curveData,
                            path = path,
                            color = curveColor,
                            canvasWidth = canvasWidth,
                            canvasHeight = canvasHeight,
                            maxX = 40f,
                            minX = -70f,
                            maxY = 500f,
                            minY = 0f,
                            adjustment = adjustment
                        )
                    }
            } else {
                // rower
                val curveColor = rowerColors[(user - 1).coerceAtLeast(0) % rowerColors.size]
                updateSingleCurve(
                    data = forceCurves[user].orEmpty(),
                    path = path,
                    color = curveColor,
                    canvasWidth = canvasWidth,
                    canvasHeight = canvasHeight,
                    maxX = 40f,
                    minX = -70f,
                    maxY = 500f,
                    minY = 0f,
                    adjustment = adjustment
                )
            }
        }

        if (user == 0 && forceCurves.isNotEmpty()) {
            Row(
                modifier = Modifier
                    .padding(12.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                forceCurves.keys.sorted().forEach { rowerNum ->
                    val color = rowerColors[(rowerNum - 1).coerceAtLeast(0) % rowerColors.size]
                    Text(
                        text = "R$rowerNum",
                        color = color,
                        fontSize = 14.sp
                    )
                }
            }
        }
    }
}

fun DrawScope.updateSingleCurve(
    data: List<Offset> = emptyList(),
    path: Path,
    color: Color = Color.Blue,
    canvasWidth: Float = 100f,
    canvasHeight: Float = 100f,
    maxX: Float = 1000f,
    maxY: Float = 1000f,
    minX: Float = 0f,
    minY: Float = 0f,
    adjustment: Float
) {
    path.reset()
    if (data.size < 2) return

    val graphWidth = canvasWidth - (adjustment * 2)
    val graphHeight = canvasHeight - (adjustment * 2)

    val xRange = (maxX - minX).takeIf { it != 0f } ?: 1f
    val yRange = (maxY - minY).takeIf { it != 0f } ?: 1f

    data.forEachIndexed { index, point ->
        val xNorm = ((point.x - minX) / xRange).coerceIn(0f, 1f)
        val yNorm = ((point.y - minY) / yRange).coerceIn(0f, 1f)

        val x = adjustment + xNorm * graphWidth
        val y = (canvasHeight - adjustment) - (yNorm * graphHeight)

        if (index == 0) {
            path.moveTo(x, y)
        } else {
            path.lineTo(x, y)
        }
    }

    drawPath(
        path = path,
        color = color,
        style = Stroke(width = 3.dp.toPx())
    )
}