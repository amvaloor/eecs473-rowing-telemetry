#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <TinyGPSPlus.h>
#include <cstring>
#include "central_unit.h"  // CentralUnit + oar control (OTA/reboot commands, status table, serial console)
#include "rowing_imu.h"
#include "rowing_protocol.h"      // shared packet formats (struct_message, commands, status)

constexpr int MAX_SEATS = static_cast<int>(Rowing::MAX_ROWERS);
constexpr unsigned long SEAT_TIMEOUT_MS = 1000;

// --- GPS (TinyGPSPlus on UART2, 9600 baud NMEA) ---
constexpr int GPS_RX_PIN = 16;  // ESP32 RX <- GPS TX
constexpr int GPS_TX_PIN = 17;  // ESP32 TX -> GPS RX
constexpr uint32_t GPS_BAUD = 9600;
constexpr unsigned long GPS_FIX_MAX_AGE_MS = 3000;     // older fix -> treat as no fix
constexpr unsigned long GPS_STATUS_INTERVAL_MS = 5000; // serial status line period
// Set to true once COACH_MAC below holds the coach unit's STA MAC.
constexpr bool ENABLE_COACH_SEND = true;

struct RegisteredRower {
  int seat_number;
  uint8_t mac[6];
};

// Coach unit's STA MAC (the coach prints "Coach STA MAC: ..." at boot).
// NOTE: this placeholder is the same MAC the oars use for the Central itself,
// so replace it with the coach's real MAC before enabling ENABLE_COACH_SEND.
constexpr uint8_t COACH_MAC[6] = {0x48, 0xAF, 0xF3, 0x6A, 0x72, 0xF4};

// Register known rowers by MAC address and seat number (1..8).
// Use the oar's STA MAC (printed by the oar at boot, and shown in the
// 'status' table once the oar sends status packets).
constexpr RegisteredRower REGISTERED_ROWERS[] = {
  {1, {0x38, 0x3e, 0x51, 0x49, 0x31, 0x04}}, // Seat 1 -> r1
  // Add seats 2..8 below as needed:
  // {2, {0x48, 0xAF, 0xF3, 0x69, 0x9D, 0x94}}, // Seat 2 -> r2
};

constexpr size_t NUM_REGISTERED_ROWERS =
    sizeof(REGISTERED_ROWERS) / sizeof(REGISTERED_ROWERS[0]);

// Older oar firmware sent telemetry without seat_number (20 bytes).
// Current oar firmware sends struct_message from rowing_protocol.h (24 bytes).
// Both are accepted; the seat always comes from the sender's MAC.
typedef struct legacy_struct_message {
  float accZ;
  float gyroY;
  float x_angle; // feather: blade twist about the shaft (IMU X-axis)
  float y_angle; // sweep: catch/finish angle about vertical (IMU Y-axis)
  float force;   // blade force (lbs)
} legacy_struct_message;

struct SeatState {
  legacy_struct_message data{};  // telemetry fields only
  unsigned long lastSeenMs = 0;
  bool active = false;
};

SeatState seats[MAX_SEATS];
TinyGPSPlus gps;
Rowing::CentralUnit cu("RowingTelemetry", "RowingPassword");

int findSeatIndexByMac(const uint8_t *mac) {
  if (mac == nullptr) return -1;

  for (size_t i = 0; i < NUM_REGISTERED_ROWERS; i++) {
    if (memcmp(mac, REGISTERED_ROWERS[i].mac, 6) == 0) {
      int idx = REGISTERED_ROWERS[i].seat_number - 1;
      if (idx >= 0 && idx < MAX_SEATS) {
        return idx;
      }
    }
  }
  return -1;
}

// Parse either telemetry format into the legacy (fields-only) layout.
bool decodeTelemetry(const uint8_t *data, int len, legacy_struct_message &out) {
  if (len == static_cast<int>(sizeof(struct_message))) {
    struct_message m{};
    memcpy(&m, data, sizeof(m));
    out.accZ = m.accZ;
    out.gyroY = m.gyroY;
    out.x_angle = m.x_angle;
    out.y_angle = m.y_angle;
    out.force = m.force;
    return true;
  }
  if (len == static_cast<int>(sizeof(legacy_struct_message))) {
    memcpy(&out, data, sizeof(out));
    return true;
  }
  return false;
}

// Callback when ESP-NOW data arrives.
// Arduino-ESP32 3.x (ESP-IDF 5) passes esp_now_recv_info_t; 2.x (ESP-IDF 4,
// which the stock PlatformIO espressif32 platform uses) passes the sender MAC.
static void handleEspNowRecv(const uint8_t *src_addr, const uint8_t *incomingData, int len);

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *incomingData, int len) {
  handleEspNowRecv(info != nullptr ? info->src_addr : nullptr, incomingData, len);
}
#else
void OnDataRecv(const uint8_t *mac, const uint8_t *incomingData, int len) {
  handleEspNowRecv(mac, incomingData, len);
}
#endif

static void handleEspNowRecv(const uint8_t *src_addr, const uint8_t *incomingData, int len) {
  if (src_addr == nullptr || incomingData == nullptr) {
    return;
  }

  // Oar status packets (state / IP / firmware version). Accepted from any
  // MAC so unregistered oars still show up in the 'status' table.
  if (Rowing::oarControlHandlePacket(src_addr, incomingData, len)) {
    return;
  }

  int idx = findSeatIndexByMac(src_addr);
  if (idx < 0) {
    // Unrecognized MAC address: discard packet
    return;
  }

  legacy_struct_message incoming{};
  if (!decodeTelemetry(incomingData, len, incoming)) {
    Serial.printf("Seat %d unexpected byte count: %d (expected %u or %u)\n",
                  idx + 1, len,
                  static_cast<unsigned>(sizeof(struct_message)),
                  static_cast<unsigned>(sizeof(legacy_struct_message)));
    return;
  }

  seats[idx].data = incoming;
  seats[idx].lastSeenMs = millis();
  seats[idx].active = true;

  Rowing::OarTelemetry telemetry{};
  telemetry.force = incoming.force;
  telemetry.angle = incoming.y_angle;  // sweep (catch/finish)
  cu.ingest_oar_packet(src_addr, telemetry);

  // Per-packet printing floods Serial at 50 Hz per oar; toggle with 'mon'.
  if (Rowing::g_oarMonitor) {
    Serial.printf("Seat r%d | Force: %.2f | Sweep: %.2f | Feather: %.2f | GyroY: %.2f\n",
                  idx + 1, incoming.force, incoming.y_angle, incoming.x_angle, incoming.gyroY);
  }
}

// Callback when an ESP-NOW packet is sent
static void handleEspNowSent(const uint8_t *mac_addr, esp_now_send_status_t status);

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
  handleEspNowSent(tx_info != nullptr ? tx_info->des_addr : nullptr, status);
}
#else
void OnDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  handleEspNowSent(mac_addr, status);
}
#endif

static void handleEspNowSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  if (!Rowing::g_oarMonitor && status == ESP_NOW_SEND_SUCCESS) {
    return;  // only report failures unless monitoring
  }
  char macStr[18] = "00:00:00:00:00:00";

  if (mac_addr != nullptr) {
    snprintf(macStr, sizeof(macStr), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac_addr[0], mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4], mac_addr[5]);
  }

  Serial.printf("Packet to: %s send status:\t%s\n",
                macStr,
                status == ESP_NOW_SEND_SUCCESS ? "Delivery Success" : "Delivery Fail");
}

bool addEspNowPeer(const uint8_t *mac, uint8_t channel = 0) {
  esp_now_peer_info_t peer{};
  peer.channel = channel;
  peer.encrypt = false;
  memcpy(peer.peer_addr, mac, 6);

  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.printf("Failed to add ESP-NOW peer: %02x:%02x:%02x:%02x:%02x:%02x\n",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return false;
  }
  return true;
}

void forwardPhoneMessagesToRower() {
  int targetUser = 0;
  char phoneMsg[ESP_NOW_MAX_DATA_LEN + 1];

  while (cu.poll_phone_message(targetUser, phoneMsg, sizeof(phoneMsg))) {
    uint8_t rowerMac[6] = {0};
    size_t seatIdx = static_cast<size_t>(targetUser - 1);
    if (!cu.get_oar_mac(seatIdx, rowerMac)) {
      Serial.printf("Phone message for rower %d ignored: MAC not registered\n", targetUser);
      continue;
    }

    size_t msgLen = strlen(phoneMsg);
    esp_err_t err = esp_now_send(rowerMac,
                                 reinterpret_cast<const uint8_t *>(phoneMsg),
                                 msgLen);
    if (err != ESP_OK) {
      Serial.printf("Failed to forward message to rower %d (err %d)\n", targetUser, err);
    } else {
      Serial.printf("Forwarded '%s' to rower %d\n", phoneMsg, targetUser);
    }
  }
}

// Feed every byte waiting on UART2 to the NMEA parser. Never blocks: the
// UART buffers in the background and this drains only what has arrived.
// Sets lat/lon to the current fix, or 0,0 (the app's "no fix") when there is
// none or it is older than GPS_FIX_MAX_AGE_MS.
void serviceGps(double &lat, double &lon) {
  while (Serial2.available() > 0) {
    gps.encode(Serial2.read());
  }

  bool hasFix = gps.location.isValid() && gps.location.age() < GPS_FIX_MAX_AGE_MS;
  lat = hasFix ? gps.location.lat() : 0.0;
  lon = hasFix ? gps.location.lng() : 0.0;

  // Status on Serial: on fix gained/lost, then every few seconds. Kept sparse
  // so it doesn't bury the oar console.
  static bool lastHasFix = false;
  static unsigned long lastPrint = 0;
  unsigned long now = millis();
  if (hasFix == lastHasFix && now - lastPrint < GPS_STATUS_INTERVAL_MS) {
    return;
  }
  lastHasFix = hasFix;
  lastPrint = now;

  if (hasFix) {
    Serial.printf("GPS fix: %.6f, %.6f | %02u:%02u:%02u UTC | %lu sats\n", lat, lon,
                  gps.time.hour(), gps.time.minute(), gps.time.second(),
                  static_cast<unsigned long>(gps.satellites.value()));
  } else if (gps.charsProcessed() < 10) {
    Serial.println("GPS: no data - check GPS TX -> GPIO 16 wiring and 5V power.");
  } else {
    Serial.printf("GPS: connected (%lu valid sentences), waiting for satellite fix...\n",
                  static_cast<unsigned long>(gps.passedChecksum()));
  }
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(1500);

  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);  // keep the radio awake: oars rely on ACKs and commands
  esp_wifi_set_max_tx_power(78);
  esp_wifi_set_protocol(WIFI_IF_STA,
                        WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G |
                        WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);

  if (!cu.begin()) {
    Serial.println("Failed to start CentralUnit (SoftAP / UDP)");
    return;
  }

  if (ENABLE_COACH_SEND) {
    cu.register_coach(COACH_MAC);
  }
  for (size_t i = 0; i < NUM_REGISTERED_ROWERS; i++) {
    cu.register_oar(REGISTERED_ROWERS[i].mac);
  }

  Serial.print("SoftAP IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("Central STA MAC: ");
  Serial.println(WiFi.macAddress());
  Serial.print("Central AP MAC: ");
  Serial.println(WiFi.softAPmacAddress());
  Serial.print("Central Wi-Fi Channel: ");
  Serial.println(cu.get_chan());

  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
    return;
  }

  esp_now_register_recv_cb(OnDataRecv);
  esp_now_register_send_cb(OnDataSent);

  uint8_t ch = cu.get_chan();
  if (ENABLE_COACH_SEND) {
    addEspNowPeer(COACH_MAC, ch);
  }
  for (size_t i = 0; i < NUM_REGISTERED_ROWERS; i++) {
    addEspNowPeer(REGISTERED_ROWERS[i].mac, ch);
  }

  // Broadcast peer for oar commands (ota / exit / reboot)
  Rowing::oarControlBegin();
}

void loop() {
  double gpsLat = 0.0;
  double gpsLon = 0.0;
  serviceGps(gpsLat, gpsLon);

  cu.process();
  forwardPhoneMessagesToRower();
  Rowing::oarControlConsole();  // serial: ota <seat|all> [s] | exit | reboot | status | mon

  unsigned long now = millis();
  float angles[MAX_SEATS] = {0};
  float forces[MAX_SEATS] = {0};
  bool active[MAX_SEATS] = {false};

  for (int i = 0; i < MAX_SEATS; i++) {
    // lastSeenMs is written by the ESP-NOW receive callback and can be newer than
    // `now`; a signed difference keeps that from wrapping into a false timeout.
    if (seats[i].active &&
        (int32_t)(now - seats[i].lastSeenMs) > (int32_t)SEAT_TIMEOUT_MS) {
      seats[i].active = false;
    }
    if (seats[i].active) {
      angles[i] = seats[i].data.y_angle;
      forces[i] = seats[i].data.force;
      active[i] = true;
    }
  }

  static unsigned long lastSend = 0;
  if (now - lastSend >= 100) {
    lastSend = now;
    cu.rower_data_send(angles, forces, active, gpsLat, gpsLon);
  }
}