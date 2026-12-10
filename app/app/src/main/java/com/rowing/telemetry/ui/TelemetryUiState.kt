package com.rowing.telemetry.ui

import androidx.compose.ui.geometry.Offset
import org.osmdroid.util.GeoPoint

data class TelemetryUiState(
    val distance: Float = 0f,
    val speed: Float = 0f,
    val isPaused: Boolean = false,
    val onOuting: Boolean = false,
    val boatPosition: GeoPoint? = null,
    val phonePosition: GeoPoint? = null,
    val outingPath: List<GeoPoint> = emptyList(),
    val user: Int = 0, // 0 for coach, else rower number
    val forceCurves: Map<Int, List<Offset>> = emptyMap(),
)