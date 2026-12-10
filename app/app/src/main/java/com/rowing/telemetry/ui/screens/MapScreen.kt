package com.rowing.telemetry.ui.screens

import android.annotation.SuppressLint
import android.graphics.Color
import android.graphics.Paint
import android.view.MotionEvent
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.LocationSearching
import androidx.compose.material.icons.filled.MyLocation
import androidx.compose.material3.Button
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.rowing.telemetry.R
import org.osmdroid.tileprovider.tilesource.TileSourceFactory
import org.osmdroid.util.GeoPoint
import org.osmdroid.util.TileSystem
import org.osmdroid.views.MapView
import org.osmdroid.views.overlay.Marker
import org.osmdroid.views.overlay.Polyline
import kotlin.math.log2
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue

@SuppressLint("ClickableViewAccessibility")
@Composable
fun MapMode(
    modifier: Modifier = Modifier.Companion,
    position: GeoPoint? = null,
    onOuting: Boolean = false,
    showingBoat: Boolean = onOuting,
    outingPath: List<GeoPoint> = emptyList(),
    toggleMap: () -> Unit = {},
) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current

    var hasInitialCenter by remember { mutableStateOf(position != null) }
    var isAutoFollowing by remember { mutableStateOf(true) }

    val mapView = remember {
        MapView(context).apply {
            setTileSource(TileSourceFactory.MAPNIK)
            setMultiTouchControls(true)

            setVerticalMapRepetitionEnabled(false)
            setHorizontalMapRepetitionEnabled(false)

            val tileSystem = MapView.getTileSystem()
            setScrollableAreaLimitLatitude(tileSystem.maxLatitude, tileSystem.minLatitude, 0)
            setScrollableAreaLimitLongitude(tileSystem.minLongitude, tileSystem.maxLongitude, 0)

            post {
                if (width > 0 && height > 0) {
                    val maxDimension = maxOf(width, height).toDouble()
                    minZoomLevel = log2(maxDimension / TileSystem.getTileSize())
                }
            }

            controller.setZoom(15.0)
            position?.let { controller.setCenter(it) }
            setOnTouchListener { _, event ->
                if (event.action == MotionEvent.ACTION_MOVE) {
                    isAutoFollowing = false
                }
                false
            }
        }
    }

    val pathOverlay = remember {
        Polyline().apply {
            outlinePaint.color = Color.RED
            outlinePaint.strokeWidth = 10f
            outlinePaint.strokeCap = Paint.Cap.ROUND
            outlinePaint.strokeJoin = Paint.Join.ROUND
            mapView.overlays.add(this)
        }
    }

    val marker = remember {
        Marker(mapView).apply {
            setAnchor(Marker.ANCHOR_CENTER, Marker.ANCHOR_CENTER)
            mapView.overlays.add(this)
        }
    }

    DisposableEffect(lifecycleOwner, mapView) {
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_RESUME -> mapView.onResume()
                Lifecycle.Event.ON_PAUSE -> mapView.onPause()
                else -> {}
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            mapView.onDetach()
        }
    }

    Box(modifier = modifier.fillMaxSize()) {
        AndroidView(
            factory = { mapView },
            modifier = Modifier.fillMaxSize(),
            update = { map ->
                // Toggle online tile fetching vs. offline cached mode
                map.setUseDataConnection(!onOuting)

                pathOverlay.setPoints(outingPath)

                if (position != null) {
                    if (!hasInitialCenter) {
                        map.controller.setCenter(position)
                        hasInitialCenter = true
                    } else if (isAutoFollowing) {
                        map.controller.animateTo(position)
                    }

                    marker.isEnabled = true
                    marker.position = position

                    val iconRes =
                        if (showingBoat) R.drawable.ic_navigation else R.drawable.ic_smartphone
                    marker.icon = ContextCompat.getDrawable(context, iconRes)
                } else {
                    marker.isEnabled = false
                }

                map.invalidate()
            }
        )

        Button(
            onClick = toggleMap,
            modifier = Modifier
                .align(Alignment.TopEnd)
                .padding(16.dp)
        ) {
            Text("Exit Map")
        }

        FloatingActionButton(
            onClick = {
                if (position != null) {
                    isAutoFollowing = true
                    mapView.controller.animateTo(position)
                }
            },
            modifier = Modifier
                .align(Alignment.BottomEnd)
                .padding(16.dp),
            containerColor = if (isAutoFollowing) {
                MaterialTheme.colorScheme.primaryContainer
            } else {
                MaterialTheme.colorScheme.surface
            }
        ) {
            Icon(
                imageVector = if (isAutoFollowing) {
                    Icons.Default.MyLocation
                } else {
                    Icons.Default.LocationSearching
                },
                contentDescription = "Center on position"
            )
        }
    }
}