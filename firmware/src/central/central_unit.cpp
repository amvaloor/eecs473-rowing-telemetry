#include "central_unit.h"
#include "IPAddress.h"
#include "rowing_softap.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr uint8_t DEFAULT_WIFI_CHANNEL = 1;
constexpr uint16_t TELEMETRY_UDP_PORT = 12345;
constexpr size_t MAX_OAR_NODES = 8;
constexpr unsigned long PACKET_STALE_MS = 1000;

bool isValidMac(const uint8_t *mac) {
  if (mac == nullptr) {
    return false;
  }
  uint8_t orAll = 0;
  uint8_t andAll = 0xFF;
  for (int i = 0; i < 6; i++) {
    orAll |= mac[i];
    andAll &= mac[i];
  }
  return (orAll != 0x00) && (andAll != 0xFF);
}

bool macEquals(const uint8_t *a, const uint8_t *b) {
  return (a != nullptr) && (b != nullptr) && (memcmp(a, b, 6) == 0);
}

// Lightweight parser for payloads shaped like {"user":1,"message":"hello"}
bool parsePhonePayload(const char *json, int &out_user, char *out_msg,
                       size_t out_msg_len) {
  if (json == nullptr || out_msg == nullptr || out_msg_len == 0) {
    return false;
  }

  const char *userKey = strstr(json, "\"user\"");
  if (userKey == nullptr) {
    return false;
  }
  const char *userColon = strchr(userKey + 6, ':');
  if (userColon == nullptr) {
    return false;
  }

  char *endPtr = nullptr;
  long parsedUser = strtol(userColon + 1, &endPtr, 10);
  if (endPtr == userColon + 1 || parsedUser < 1 ||
      parsedUser > static_cast<long>(MAX_OAR_NODES)) {
    return false;
  }

  const char *msgKey = strstr(json, "\"message\"");
  if (msgKey == nullptr) {
    return false;
  }
  const char *msgColon = strchr(msgKey + 9, ':');
  if (msgColon == nullptr) {
    return false;
  }
  const char *quoteStart = strchr(msgColon + 1, '"');
  if (quoteStart == nullptr) {
    return false;
  }
  quoteStart++; // First character inside quotes

  size_t i = 0;
  const char *p = quoteStart;
  while (*p != '\0' && *p != '"') {
    if (*p == '\\' && *(p + 1) != '\0') {
      p++; // Skip escape backslash for basic escaped characters
    }
    if (i + 1 >= out_msg_len) {
      return false; // Message exceeds output buffer
    }
    out_msg[i++] = *p++;
  }

  if (*p != '"') {
    return false; // Unterminated string
  }

  out_msg[i] = '\0';
  out_user = static_cast<int>(parsedUser);
  return true;
}
} // namespace

namespace Rowing {

struct RegisteredPeer {
  bool registered = false;
  uint8_t mac[6] = {0};
};

struct SeatSlot {
  bool hasPacket = false;
  unsigned long updatedMs = 0;
  OarTelemetry telemetry{};
};

static RegisteredPeer s_oarPeers[MAX_OAR_NODES];
static RegisteredPeer s_coachPeer;
static SeatSlot s_seatSlots[MAX_OAR_NODES];
static uint8_t s_channel = DEFAULT_WIFI_CHANNEL;
static bool s_active = false;

CentralUnit::CentralUnit(const char *ap_ssid, const char *ap_pwd)
    : ap(ap_ssid, ap_pwd) {}

bool CentralUnit::begin() {
  s_channel = DEFAULT_WIFI_CHANNEL;
  if (!ap.begin(s_channel)) {
    s_active = false;
    return false;
  }

  if (!udp.begin(TELEMETRY_UDP_PORT)) {
    s_active = false;
    return false;
  }

  s_active = true;
  return true;
}

bool CentralUnit::stop() {
  udp.stop();
  WiFi.softAPdisconnect(true);
  s_active = false;
  return true;
}

void CentralUnit::process() {
  if (!s_active) {
    return;
  }

  unsigned long now = millis();
  for (size_t i = 0; i < MAX_OAR_NODES; i++) {
    if (s_seatSlots[i].hasPacket &&
        (now - s_seatSlots[i].updatedMs > PACKET_STALE_MS)) {
      s_seatSlots[i].hasPacket = false;
    }
  }
}

bool CentralUnit::send_packet() { return s_active; }

bool CentralUnit::get_packet(int node_id, OarTelemetry &p) {
  int idx = node_id - 1;
  if (idx < 0 || idx >= static_cast<int>(MAX_OAR_NODES)) {
    return false;
  }
  if (!s_seatSlots[idx].hasPacket) {
    return false;
  }

  p = s_seatSlots[idx].telemetry;
  return true;
}

bool CentralUnit::get_all_packets(OarTelemetry *ps, uint32_t size) {
  if (ps == nullptr || size == 0) {
    return false;
  }

  uint32_t count =
      (size < MAX_OAR_NODES) ? size : static_cast<uint32_t>(MAX_OAR_NODES);
  for (uint32_t i = 0; i < count; i++) {
    if (s_seatSlots[i].hasPacket) {
      ps[i] = s_seatSlots[i].telemetry;
    } else {
      memset(&ps[i], 0, sizeof(OarTelemetry));
    }
  }
  return true;
}

bool CentralUnit::register_coach(const uint8_t *mac_addr) {
  if (!isValidMac(mac_addr)) {
    return false;
  }
  memcpy(s_coachPeer.mac, mac_addr, 6);
  s_coachPeer.registered = true;
  return true;
}

bool CentralUnit::register_oar(const uint8_t *mac_addr) {
  if (!isValidMac(mac_addr)) {
    return false;
  }

  for (size_t i = 0; i < MAX_OAR_NODES; i++) {
    if (s_oarPeers[i].registered && macEquals(s_oarPeers[i].mac, mac_addr)) {
      return true;
    }
  }

  for (size_t i = 0; i < MAX_OAR_NODES; i++) {
    if (!s_oarPeers[i].registered) {
      memcpy(s_oarPeers[i].mac, mac_addr, 6);
      s_oarPeers[i].registered = true;
      return true;
    }
  }

  return false;
}

bool CentralUnit::get_oar_mac(size_t seat_index, uint8_t out_mac[6]) const {
  if (out_mac == nullptr || seat_index >= MAX_OAR_NODES) {
    return false;
  }
  if (!s_oarPeers[seat_index].registered) {
    return false;
  }
  memcpy(out_mac, s_oarPeers[seat_index].mac, 6);
  return true;
}

int CentralUnit::find_oar_index(const uint8_t *mac_addr) const {
  if (!isValidMac(mac_addr)) {
    return -1;
  }

  for (size_t i = 0; i < MAX_OAR_NODES; i++) {
    if (s_oarPeers[i].registered && macEquals(s_oarPeers[i].mac, mac_addr)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool CentralUnit::ingest_oar_packet(const uint8_t *mac_addr,
                                    const OarTelemetry &p) {
  int idx = find_oar_index(mac_addr);
  if (idx < 0) {
    return false;
  }

  s_seatSlots[idx].telemetry = p;
  s_seatSlots[idx].updatedMs = millis();
  s_seatSlots[idx].hasPacket = true;
  return true;
}

uint8_t CentralUnit::get_chan() const {
  int ch = WiFi.channel();
  return (ch > 0) ? static_cast<uint8_t>(ch) : s_channel;
}

bool CentralUnit::is_active() const { return s_active; }

uint8_t CentralUnit::get_client_count() const {
  return static_cast<uint8_t>(WiFi.softAPgetStationNum());
}

int CentralUnit::rower_data_receive(char *msg, int msg_len) {
  if (msg == nullptr || msg_len <= 0) {
    return 0;
  }

  int udp_size = udp.parsePacket();
  if (udp_size > 0) {
    int toRead = (udp_size < msg_len - 1) ? udp_size : (msg_len - 1);
    int bytesRead = udp.read(msg, toRead);
    if (bytesRead > 0) {
      msg[bytesRead] = '\0';
      Serial.printf("[UDP RX] from %s:%u (%d/%d bytes): %s\n",
                    udp.remoteIP().toString().c_str(),
                    udp.remotePort(),
                    bytesRead,
                    udp_size,
                    msg);
    }
    return bytesRead;
  }
  return 0;
}

bool CentralUnit::poll_phone_message(int &out_user, char *out_msg,
                                     size_t out_msg_len) {
  if (!s_active || out_msg == nullptr || out_msg_len == 0) {
    return false;
  }

  char rawBuf[384];
  int len = rower_data_receive(rawBuf, sizeof(rawBuf));
  if (len <= 0) {
    return false;
  }

  return parsePhonePayload(rawBuf, out_user, out_msg, out_msg_len);
}

bool CentralUnit::rower_data_send(const float angles[MAX_ROWERS],
                                  const float forces[MAX_ROWERS],
                                  const bool active[MAX_ROWERS], double lat,
                                  double lon) {
  if (!s_active || angles == nullptr || forces == nullptr ||
      active == nullptr) {
    return false;
  }

  char jsonbuf[512];
  size_t pos = 0;

  int written =
      snprintf(jsonbuf + pos, sizeof(jsonbuf) - pos,
               "{\"latitude\":%.6f,\"longitude\":%.6f,\"rowers\":{", lat, lon);
  if (written < 0 || pos + static_cast<size_t>(written) >= sizeof(jsonbuf)) {
    return false;
  }
  pos += static_cast<size_t>(written);

  bool firstRower = true;
  for (int i = 0; i < static_cast<int>(MAX_ROWERS); i++) {
    if (!active[i]) {
      continue;
    }

    written = snprintf(jsonbuf + pos, sizeof(jsonbuf) - pos,
                       "%s\"r%d\":{\"angle\":%.1f,\"force\":%.1f}",
                       firstRower ? "" : ",", i + 1, angles[i], forces[i]);
    if (written < 0 || pos + static_cast<size_t>(written) >= sizeof(jsonbuf)) {
      return false;
    }
    pos += static_cast<size_t>(written);
    firstRower = false;
  }

  written = snprintf(jsonbuf + pos, sizeof(jsonbuf) - pos, "}}\n");
  if (written < 0 || pos + static_cast<size_t>(written) >= sizeof(jsonbuf)) {
    return false;
  }
  pos += static_cast<size_t>(written);

  bool udpOk = false;
  if (udp.beginPacket(IPAddress(255, 255, 255, 255), TELEMETRY_UDP_PORT) == 1) {
    udp.write(reinterpret_cast<const uint8_t *>(jsonbuf), pos);
    udpOk = (udp.endPacket() == 1);
  }

  if (!s_coachPeer.registered) {
    return udpOk;
  }

  if (pos > ESP_NOW_MAX_DATA_LEN) {
    return false;
  }

  esp_err_t err = esp_now_send(s_coachPeer.mac,
                               reinterpret_cast<const uint8_t *>(jsonbuf), pos);
  return (err == ESP_OK);
}

} // namespace Rowing