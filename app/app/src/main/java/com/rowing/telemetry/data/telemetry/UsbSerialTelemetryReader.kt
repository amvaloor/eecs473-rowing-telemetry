package com.rowing.telemetry.data.telemetry

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbManager
import android.os.Build
import android.util.Log
import androidx.core.content.ContextCompat
import com.hoho.android.usbserial.driver.UsbSerialPort
import com.hoho.android.usbserial.driver.UsbSerialProber
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.IOException

class UsbSerialTelemetryReader(
    private val context: Context,
    private val scope: CoroutineScope,
    private val baudRate: Int = 115200,
    private val onJsonLine: (String) -> Unit
) {
    private val appContext = context.applicationContext
    private val usbManager = appContext.getSystemService(Context.USB_SERVICE) as UsbManager
    private val actionUsbPermission = "${appContext.packageName}.USB_PERMISSION"

    private var readJob: Job? = null
    private var activePort: UsbSerialPort? = null
    private var receiversRegistered = false

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(ctx: Context?, intent: Intent?) {
            when (intent?.action) {
                actionUsbPermission -> {
                    val device: UsbDevice? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
                    } else {
                        @Suppress("DEPRECATION")
                        intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
                    }
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    if (granted && device != null) {
                        connectAvailableDevice()
                    }
                }
                UsbManager.ACTION_USB_DEVICE_ATTACHED -> connectAvailableDevice()
                UsbManager.ACTION_USB_DEVICE_DETACHED -> stopReading()
            }
        }
    }

    fun start() {
        registerReceivers()
        connectAvailableDevice()
    }

    fun stop() {
        stopReading()
        unregisterReceivers()
    }

    private fun registerReceivers() {
        if (receiversRegistered) return
        val filter = IntentFilter().apply {
            addAction(actionUsbPermission)
            addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
        }
        ContextCompat.registerReceiver(
            appContext,
            usbReceiver,
            filter,
            ContextCompat.RECEIVER_NOT_EXPORTED
        )
        receiversRegistered = true
    }

    private fun unregisterReceivers() {
        if (!receiversRegistered) return
        try {
            appContext.unregisterReceiver(usbReceiver)
        } catch (_: IllegalArgumentException) {
        }
        receiversRegistered = false
    }

    fun connectAvailableDevice() {
        if (readJob?.isActive == true) return

        val drivers = UsbSerialProber.getDefaultProber().findAllDrivers(usbManager)
        val driver = drivers.firstOrNull() ?: return
        val device = driver.device

        if (!usbManager.hasPermission(device)) {
            val flags = PendingIntent.FLAG_MUTABLE
            val intent = Intent(actionUsbPermission).setPackage(appContext.packageName)
            val pendingIntent = PendingIntent.getBroadcast(appContext, 0, intent, flags)
            usbManager.requestPermission(device, pendingIntent)
            return
        }

        val port = driver.ports.firstOrNull() ?: return
        val connection = usbManager.openDevice(device) ?: run {
            Log.e("USB_SERIAL", "Failed to open UsbDeviceConnection")
            return
        }

        readJob = scope.launch(Dispatchers.IO) {
            val lineBuffer = StringBuilder()
            val readBuf = ByteArray(1024)
            try {
                port.open(connection)
                port.setParameters(
                    baudRate,
                    8,
                    UsbSerialPort.STOPBITS_1,
                    UsbSerialPort.PARITY_NONE
                )
                port.setDTR(false)
                port.setRTS(false)
                activePort = port
                Log.d("USB_SERIAL", "Opened USB serial port at $baudRate baud")

                while (isActive) {
                    val len = port.read(readBuf, 500)
                    if (len > 0) {
                        val chunk = String(readBuf, 0, len, Charsets.UTF_8)
                        lineBuffer.append(chunk)

                        var newlineIndex = lineBuffer.indexOf("\n")
                        while (newlineIndex >= 0) {
                            val line = lineBuffer.substring(0, newlineIndex).trim()
                            lineBuffer.delete(0, newlineIndex + 1)
                            if (line.isNotEmpty()) {
                                onJsonLine(line)
                            }
                            newlineIndex = lineBuffer.indexOf("\n")
                        }
                    }
                }
            } catch (e: IOException) {
                Log.w("USB_SERIAL", "USB serial read ended: ${e.message}")
            } finally {
                closePortSafely(port)
                try {
                    connection.close()
                } catch (_: Exception) {
                }
                if (activePort === port) {
                    activePort = null
                }
            }
        }
    }

    private fun stopReading() {
        readJob?.cancel()
        readJob = null
        activePort?.let { closePortSafely(it) }
        activePort = null
    }

    private fun closePortSafely(port: UsbSerialPort) {
        try {
            if (port.isOpen) port.close()
        } catch (_: Exception) {
        }
    }
}