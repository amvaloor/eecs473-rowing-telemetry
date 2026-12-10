package com.rowing.telemetry

import android.content.res.Configuration
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.rowing.telemetry.ui.theme.RowingTelemetryTheme
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.lifecycle.ViewModel
import java.net.DatagramPacket
import java.net.DatagramSocket
import androidx.compose.runtime.collectAsState
import java.net.InetAddress
import androidx.lifecycle.viewmodel.compose.viewModel
import android.view.WindowManager
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.material.icons.filled.Map
import androidx.compose.runtime.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import org.osmdroid.tileprovider.tilesource.TileSourceFactory
import org.osmdroid.util.GeoPoint
import org.osmdroid.views.MapView
import org.osmdroid.views.overlay.Marker
import android.Manifest
import android.content.pm.PackageManager
import android.os.Looper
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.LaunchedEffect
import com.google.android.gms.location.LocationCallback
import com.google.android.gms.location.LocationRequest
import com.google.android.gms.location.LocationResult
import com.google.android.gms.location.LocationServices
import com.google.android.gms.location.Priority
import android.graphics.Color as AndroidColor
import android.graphics.Paint
import org.osmdroid.views.overlay.Polyline
import android.view.MotionEvent
import androidx.compose.material.icons.filled.LocationSearching
import androidx.compose.material.icons.filled.MyLocation
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.MaterialTheme
import android.annotation.SuppressLint
import org.osmdroid.util.TileSystem
import androidx.activity.compose.BackHandler
import androidx.compose.material.icons.filled.History
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.TextButton
import androidx.lifecycle.ViewModelProvider
import com.rowing.telemetry.data.history.OutingEntity
import com.rowing.telemetry.data.history.RowingDatabase


class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        org.osmdroid.config.Configuration.getInstance().userAgentValue = packageName

        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        enableEdgeToEdge()
        setContent {
            RowingTelemetryTheme {
                Scaffold(modifier = Modifier.fillMaxSize()) { innerPadding ->
                    MainApp(
                        modifier = Modifier.padding(innerPadding)
                    )
                }
            }
        }
    }
}


@Composable
fun MainApp(modifier: Modifier = Modifier) {
    val config = LocalConfiguration.current
    val isLandscape = config.orientation == Configuration.ORIENTATION_LANDSCAPE
    var isMap by rememberSaveable { mutableStateOf(false) }

    val context = LocalContext.current
    val outingDao = remember {
        RowingDatabase.getInstance(context.applicationContext).outingDao()
    }
    val view: TelemetryViewModel = viewModel(
        factory = object : ViewModelProvider.Factory {
            @Suppress("UNCHECKED_CAST")
            override fun <T : ViewModel> create(modelClass : Class<T>): T {
                return TelemetryViewModel(outingDao) as T
            }
        }
    )

    val coroutineScope = rememberCoroutineScope()
    DisposableEffect(context, view) {
        val serialReader = UsbSerialTelemetryReader(
            context = context,
            scope = coroutineScope,
            baudRate = 115200,
            onJsonLine = { line ->
                view.ingestTelemetryJson(line, TelemetryChannel.USB)
            }
        )
        serialReader.start()
        onDispose {
            serialReader.stop()
        }
    }

    val state by view.readOnlyState.collectAsState()
    val outings by view.outings.collectAsState()

    PhoneLocationTracker(
        onOuting = state.onOuting,
        onLocationUpdate = view::updatePhonePosition
    )

    val activePosition = if (state.onOuting) state.boatPosition else state.phonePosition

    BackHandler(enabled = isMap) {
        isMap = false
    }

    if (isMap) {
        MapMode(
            modifier = modifier,
            position = activePosition,
            onOuting = state.onOuting,
            outingPath = state.outingPath,
            toggleMap = { isMap = false }
        )
    } else {
        if (isLandscape) {
            LandscapeMode(
                modifier = modifier,
                state = state,
                outings = outings,
                toggleMap = { isMap = true },
                togglePause = view::togglePause,
                toggleOutingStatus = view::toggleOutingStatus,
                onDeleteOuting = view::deleteOuting,
                onSelectUser = view::setUser,
                tareIMU = {
                    view.sendMessage(context, "T")
                },
                tareSG = {
                    view.sendMessage(context, "S")
                },
            )
        } else {
            PortraitMode()
        }
    }
}

@SuppressLint("MissingPermission")
@Composable
fun PhoneLocationTracker(
    onOuting: Boolean,
    onLocationUpdate: (GeoPoint) -> Unit
) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current

    var hasPermission by remember {
        mutableStateOf(
            ContextCompat.checkSelfPermission(
                context, Manifest.permission.ACCESS_FINE_LOCATION
            ) == PackageManager.PERMISSION_GRANTED ||
                    ContextCompat.checkSelfPermission(
                        context, Manifest.permission.ACCESS_COARSE_LOCATION
                    ) == PackageManager.PERMISSION_GRANTED
        )
    }

    val permissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestMultiplePermissions()
    ) { permissions ->
        hasPermission = permissions[Manifest.permission.ACCESS_FINE_LOCATION] == true ||
                permissions[Manifest.permission.ACCESS_COARSE_LOCATION] == true
    }

    // Ask for permission once on launch if not already granted
    LaunchedEffect(Unit) {
        if (!hasPermission) {
            permissionLauncher.launch(
                arrayOf(
                    Manifest.permission.ACCESS_FINE_LOCATION,
                    Manifest.permission.ACCESS_COARSE_LOCATION
                )
            )
        }
    }

    // Start/stop GPS updates based on permission, outing state, and app lifecycle
    DisposableEffect(hasPermission, onOuting, lifecycleOwner) {
        if (!hasPermission || onOuting) {
            return@DisposableEffect onDispose {}
        }

        val fusedClient = LocationServices.getFusedLocationProviderClient(context)
        val locationRequest = LocationRequest.Builder(
            Priority.PRIORITY_HIGH_ACCURACY,
            3000L // Update every 3 seconds
        ).setMinUpdateDistanceMeters(2f).build()

        val locationCallback = object : LocationCallback() {
            override fun onLocationResult(result: LocationResult) {
                result.lastLocation?.let { loc ->
                    onLocationUpdate(GeoPoint(loc.latitude, loc.longitude))
                }
            }
        }

        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_RESUME -> {
                    fusedClient.requestLocationUpdates(
                        locationRequest,
                        locationCallback,
                        Looper.getMainLooper()
                    )
                }
                Lifecycle.Event.ON_PAUSE -> {
                    fusedClient.removeLocationUpdates(locationCallback)
                }
                else -> {}
            }
        }

        lifecycleOwner.lifecycle.addObserver(observer)

        if (lifecycleOwner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) {
            fusedClient.requestLocationUpdates(
                locationRequest,
                locationCallback,
                Looper.getMainLooper()
            )
        }

        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            fusedClient.removeLocationUpdates(locationCallback)
        }
    }
}

@SuppressLint("ClickableViewAccessibility")
@Composable
fun MapMode(
    modifier: Modifier = Modifier,
    position: GeoPoint? = null,
    onOuting: Boolean = false,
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
                    minZoomLevel = kotlin.math.log2(maxDimension / TileSystem.getTileSize())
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
            outlinePaint.color = AndroidColor.RED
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
                        if (onOuting) R.drawable.ic_navigation else R.drawable.ic_smartphone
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
    modifier: Modifier = Modifier,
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

@Composable
fun HomeScreen(
    modifier: Modifier = Modifier,
    navigator: (NavScreen) -> Unit,
    toggleMap: () -> Unit = {},
    toggleHistory: () -> Unit = {},
    setUser: (Int) -> Unit = {}
) {
    var showRowerDialog by rememberSaveable { mutableStateOf(false) }

    if (showRowerDialog) {
        AlertDialog(
            onDismissRequest = { showRowerDialog = false },
            title = { Text("Select Rower Number") },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (row in 0..1) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            for (col in 1..4) {
                                val seat = row * 4 + col
                                Button(
                                    onClick = {
                                        setUser(seat)
                                        showRowerDialog = false
                                        navigator(NavScreen.ROWER)
                                    },
                                    modifier = Modifier.weight(1f)
                                ) {
                                    Text(text = "$seat", fontSize = 20.sp)
                                }
                            }
                        }
                    }
                }
            },
            confirmButton = {},
            dismissButton = {
                TextButton(onClick = { showRowerDialog = false }) {
                    Text("Cancel")
                }
            }
        )
    }

    Column(
        modifier = modifier.fillMaxSize()
    ) {
        Box(
            modifier = Modifier.fillMaxWidth(),
            contentAlignment = Alignment.TopCenter
        ) {
            Text(
                text = "Choose Option",
                fontSize = 48.sp
            )
        }
        Row(
            modifier = Modifier
                .padding(horizontal = 24.dp, vertical = 20.dp)
                .fillMaxWidth()
                .weight(1f),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            Column (
                modifier = Modifier
                    .weight(1f)
                    .fillMaxHeight(),
                verticalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                Button(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .fillMaxWidth(),
                    onClick = {
                        showRowerDialog = true
                    },
                    shape = RoundedCornerShape(48.dp),
                    contentPadding = PaddingValues(16.dp)
                ) {
                    Text(
                        text = "I am a rower",
                        fontSize = 48.sp,
                        lineHeight = 50.sp,
                        textAlign = TextAlign.Center
                    )
                }
                Button(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .fillMaxWidth(),
                    onClick = {
                        setUser(0)
                        navigator(NavScreen.COACH)
                    },
                    shape = RoundedCornerShape(48.dp),
                    contentPadding = PaddingValues(16.dp)
                ) {
                    Text(
                        text = "I am a coach",
                        fontSize = 48.sp,
                        lineHeight = 50.sp,
                        textAlign = TextAlign.Center
                    )
                }
            }
            RowingVerticalDivider()
            IconButton(
                onClick = toggleMap,
                modifier = Modifier
                    .weight(0.5f)
                    .fillMaxHeight(),
                shape = RoundedCornerShape(48.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.Map,
                    contentDescription = "Open Map",
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(12.dp)
                )
            }
            RowingVerticalDivider()
            IconButton(
                onClick = toggleHistory,
                modifier = Modifier
                    .weight(0.5f)
                    .fillMaxHeight(),
                shape = RoundedCornerShape(48.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.History,
                    contentDescription = "Open History",
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(12.dp)
                )
            }
        }
    }
}

@Preview(
    showBackground = true,
    device = "spec:orientation=landscape,width=411dp,height=891dp"
)
@Composable
fun DataScreen(
    modifier: Modifier = Modifier,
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
            Row (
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
                    shape = RoundedCornerShape(48.dp),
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
    modifier: Modifier = Modifier,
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

@Composable
fun RowingHorizontalDivider(modifier: Modifier = Modifier) {
    HorizontalDivider(
        modifier = modifier
            .fillMaxWidth()
            .padding(16.dp),
        thickness = 2.dp,
        color = Color.Gray
    )
}

@Composable
fun RowingVerticalDivider(modifier: Modifier = Modifier) {
    VerticalDivider(
        modifier = modifier
            .fillMaxHeight()
            .padding(16.dp),
        thickness = 2.dp,
        color = Color.Gray
    )
}

@Composable
fun SingleValDisplay(
    name: String,
    data: String,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.Center
    ) {
        Text(
            text = name,
            fontSize = 20.sp
        )
        Text(
            text = data,
            fontSize = 36.sp,
            modifier = Modifier.align(Alignment.CenterHorizontally)
        )
    }
}

@Composable
fun NavPanel(
    modifier: Modifier = Modifier,
    goToHome: () -> Unit,
    isPaused: Boolean = false,
    togglePause: () -> Unit = {},
    onOuting: Boolean = false,
    toggleOutingStatus: () -> Unit = {}
) {
    Row(
        modifier = modifier.padding(horizontal = 8.dp, vertical = 8.dp)
    ) {
        Button(
            onClick = toggleOutingStatus,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight(),
            shape = RoundedCornerShape(48.dp),
        ) {
            Text(
                text = if (onOuting) "End Outing" else "Start Outing",
                fontSize = 18.sp,
                lineHeight = 20.sp,
                textAlign = TextAlign.Center
            )
        }
        RowingVerticalDivider()
        IconButton(
            onClick = togglePause,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight(),
            shape = RoundedCornerShape(48.dp)
        ) {
            Icon(
                imageVector = if (isPaused) Icons.Default.PlayArrow else Icons.Default.Pause,
                contentDescription = if (isPaused) "Play Button" else "Pause Button",
                modifier = Modifier.fillMaxSize()
            )
        }
        RowingVerticalDivider()
        Button(
            onClick = goToHome,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight(),
            shape = RoundedCornerShape(48.dp)
        ) {
            Text(
                text = "Back",
                fontSize = 18.sp,
                lineHeight = 20.sp,
                textAlign = TextAlign.Center
            )
        }
    }
}

fun sendMessage(
    message: String
) {
    val port = 12345 // TODO
    val ip = "192.168.4.1"

    val data = message.toByteArray()
    val packet = DatagramPacket(
        data,
        data.size,
        InetAddress.getByName(ip),
        port
    )

    val sock = DatagramSocket()
    sock.send(packet)
    sock.close()
}