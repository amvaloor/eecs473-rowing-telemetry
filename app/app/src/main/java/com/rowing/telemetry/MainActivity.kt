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
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.isActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import androidx.compose.runtime.collectAsState
import java.net.InetAddress
import androidx.lifecycle.viewmodel.compose.viewModel
import android.util.Log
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
import kotlinx.coroutines.flow.update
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
import androidx.lifecycle.ViewModelProvider
import com.rowing.telemetry.data.history.OutingDAO
import com.rowing.telemetry.data.history.OutingEntity
import com.rowing.telemetry.data.history.OutingMetricsCalculator
import com.rowing.telemetry.data.history.OutingSampleEntity
import com.rowing.telemetry.data.history.RowingDatabase
import com.rowing.telemetry.HistoryScreen
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.stateIn

data class TelemetryUiState(
    val forceCurveData: List<Offset> = emptyList(),
    val distance: Float = 0f,
    val speed: Float = 0f,
    val isPaused: Boolean = false,
    val onOuting: Boolean = false,
    val boatPosition: GeoPoint? = null,
    val phonePosition: GeoPoint? = null,
    val outingPath: List<GeoPoint> = emptyList(),
    val user: Int = 0, // 0 for coach, else rower number
)
enum class TelemetryChannel {
    USB,
    WIFI
}
class TelemetryViewModel(
    private val outingDao: OutingDAO
) : ViewModel() {
    private val state = MutableStateFlow(TelemetryUiState())
    val readOnlyState = state.asStateFlow()

    private val recordingLock = Any()
    private val recordingSamples = mutableListOf<OutingSampleEntity>()
    private var outingStartTimeMillis: Long? = null
    private var outingStartDistanceMeters: Float = 0f

    init {
        startListening()
    }

    fun togglePause() {
        state.update { it.copy(isPaused = !it.isPaused)}
    }

    fun toggleOutingStatus() {
        var stoppedOutingSnapshot: TelemetryUiState? = null

        state.update { current ->
            val startingNewOuting = !current.onOuting
            if (!startingNewOuting && current.onOuting) {
                stoppedOutingSnapshot = current
            }
            current.copy(
                onOuting = startingNewOuting,
                distance = if (startingNewOuting) 0.0f else current.distance,
                outingPath = if (startingNewOuting) emptyList() else current.outingPath
            )
        }

        stoppedOutingSnapshot?.let { stopped ->
            onTelemetrySample(
                onOuting = false,
                timestampMillis = System.currentTimeMillis(),
                force = 0f,
                angle = 0f,
                speedMps = 0f,
                totalDistanceMeters = stopped.distance,
                lat = stopped.boatPosition?.latitude,
                lon = stopped.boatPosition?.longitude
            )
        }
    }

    fun updatePhonePosition(geoPoint: GeoPoint) {
        state.update { it.copy(phonePosition = geoPoint) }
    }

    fun ingestTelemetryJson(jString: String, channel: TelemetryChannel) {
        val current = state.value
        if (current.isPaused) return

        val allowed = if (current.user == 0) {
            channel == TelemetryChannel.USB
        } else {
            channel == TelemetryChannel.WIFI
        }

        if (allowed) {
            parseData(jString)
        }
    }
    
    fun setUser(source: Int) {
        state.update { it.copy(user = source) }
    }

    private fun startListening() {
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val port = 12345
                val socket = DatagramSocket(port)
                val buffer = ByteArray(1024)

                Log.d("UDP", "Socket opened, waiting for packets...")
                while (isActive) {
                    val packet = DatagramPacket(buffer, buffer.size)
                    socket.receive(packet)

                    if (!state.value.isPaused) {
                        val jString = String(packet.data, 0, packet.length)
                        Log.d("UDP", "Received raw packet: $jString")
                        ingestTelemetryJson(jString, TelemetryChannel.WIFI)
                    }
                }
            } catch (e: Exception) {
                e.printStackTrace()
            }
        }
    }

    private fun parseData(jString: String) {
        try {
            val json = JSONObject(jString)
            val force = json.getDouble("force").toFloat()
            val angle = json.getDouble("angle").toFloat()
            val spd = json.getDouble("speed").toFloat()
            val lat = json.getDouble("latitude")
            val lon = json.getDouble("longitude")
            // TODO

            val newPoint = Offset(angle, force)
            val isValidGPS = lat != 0.0 || lon != 0.0
            val newPos = if (isValidGPS) GeoPoint(lat, lon) else null

            state.update { currentState ->
                val updatedForceCurveData = currentState.forceCurveData.toMutableList()
                if (updatedForceCurveData.isNotEmpty() && angle < updatedForceCurveData.last().x) {
                    updatedForceCurveData.clear()
                }
                updatedForceCurveData.add(newPoint)
                if (updatedForceCurveData.size > 1000) updatedForceCurveData.removeAt(0)

                val lastPoint = currentState.outingPath.lastOrNull()
                val updatedOutingPath = if (
                    newPos != null &&
                    currentState.onOuting &&
                    !currentState.isPaused &&
                    (lastPoint == null || lastPoint.distanceToAsDouble(newPos) >= 3.0)
                ) {
                    currentState.outingPath + newPos
                } else {
                    currentState.outingPath
                }

                var dist = currentState.distance
                if (
                    newPos != null &&
                    currentState.onOuting &&
                    !currentState.isPaused &&
                    lastPoint != null &&
                    (lastPoint.distanceToAsDouble(newPos) >= 3.0)
                ) {
                    dist += lastPoint.distanceToAsDouble(newPos).toFloat()
                }

                currentState.copy(
                    forceCurveData = updatedForceCurveData,
                    distance = dist,
                    speed = spd,
                    boatPosition = newPos ?: currentState.boatPosition,
                    outingPath = updatedOutingPath,
                )
            }

            val latest = state.value
            onTelemetrySample(
                onOuting = latest.onOuting && !latest.isPaused,
                timestampMillis = System.currentTimeMillis(),
                force = force,
                angle = angle,
                speedMps = spd,
                totalDistanceMeters = latest.distance,
                lat = newPos?.latitude,
                lon = newPos?.longitude
            )
        } catch (e: Exception) {
            Log.e("UDP", "Failed to parse JSON", e)
            e.printStackTrace()
        }
    }


    val outings: StateFlow<List<OutingEntity>> = outingDao.observeOutings()
        .stateIn(
            scope = viewModelScope,
            started = SharingStarted.WhileSubscribed(5_000),
            initialValue = emptyList()
        )

    fun onTelemetrySample(
        onOuting: Boolean,
        timestampMillis: Long,
        force: Float,
        angle: Float,
        speedMps: Float,
        totalDistanceMeters: Float,
        lat: Double?,
        lon: Double?
    ) {
        var completedBatch: Triple<Long, Long, List<OutingSampleEntity>>? = null
        var finalDistance = 0f

        synchronized(recordingLock) {
            if (onOuting) {
                if (outingStartTimeMillis == null) {
                    outingStartTimeMillis = timestampMillis
                    outingStartDistanceMeters = totalDistanceMeters
                    recordingSamples.clear()
                }
                recordingSamples.add(
                    OutingSampleEntity(
                        outingId = 0L,
                        timestampMillis = timestampMillis,
                        force = force,
                        angle = angle,
                        speedMps = speedMps,
                        distanceMeters = totalDistanceMeters,
                        lat = lat,
                        lon = lon
                    )
                )
            } else if (outingStartTimeMillis != null) {
                val startMs = outingStartTimeMillis!!
                val endMs = timestampMillis.coerceAtLeast(startMs)
                finalDistance = (totalDistanceMeters - outingStartDistanceMeters).coerceAtLeast(0f)
                completedBatch = Triple(startMs, endMs, recordingSamples.toList())
                outingStartTimeMillis = null
                outingStartDistanceMeters = 0f
                recordingSamples.clear()
            }
        }

        completedBatch?.let { (startMs, endMs, samplesSnapshot) ->
            viewModelScope.launch(Dispatchers.IO) {
                val metrics = OutingMetricsCalculator.calculate(
                    samples = samplesSnapshot,
                    startTimeMillis = startMs,
                    endTimeMillis = endMs,
                    totalDistanceMeters = finalDistance
                )
                val outing = OutingEntity(
                    startTimeMillis = startMs,
                    endTimeMillis = endMs,
                    durationMillis = metrics.durationMillis,
                    distanceMeters = metrics.distanceMeters,
                    peakForce = metrics.peakForce,
                    avgSplitSecPer500m = metrics.avgSplitSecPer500m,
                    avgSPM = metrics.avgSPM,
                    avgCatchAngle = metrics.avgCatchAngle,
                    avgReleaseAngle = metrics.avgReleaseAngle
                )
                outingDao.insertOutingWithSamples(outing, samplesSnapshot)
            }
        }
    }

    fun deleteOuting(outingId: Long) {
        viewModelScope.launch(Dispatchers.IO) {
            outingDao.deleteOutingById(outingId)
        }
    }
}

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
                onDeleteOuting = view::deleteOuting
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
enum class NavScreen { HOME, ROWER, COACH, HISTORY }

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
) {
        var screen by rememberSaveable() {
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
                    toggleHistory = { screen = NavScreen.HISTORY }
                )
            }
            NavScreen.ROWER -> DataScreen(
                forceAngleData = state.forceCurveData,
                distance = state.distance,
                speed = state.speed,
                goToHome = { screen = NavScreen.HOME },
                isPaused = state.isPaused,
                togglePause = togglePause,
                onOuting = state.onOuting,
                toggleOutingStatus = toggleOutingStatus
            ) // TODO
            NavScreen.COACH -> DataScreen(
                forceAngleData = state.forceCurveData,
                distance = state.distance,
                speed = state.speed,
                goToHome = { screen = NavScreen.HOME },
                isPaused = state.isPaused,
                togglePause = togglePause,
                onOuting = state.onOuting,
                toggleOutingStatus = toggleOutingStatus
            ) // TODO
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
    toggleHistory: () -> Unit = {}
) {
    Column(
        modifier = Modifier.fillMaxSize()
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
                        navigator(NavScreen.ROWER)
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
    forceAngleData: List<Offset> = emptyList(),
    distance: Float = 0.0f,
    speed: Float = 0.0f,
    goToHome: () -> Unit = {},
    isPaused: Boolean = false,
    togglePause: () -> Unit = {},
    onOuting: Boolean = false,
    toggleOutingStatus: () -> Unit = {}
) {
    Row(
        modifier = modifier.fillMaxSize()
    ) {
        //ForceCurve(rowers)
        ForceCurve(
            forceAngleData = forceAngleData,
            modifier = Modifier.weight(1f)
        )
        RowingVerticalDivider()
        Column(
            modifier = Modifier.weight(1f)
        ) {
            SingleValDisplay("Boat Speed", speed.toString(), Modifier.weight(1f))
            RowingHorizontalDivider()
            SingleValDisplay(name = "Distance(m)", data = distance.toString(), Modifier.weight(1f))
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

@Composable
fun ForceCurve(
    forceAngleData: List<Offset>,
    modifier: Modifier = Modifier
) {
    val path = remember { Path() }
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

        // if (telemetryData.size < 2) return@Canvas
        updateSingleCurve(
            data = forceAngleData,
            path = path,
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
        modifier = Modifier
            .fillMaxWidth()
            .padding(16.dp),
        thickness = 2.dp,
        color = Color.Gray
    )
}

@Composable
fun RowingVerticalDivider(modifier: Modifier = Modifier) {
    VerticalDivider(
        modifier = Modifier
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

fun zeroAngle() {
    val port = 12345 // TODO
    val ip = "192.168.4.1"

    val message = "T"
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