package com.rowing.telemetry.ui.screens

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.rowing.telemetry.ui.components.ForceCurve
import com.rowing.telemetry.ui.components.NavPanel
import com.rowing.telemetry.ui.components.RowingHorizontalDivider
import com.rowing.telemetry.ui.components.RowingVerticalDivider
import com.rowing.telemetry.ui.components.SingleValDisplay

@Preview(
    showBackground = true,
    device = "spec:orientation=landscape,width=411dp,height=891dp"
)
@Composable
fun DataScreen(
    modifier: Modifier = Modifier.Companion,
    forceCurves: Map<Int, List<Offset>> = emptyMap(),
    user: Int = 0,
    distance: Float = 0.0f,
    speed: Float = 0.0f,
    goToHome: () -> Unit = {},
    isPaused: Boolean = false,
    togglePause: () -> Unit = {},
    onOuting: Boolean = false,
    toggleOutingStatus: () -> Unit = {},
    tareIMU: () -> Unit = {},
    tareSG: () -> Unit = {},
) {
    Row(
        modifier = modifier.fillMaxSize()
    ) {
        ForceCurve(
            forceCurves = forceCurves,
            user = user,
            modifier = Modifier.weight(1f)
        )
        RowingVerticalDivider()
        Column(
            modifier = Modifier.weight(1f)
        ) {
            Row(
                modifier = Modifier.weight(1f).padding(8.dp)
            ) {
                val safeSpeed = if (speed.isFinite()) speed else 0f
                SingleValDisplay("Boat Speed", "%.2f".format(safeSpeed), Modifier.weight(1f))
                RowingVerticalDivider()
                Button(
                    modifier = Modifier
                        .weight(0.5f)
                        .fillMaxHeight()
                        .fillMaxWidth(),
                    onClick = tareIMU,
                    shape = RoundedCornerShape(48.dp),
                    contentPadding = PaddingValues(16.dp)
                ) {
                    Text(
                        text = "Tare IMU",
                        fontSize = 18.sp,
                        lineHeight = 20.sp,
                        textAlign = TextAlign.Center
                    )
                }
            }
            RowingHorizontalDivider()
            Row(
                modifier = Modifier.weight(1f)
            ) {
                SingleValDisplay(
                    name = "Distance(m)",
                    data = "%.1f".format(distance),
                    Modifier.weight(1f)
                )
                RowingVerticalDivider()
                Button(
                    modifier = Modifier
                        .weight(0.5f)
                        .fillMaxHeight()
                        .fillMaxWidth(),
                    onClick = tareSG,
                    shape = androidx.compose.foundation.shape.RoundedCornerShape(48.dp),
                    contentPadding = PaddingValues(16.dp)
                ) {
                    Text(
                        text = "Tare Strain Gauges",
                        fontSize = 18.sp,
                        lineHeight = 20.sp,
                        textAlign = TextAlign.Center
                    )
                }
            }
            RowingHorizontalDivider()
            NavPanel(
                modifier = Modifier.weight(1f),
                goToHome = goToHome,
                isPaused = isPaused,
                togglePause = togglePause,
                onOuting = onOuting,
                toggleOutingStatus = toggleOutingStatus
            )
        }
    }
}