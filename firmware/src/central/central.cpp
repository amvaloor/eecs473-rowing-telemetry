#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <TinyGPSPlus.h>
#include <cstring>
#include "central_unit.h"
#include "rowing_imu.h"

constexpr int MAX_SEATS = static_cast<int>(Rowing::MAX_ROWERS);
constexpr unsigned long SEAT_TIMEOUT_MS = 1000;
constexpr bool ENABLE_COACH_SEND = false;

static const int GPS_RX_PIN = 16; // Connect to GPS TX
static const int GPS_TX_PIN = 17; // Connect to GPS RX
static const unsigned long GPS_STATUS_INTERVAL_MS = 5000;
static const unsigned long TELEMETRY_SEND_INTERVAL_MS = 100;

TinyGPSPlus gps;

struct RegisteredRower {
  int seat_number;
  uint8_t mac[6];
};

constexpr uint8_t COACH_MAC[6] = {0x48, 0xAF, 0xF3, 0x6A, 0xB4, 0xCC};

// Register known rowers by MAC address and seat number (1..8)
constexpr RegisteredRower REGISTERED_ROWERS[] = {
  {1, {0x38, 0x3e, 0x51, 0x49, 0x31, 0x04}}, // Seat 1 -> r1
  // Add seats 2..8 below as needed:
  // {2, {0x48, 0xAF, 0xF3, 0x69, 0x9D, 0x94}}, // Seat 2 -> r2
};

constexpr size_t NUM_REGISTERED_ROWERS =
    sizeof(REGISTERED_ROWERS) / sizeof(REGISTERED_ROWERS[0]);

// Must match the sender's over-the-air packet layout (no seat_number in payload)
typedef struct struct_message {
  float accZ;
  float gyroY;
  float x_angle; // blade feather angle (IMU Y-axis)
  float y_angle; // catch/finish angle (IMU Z-axis)
  float force;   // blade force (lbs)
} struct_message;

struct SeatState {
  struct_message data{};
  unsigned long lastSeenMs = 0;
  bool active = false;
};

SeatState seats[MAX_SEATS];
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

// Callback when ESP-NOW data arrives
void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *incomingData, int len) {
  if (info == nullptr || info->src_addr == nullptr || incomingData == nullptr) {
    return;
  }

  int idx = findSeatIndexByMac(info->src_addr);
  if (idx < 0) {
    // Unrecognized MAC address: discard packet
    return;
  }

  if (len != static_cast<int>(sizeof(struct_message))) {
    Serial.printf("Seat %d unexpected byte count: %d (expected %u)\n",
                  idx + 1, len, static_cast<unsigned>(sizeof(struct_message)));
    return;
  }

  struct_message incoming{};
  memcpy(&incoming, incomingData, sizeof(incoming));

  seats[idx].data = incoming;
  seats[idx].lastSeenMs = millis();
  seats[idx].active = true;

  Rowing::OarTelemetry telemetry{};
  telemetry.force = incoming.force;
  telemetry.angle = incoming.y_angle;
  cu.ingest_oar_packet(info->src_addr, telemetry);

  Serial.printf("Seat r%d | Force: %.2f | AngleY: %.2f | GyroY: %.2f\n",
                idx + 1, incoming.force, incoming.y_angle, incoming.gyroY);
}

// Callback when an ESP-NOW packet is sent
void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
  const uint8_t *mac_addr = (tx_info != nullptr) ? tx_info->des_addr : nullptr;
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

void processGps(unsigned long now, unsigned long &lastStatusPrint,
                double &lastValidLat, double &lastValidLon, bool &hasFix) {
  while (Serial2.available() > 0) {
    gps.encode(Serial2.read());
  }

  if (gps.location.isUpdated() && gps.location.isValid()) {
    lastValidLat = gps.location.lat();
    lastValidLon = gps.location.lng();
    hasFix = true;
    lastStatusPrint = now;

    Serial.printf("%.6f   %.6f   %02u:%02u:%02u   %u\n",
                  lastValidLat,
                  lastValidLon,
                  gps.time.isValid() ? gps.time.hour() : 0,
                  gps.time.isValid() ? gps.time.minute() : 0,
                  gps.time.isValid() ? gps.time.second() : 0,
                  gps.satellites.isValid() ? gps.satellites.value() : 0);
  } else if (now - lastStatusPrint >= GPS_STATUS_INTERVAL_MS) {
    lastStatusPrint = now;
    if (gps.charsProcessed() < 10) {
      Serial.println("No GPS data received - check GPS TX -> GPIO 16 wiring and 5V power.");
    } else {
      Serial.printf("GPS connected (%lu valid sentences), waiting for satellite fix...\n",
                    gps.passedChecksum());
    }
  }
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(1500);

  Serial.println("ESP32 TinyGPSPlus Reader Started");
  Serial.println("Latitude    Longitude    UTC Time   Satellites");

  WiFi.mode(WIFI_AP_STA);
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
}

void loop() {
  unsigned long now = millis();
  static unsigned long lastStatusPrint = 0;
  static double lastValidLat = 0.0;
  static double lastValidLon = 0.0;
  static bool hasFix = false;

  processGps(now, lastStatusPrint, lastValidLat, lastValidLon, hasFix);
  cu.process();
  forwardPhoneMessagesToRower();

  float angles[MAX_SEATS] = {0};
  float forces[MAX_SEATS] = {0};
  bool active[MAX_SEATS] = {false};

  for (int i = 0; i < MAX_SEATS; i++) {
    if (seats[i].active && (now - seats[i].lastSeenMs > SEAT_TIMEOUT_MS)) {
      seats[i].active = false;
    }
    if (seats[i].active) {
      angles[i] = seats[i].data.y_angle;
      forces[i] = seats[i].data.force;
      active[i] = true;
    }
  }

  static unsigned long lastSend = 0;
  if (now - lastSend >= TELEMETRY_SEND_INTERVAL_MS) {
    lastSend = now;
    double outLat = hasFix ? lastValidLat : 0.0;
    double outLon = hasFix ? lastValidLon : 0.0;
    cu.rower_data_send(angles, forces, active, outLat, outLon);
  }
}