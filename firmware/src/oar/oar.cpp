#include "rowing_softap.h"
#include <Adafruit_BNO08x.h>
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <HX711.h>
#include <WiFi.h>
#include <cmath>
#include <esp_now.h>
#include <esp_wifi.h>

// --- Pin Definitions (Adjust to match your PCB/wiring) ---
#define HX711_DOUT_PIN 32
#define HX711_SCK_PIN  33
#define BNO08X_RESET   -1

// --- Calibration & Seat Config ---
const int SEAT_NUMBER = 1;
const float HX711_CALIBRATION_FACTOR = 2280.0f; // Calibrate to output force in lbs

// --- ESP-NOW Target Peer (Central Unit) ---
uint8_t centralAddress[] = {0x48, 0xAF, 0xF3, 0x6A, 0x72, 0xF4}; // verify

typedef struct struct_message {
  int seat_number;
  float accZ;
  float gyroY;
  float x_angle; // how feathered the blade is, y-axis of the IMU
  float y_angle; // catch/finish angle, z-axis of the IMU
  float force;   // blade force (lbs)
} struct_message;

struct_message outgoingData;
esp_now_peer_info_t peerInfo;
volatile bool lastSendSuccess = false;

// --- Objects ---
Rowing::SoftAP ap("RowingTelemetry", "RowingPassword");
HX711 scale;
Adafruit_BNO08x bno08x(BNO08X_RESET);
sh2_SensorValue_t sensorValue;

bool imuReady = false;
bool scaleReady = false;

// Compatible with both Arduino-ESP32 v2.x and v3.x
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  lastSendSuccess = (status == ESP_NOW_SEND_SUCCESS);
}
#else
void onDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  lastSendSuccess = (status == ESP_NOW_SEND_SUCCESS);
}
#endif

// Convert Quaternion to Euler Angles (Degrees): roll (X), pitch (Y), yaw (Z)
void quaternionToEuler(float qr, float qi, float qj, float qk, float &roll, float &pitch, float &yaw) {
  float sqr = qr * qr;
  float sqi = qi * qi;
  float sqj = qj * qj;
  float sqk = qk * qk;

  roll  = atan2(2.0f * (qj * qk + qi * qr), (-sqi - sqj + sqk + sqr)) * RAD_TO_DEG;
  pitch = asin(-2.0f * (qi * qk - qj * qr) / (sqi + sqj + sqk + sqr)) * RAD_TO_DEG;
  yaw   = atan2(2.0f * (qi * qj + qk * qr), (sqi - sqj - sqk + sqr)) * RAD_TO_DEG;
}

void enableIMUReports() {
  bno08x.enableReport(SH2_GAME_ROTATION_VECTOR, 20000);   // 50 Hz orientation
  bno08x.enableReport(SH2_ACCELEROMETER, 20000);          // 50 Hz accZ
  bno08x.enableReport(SH2_GYROSCOPE_CALIBRATED, 20000); // 50 Hz gyroY
}

void setup() {
  Serial.begin(115200);
  delay(200);

  // 1. Start SoftAP on Channel 1, then enable STA alongside AP for ESP-NOW
  ap.begin(1);
  WiFi.mode(WIFI_AP_STA);
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);

  // 2. Initialize ESP-NOW and register Central Unit peer
  if (esp_now_init() == ESP_OK) {
    esp_now_register_send_cb(onDataSent);

    memset(&peerInfo, 0, sizeof(peerInfo));
    memcpy(peerInfo.peer_addr, centralAddress, 6);
    peerInfo.channel = 1; // Must match SoftAP / Central Unit channel
    peerInfo.encrypt = false;

    if (esp_now_add_peer(&peerInfo) == ESP_OK) {
      Serial.println("ESP-NOW initialized and Central peer added.");
    } else {
      Serial.println("Error: Failed to add ESP-NOW peer.");
    }
  } else {
    Serial.println("Error: ESP-NOW init failed.");
  }

  // 3. Initialize HX711 Strain Gauge
  scale.begin(HX711_DOUT_PIN, HX711_SCK_PIN);
  if (scale.wait_ready_timeout(500)) {
    scale.set_scale(HX711_CALIBRATION_FACTOR);
    scale.tare();
    scaleReady = true;
    Serial.println("HX711 initialized & tared.");
  } else {
    Serial.println("Warning: HX711 not detected.");
  }

  // 4. Initialize BNO08x IMU
  if (bno08x.begin_I2C()) {
    imuReady = true;
    enableIMUReports();
    Serial.println("BNO08x initialized.");
  } else {
    Serial.println("Warning: BNO08x not detected.");
  }

  // 5. Initialize OTA
  ArduinoOTA.setHostname("esp32-ota-device");
  ArduinoOTA.onStart([]() { Serial.println("OTA Start..."); });
  ArduinoOTA.onEnd([]() { Serial.println("\nOTA Complete! Rebooting..."); });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("OTA Progress: %u%%\r", (progress / (total / 100)));
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA Error[%u]\n", error);
  });
  ArduinoOTA.begin();

  outgoingData.seat_number = SEAT_NUMBER;

  Serial.print("AP IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("Oar MAC: ");
  Serial.println(WiFi.macAddress());
  Serial.println("OTA & ESP-NOW Ready.");
}

void loop() {
  ArduinoOTA.handle();

  // --- Read BNO08x IMU Reports (non-blocking) ---
  if (imuReady) {
    if (bno08x.wasReset()) {
      enableIMUReports();
    }
    while (bno08x.getSensorEvent(&sensorValue)) {
      switch (sensorValue.sensorId) {
        case SH2_GAME_ROTATION_VECTOR: {
          float roll = 0.0f, pitch = 0.0f, yaw = 0.0f;
          quaternionToEuler(
              sensorValue.un.gameRotationVector.real,
              sensorValue.un.gameRotationVector.i,
              sensorValue.un.gameRotationVector.j,
              sensorValue.un.gameRotationVector.k,
              roll, pitch, yaw);
          outgoingData.x_angle = pitch; // feather angle (y-axis of IMU)
          outgoingData.y_angle = yaw;   // catch/finish angle (z-axis of IMU)
          break;
        }
        case SH2_ACCELEROMETER:
          outgoingData.accZ = sensorValue.un.accelerometer.z;
          break;
        case SH2_GYROSCOPE_CALIBRATED:
          outgoingData.gyroY = sensorValue.un.gyroscope.y;
          break;
      }
    }
  }

  // --- Read HX711 Force (non-blocking) ---
  if (scaleReady && scale.is_ready()) {
    outgoingData.force = scale.get_units(1);
  }

  // --- Send ESP-NOW Packet every 20 ms (50 Hz) ---
  static unsigned long lastSend = 0;
  if (millis() - lastSend >= 20) {
    lastSend = millis();
    esp_now_send(centralAddress, (uint8_t *)&outgoingData, sizeof(outgoingData));
  }

  // --- Print Status & Live Struct Values to Serial every 1000 ms ---
  static unsigned long lastStatus = 0;
  if (millis() - lastStatus >= 1000) {
    lastStatus = millis();
    Serial.printf("[ESPNOW:%s | Seat:%d] Force:%.2f lbs | Feather(x_ang):%.2f | Catch/Fin(y_ang):%.2f | accZ:%.2f | gyroY:%.2f\n",
                  lastSendSuccess ? "ACK" : "NO_ACK",
                  outgoingData.seat_number,
                  outgoingData.force,
                  outgoingData.x_angle,
                  outgoingData.y_angle,
                  outgoingData.accZ,
                  outgoingData.gyroY);
  }
}