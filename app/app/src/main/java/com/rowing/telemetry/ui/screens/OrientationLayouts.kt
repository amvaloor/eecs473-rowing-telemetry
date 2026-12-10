package com.rowing.telemetry.ui.screens

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.sp
import com.rowing.telemetry.ui.TelemetryUiState
import com.rowing.telemetry.data.history.OutingEntity
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue

@Composable
fun PortraitMode() {
    Box(
        modifier = Modifier.fillMaxSize(),
        contentAlignment = Alignment.Center
    ) {
        Text(
            text = "Please rotate device",
            fontSize = 32.sp
        )
    }
}

@Preview(
    showBackground = true,
    device = "spec:orientation=landscape,width=411dp,height=891dp"
)
@Composable
fun LandscapeMode(
    modifier: Modifier = Modifier.Companion,
    state: TelemetryUiState = TelemetryUiState(),
    outings: List<OutingEntity> = emptyList(),
    toggleMap: () -> Unit = {},
    togglePause: () -> Unit = {},
    toggleOutingStatus: () -> Unit = {},
    onDeleteOuting: (Long) -> Unit = {},
    onSelectUser: (Int) -> Unit = {},
    tareIMU: () -> Unit = {},
    tareSG: () -> Unit = {},
) {
        var screen by rememberSaveable {
            mutableStateOf(NavScreen.HOME)
        }

    BackHandler(enabled = screen != NavScreen.HOME) {
        screen = NavScreen.HOME
    }

        when (screen) {
            NavScreen.HOME -> {
                HomeScreen(
                    navigator = { target -> screen = target },
                    toggleMap = toggleMap,
                    toggleHistory = { screen = NavScreen.HISTORY },
                    setUser = onSelectUser,
                )
            }
            NavScreen.ROWER -> DataScreen(
                forceCurves = state.forceCurves,
                user = state.user,
                distance = state.distance,
                speed = state.speed,
                goToHome = { screen = NavScreen.HOME },
                isPaused = state.isPaused,
                togglePause = togglePause,
                onOuting = state.onOuting,
                toggleOutingStatus = toggleOutingStatus,
                tareIMU = tareIMU,
                tareSG = tareSG,
            )
            NavScreen.COACH -> DataScreen(
                forceCurves = state.forceCurves,
                user = state.user,
                distance = state.distance,
                speed = state.speed,
                goToHome = { screen = NavScreen.HOME },
                isPaused = state.isPaused,
                togglePause = togglePause,
                onOuting = state.onOuting,
                toggleOutingStatus = toggleOutingStatus,
                tareIMU = tareIMU,
                tareSG = tareSG,
            )
            NavScreen.HISTORY -> HistoryScreen(
                outings = outings,
                onDeleteOuting = onDeleteOuting,
                onBackToHome = { screen = NavScreen.HOME },
                modifier = modifier
            )
        }
}