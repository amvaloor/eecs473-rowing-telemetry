package com.rowing.telemetry.ui

import android.content.Context
import android.net.NetworkCapabilities
import android.util.Log
import androidx.compose.ui.geometry.Offset
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.rowing.telemetry.data.history.OutingDAO
import com.rowing.telemetry.data.history.OutingEntity
import com.rowing.telemetry.data.history.OutingMetricsCalculator
import com.rowing.telemetry.data.history.OutingSampleEntity
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.json.JSONObject
import org.osmdroid.util.GeoPoint
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import android.net.ConnectivityManager
import com.rowing.telemetry.data.telemetry.StrokeDetector
import com.rowing.telemetry.data.telemetry.StrokeSegmenter
import com.rowing.telemetry.data.telemetry.TelemetryChannel
import kotlin.collections.iterator

class TelemetryViewModel(
    private val outingDao: OutingDAO
) : ViewModel() {
    private val state = MutableStateFlow(TelemetryUiState())
    val readOnlyState = state.asStateFlow()

    private val recordingLock = Any()
    private val recordingSamples = mutableListOf<OutingSampleEntity>()
    private var outingStartTimeMillis: Long? = null
    private var outingStartDistanceMeters: Float = 0f
    private var lastGpsPoint: GeoPoint? = null
    private var lastGpsMilis: Long? = null

    // Per-rower drive/recovery detection for the live force curves.
    private val strokeSegmenter = StrokeSegmenter()

    // Closed in onCleared() so a new ViewModel can bind the port again
    // (receive() blocks and doesn't notice coroutine cancellation).
    @Volatile
    private var udpSocket: DatagramSocket? = null

    override fun onCleared() {
        udpSocket?.close()
        udpSocket = null
        super.onCleared()
    }

    init {
        startListening()
    }

    fun togglePause() {
        state.update { it.copy(isPaused = !it.isPaused)}
        lastGpsPoint = null
        lastGpsMilis = null
    }

    fun toggleOutingStatus() {
        var stoppedOutingSnapshot: TelemetryUiState? = null

        state.update { current ->
            val startingNewOuting = !current.onOuting
            if (!startingNewOuting) {
                stoppedOutingSnapshot = current
            }
            current.copy(
                onOuting = startingNewOuting,
                distance = if (startingNewOuting) 0.0f else current.distance,
                // Forget the last outing's fix so the map uses the phone until
                // the central reports a fresh one.
                boatPosition = if (startingNewOuting) null else current.boatPosition,
                outingPath = if (startingNewOuting) emptyList() else current.outingPath
            )
        }

        lastGpsPoint = null
        lastGpsMilis = null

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
        state.update { current ->
            current.copy(
                user = source,
                forceCurves = emptyMap()
            )
        }
        strokeSegmenter.reset()
    }

    private fun startListening() {
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val port = 12345
                val socket = DatagramSocket(null).apply {
                    reuseAddress = true
                    bind(java.net.InetSocketAddress(port))
                }
                udpSocket = socket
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

            val now = System.currentTimeMillis()

            // per boat
            val lat = json.optDouble("latitude", Double.NaN)
            val lon = json.optDouble("longitude", Double.NaN)

            // per rower
            val rowers = json.optJSONObject("rowers")
            val parsedRowers = mutableMapOf<Int, Offset>()
            if (rowers != null) {
                val keys = rowers.keys()
                while (keys.hasNext()) {
                    val key = keys.next()
                    val rowerNum = key.removePrefix("r").toIntOrNull() ?: continue
                    val rowerData = rowers.optJSONObject(key) ?: continue
                    val force = rowerData.getDouble("force").toFloat()
                    val angle = rowerData.getDouble("angle").toFloat()
                    parsedRowers[rowerNum] = Offset(angle, force)
                }
            }

            // Missing fields come back as NaN; 0,0 means the central has no fix yet.
            val isValidGPS = !lat.isNaN() && !lon.isNaN() && (lat != 0.0 || lon != 0.0)
            val newPos = if (isValidGPS) GeoPoint(lat, lon) else null

            var estimatedSpeed = state.value.speed
            if (newPos != null) {
                val lastPos = lastGpsPoint
                val lastTime = lastGpsMilis
                if (lastPos == null || lastTime == null) {
                    // First fix: remember it so the next one can give a speed.
                    lastGpsPoint = newPos
                    lastGpsMilis = now
                } else {
                    val secDiff = (now - lastTime) / 1000.0
                    if (secDiff >= 0.5) {
                        val metersDiff = lastPos.distanceToAsDouble(newPos)
                        val rawSpeed = if (metersDiff >= 0.5) {
                            (metersDiff / secDiff).coerceAtMost(100.0).toFloat()
                        } else {
                            0f
                        }
                        val safePrevSpeed = if (estimatedSpeed.isFinite()) estimatedSpeed else 0f
                        estimatedSpeed = ((0.3 * rawSpeed) + (0.7 * safePrevSpeed)).toFloat()
                        lastGpsPoint = newPos
                        lastGpsMilis = now
                    }
                }
            }

            // Decide stroke boundaries once per sample, outside state.update
            // (its lambda can be retried).
            val strokeEvents = parsedRowers.mapValues { (rowerNum, point) ->
                strokeSegmenter.add(rowerNum, point.x, point.y, now)
            }

            state.update { currentState ->
                val updatedCurves = currentState.forceCurves.toMutableMap()

                // Only the drive is plotted. During the recovery the last
                // drive's curve stays on screen.
                for ((rowerNum, event) in strokeEvents) {
                    val curve = when (event) {
                        is StrokeDetector.Event.DriveStarted ->
                            event.points.map { Offset(it.angle, it.force) }.toMutableList()
                        is StrokeDetector.Event.DrivePoint ->
                            (updatedCurves[rowerNum]?.toMutableList() ?: mutableListOf()).apply {
                                add(Offset(event.point.angle, event.point.force))
                            }
                        else -> continue
                    }
                    while (curve.size > 500) curve.removeAt(0)
                    updatedCurves[rowerNum] = curve
                }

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
                    forceCurves = updatedCurves,
                    distance = dist,
                    speed = estimatedSpeed,
                    boatPosition = newPos ?: currentState.boatPosition,
                    outingPath = updatedOutingPath,
                )
            }

            val latest = state.value
            val (force, angle) = if (latest.user != 0) {
                val pt = parsedRowers[latest.user]
                (pt?.y ?: 0f) to (pt?.x ?: 0f)
            } else if (parsedRowers.isNotEmpty()) {
                val avgForce = parsedRowers.values.map { it.y }.average().toFloat()
                val avgAngle = parsedRowers.values.map { it.x }.average().toFloat()
                avgForce to avgAngle
            } else {
                0f to 0f
            }

            onTelemetrySample(
                onOuting = latest.onOuting && !latest.isPaused,
                timestampMillis = now,
                force = force,
                angle = angle,
                speedMps = estimatedSpeed,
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

    fun sendMessage(
        context: Context,
        message: String,
        ip: String = "192.168.4.1",
        port: Int = 12345
    ) {
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val data = message.toByteArray(Charsets.UTF_8)
                val packet = DatagramPacket(
                    data,
                    data.size,
                    InetAddress.getByName(ip),
                    port
                )

                DatagramSocket().use { sock ->
                    val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
                    @Suppress("DEPRECATION")
                    val wifiNetwork = cm.allNetworks.firstOrNull { network ->
                        cm.getNetworkCapabilities(network)
                            ?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true
                    }
                    wifiNetwork?.bindSocket(sock)

                    sock.send(packet)
                    Log.d("UDP_SEND", "Sent '$message' to $ip:$port")
                }
            } catch (e: Exception) {
                Log.e("UDP_SEND", "Failed to send message: ${e.message}", e)
            }
        }
    }
}