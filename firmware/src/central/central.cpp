#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <cstring>
#include "central_unit.h"
#include "rowing_imu.h"

constexpr int MAX_SEATS = static_cast<int>(Rowing::MAX_ROWERS);
constexpr unsigned long SEAT_TIMEOUT_MS = 1000;
constexpr bool ENABLE_COACH_SEND = false;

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

void setup() {
  Serial.begin(115200);
  delay(1500);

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
  cu.process();
  forwardPhoneMessagesToRower();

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

  if (now - lastSend >= 100) {
    lastSend = now;
    cu.rower_data_send(angles, forces, active, lat, lon);
    lat -= 0.001;
    lon += 0.001;
  }
}