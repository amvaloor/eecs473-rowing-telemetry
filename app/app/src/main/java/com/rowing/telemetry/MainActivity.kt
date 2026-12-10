package com.rowing.telemetry

import android.content.res.Configuration
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Scaffold
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import com.rowing.telemetry.ui.theme.RowingTelemetryTheme
import androidx.lifecycle.ViewModel
import java.net.DatagramPacket
import java.net.DatagramSocket
import androidx.compose.runtime.collectAsState
import java.net.InetAddress
import androidx.lifecycle.viewmodel.compose.viewModel
import android.view.WindowManager
import androidx.compose.runtime.*
import androidx.compose.ui.platform.LocalContext
import androidx.activity.compose.BackHandler
import androidx.lifecycle.ViewModelProvider
import com.rowing.telemetry.data.history.RowingDatabase
import com.rowing.telemetry.data.telemetry.TelemetryChannel
import com.rowing.telemetry.data.telemetry.UsbSerialTelemetryReader
import com.rowing.telemetry.ui.TelemetryViewModel
import com.rowing.telemetry.ui.location.PhoneLocationTracker
import com.rowing.telemetry.ui.screens.LandscapeMode
import com.rowing.telemetry.ui.screens.MapMode
import com.rowing.telemetry.ui.screens.PortraitMode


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

    // On an outing the boat's GPS drives the map. Until the central reports
    // a fix, keep tracking the phone so the map has somewhere to center.
    val boatHasFix = state.boatPosition != null
    PhoneLocationTracker(
        onOuting = state.onOuting && boatHasFix,
        onLocationUpdate = view::updatePhonePosition
    )

    val showingBoat = state.onOuting && boatHasFix
    val activePosition = if (showingBoat) state.boatPosition else state.phonePosition

    BackHandler(enabled = isMap) {
        isMap = false
    }

    if (isMap) {
        MapMode(
            modifier = modifier,
            position = activePosition,
            onOuting = state.onOuting,
            showingBoat = showingBoat,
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