#include "central_unit.h"
#include "rowing_imu.h"
#include <Arduino.h>
#include <WiFi.h>
#include <cstring>
#include <esp_now.h>
#include <esp_wifi.h>

constexpr int MAX_SEATS = 8;
constexpr unsigned long SEAT_TIMEOUT_MS = 1000;

struct RegisteredRower {
  int seat_number;
  uint8_t mac[6];
};

constexpr uint8_t COACH_MAC[6] = {0x48, 0xAF, 0xF3, 0x69, 0x9D, 0x94};

// Register known rowers by MAC address and seat number (1..8)
constexpr RegisteredRower REGISTERED_ROWERS[] = {
    {1, {0x48, 0xAF, 0xF3, 0x6A, 0x6E, 0x98}}, // Seat 1 -> r1
    // Add seats 2..8 below as needed:
    // {2, {0x48, 0xAF, 0xF3, 0x69, 0x9D, 0x94}}, // Seat 2 -> r2
};

constexpr size_t NUM_REGISTERED_ROWERS =
    sizeof(REGISTERED_ROWERS) / sizeof(REGISTERED_ROWERS[0]);

// Must match the sender's packet layout (no seat_number transmitted over the
// air)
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
  if (mac == nullptr)
    return -1;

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

void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *incomingData,
                int len) {
  if (info == nullptr || info->src_addr == nullptr || incomingData == nullptr) {
    return;
  }

  int idx = findSeatIndexByMac(info->src_addr);
  if (idx < 0) {
    // Unrecognized MAC address: discard packet
    return;
  }

  if (len != static_cast<int>(sizeof(struct_message))) {
    Serial.printf("Seat %d unexpected packet length: %d (expected %u)\n",
                  idx + 1, len, static_cast<unsigned>(sizeof(struct_message)));
    return;
  }

  struct_message incoming{};
  memcpy(&incoming, incomingData, sizeof(incoming));

  seats[idx].data = incoming;
  seats[idx].lastSeenMs = millis();
  seats[idx].active = true;

  Rowing::OarTelemetry pkt{};
  pkt.force = incoming.force;
  pkt.angle = incoming.y_angle;
  cu.ingest_oar_packet(info->src_addr, pkt);

  Serial.printf("Seat r%d | Force: %.2f | AngleY: %.2f | GyroY: %.2f\n",
                idx + 1, incoming.force, incoming.y_angle, incoming.gyroY);
}

void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
  const uint8_t *mac_addr = (tx_info != nullptr) ? tx_info->des_addr : nullptr;
  char macStr[18] = "00:00:00:00:00:00";

  if (mac_addr != nullptr) {
    snprintf(macStr, sizeof(macStr), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac_addr[0], mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4],
             mac_addr[5]);
  }

  Serial.printf("Packet to: %s send status:\t%s\n", macStr,
                status == ESP_NOW_SEND_SUCCESS ? "Delivery Success"
                                               : "Delivery Fail");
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

void setup() {
  Serial.begin(115200);

  if (!cu.begin()) {
    Serial.println("Failed to start CentralUnit (SoftAP / UDP)");
    return;
  }

  cu.register_coach(COACH_MAC);
  for (size_t i = 0; i < NUM_REGISTERED_ROWERS; i++) {
    cu.register_oar(REGISTERED_ROWERS[i].mac);
  }

  WiFi.mode(WIFI_AP_STA);
  esp_wifi_set_max_tx_power(78);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G |
                                         WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);

  Serial.print("SoftAP IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("Central STA MAC: ");
  Serial.println(WiFi.macAddress());
  Serial.print("Central Wi-Fi Channel: ");
  Serial.println(WiFi.channel());

  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
    return;
  }

  esp_now_register_recv_cb(OnDataRecv);
  esp_now_register_send_cb(OnDataSent);

  addEspNowPeer(COACH_MAC, 0);
  for (size_t i = 0; i < NUM_REGISTERED_ROWERS; i++) {
    addEspNowPeer(REGISTERED_ROWERS[i].mac, 0);
  }
}

void loop() {
  cu.process();

  char buf[10];
  cu.rower_data_receive(buf, sizeof(buf));

  unsigned long now = millis();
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

  static double lat = 42.2776;
  static double lon = -83.7409;
  static unsigned long lastSend = 0;

  if (now - lastSend >= 13) {
    lastSend = now;
    cu.rower_data_send(angles, forces, active, lat, lon);
    lat -= 0.001;
    lon += 0.001;
  }
}
