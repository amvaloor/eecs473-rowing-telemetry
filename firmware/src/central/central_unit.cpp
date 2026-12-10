#include "central_unit.h"
#include "IPAddress.h"
#include "rowing_protocol.h"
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
constexpr size_t MAX_OAR_NODES = Rowing::MAX_ROWERS;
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
      ps[i] = OarTelemetry{};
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

  if (pos <= ESP_NOW_MAX_DATA_LEN) {
    esp_err_t err = esp_now_send(s_coachPeer.mac,
                                 reinterpret_cast<const uint8_t *>(jsonbuf), pos);
    return (err == ESP_OK);
  }

  // Too big for one ESP-NOW frame (about 6+ rowers): send several complete
  // JSON objects, each with the boat position and a subset of the rowers.
  // The app handles each line on its own, so this looks the same to it.
  char head[64];
  int headLen = snprintf(head, sizeof(head),
                         "{\"latitude\":%.6f,\"longitude\":%.6f,\"rowers\":{",
                         lat, lon);
  if (headLen < 0 || static_cast<size_t>(headLen) >= sizeof(head)) {
    return false;
  }
  static const char TAIL[] = "}}\n";
  const size_t tailLen = sizeof(TAIL) - 1;

  char frame[ESP_NOW_MAX_DATA_LEN];
  size_t flen = 0;
  bool frameHasRower = false;
  bool ok = true;

  auto flush = [&]() {
    if (!frameHasRower) {
      return;
    }
    memcpy(frame + flen, TAIL, tailLen);
    esp_err_t err = esp_now_send(s_coachPeer.mac,
                                 reinterpret_cast<const uint8_t *>(frame),
                                 flen + tailLen);
    ok = ok && (err == ESP_OK);
    flen = 0;
    frameHasRower = false;
  };

  for (int i = 0; i < static_cast<int>(MAX_ROWERS); i++) {
    if (!active[i]) {
      continue;
    }
    char entry[64];
    int entryLen = snprintf(entry, sizeof(entry),
                            "\"r%d\":{\"angle\":%.1f,\"force\":%.1f}", i + 1,
                            angles[i], forces[i]);
    if (entryLen < 0 || static_cast<size_t>(entryLen) >= sizeof(entry)) {
      ok = false;
      continue;
    }
    size_t need = (frameHasRower ? 1 : 0) + static_cast<size_t>(entryLen) + tailLen;
    if (frameHasRower && flen + need > sizeof(frame)) {
      flush();
    }
    if (!frameHasRower) {
      memcpy(frame, head, headLen);
      flen = static_cast<size_t>(headLen);
    } else {
      frame[flen++] = ',';
    }
    memcpy(frame + flen, entry, entryLen);
    flen += static_cast<size_t>(entryLen);
    frameHasRower = true;
  }
  flush();
  return ok;
}

// ---------------------------------------------------------------------
// Oar control: commands, status table, serial console
// ---------------------------------------------------------------------

static OarRecord g_oars[OAR_MAX_SEATS + 1];  // index = seat number
volatile bool g_oarMonitor = false;
volatile bool g_gpsDebug = true;  // GPS debug on by default while bringing up the GPS
static const uint8_t OAR_BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

const char *oarStateName(uint8_t s) {
  switch (s) {
    case OAR_NORMAL:      return "NORMAL";
    case OAR_SEARCHING:   return "SEARCHING";
    case OAR_OTA_JOINING: return "OTA_JOINING";
    case OAR_OTA_READY:   return "OTA_READY";
  }
  return "?";
}

// Call once after esp_now_init().
bool oarControlBegin() {
  esp_now_peer_info_t p;
  memset(&p, 0, sizeof(p));
  memcpy(p.peer_addr, OAR_BROADCAST, 6);
  p.channel = 0;  // current channel = the SoftAP's channel
  // AP-only Central must send from the AP interface; in AP+STA mode use STA,
  // matching how the Central's other ESP-NOW peers are registered.
  p.ifidx = (WiFi.getMode() == WIFI_MODE_AP) ? WIFI_IF_AP : WIFI_IF_STA;
  p.encrypt = false;
  esp_err_t err = esp_now_add_peer(&p);
  if (err != ESP_OK && err != ESP_ERR_ESPNOW_EXIST) {
    Serial.printf("oarControl: failed to add broadcast peer (%d)\n", err);
    return false;
  }
  Serial.printf("oarControl ready on channel %d. Central STA MAC %s / AP MAC %s\n",
                WiFi.channel(), WiFi.macAddress().c_str(), WiFi.softAPmacAddress().c_str());
  Serial.println("Type 'help' for oar commands.");
  return true;
}

// Broadcast a command. Broadcasts aren't ACKed, so it's repeated;
// the oar ignores repeats with the same seq.
void oarSendCommand(uint8_t seat, RowingCommand cmd, uint16_t arg) {
  static uint8_t seq = 0;
  seq++;
  rowing_command_t c;
  c.magic = ROWING_MAGIC;
  c.type = MSG_COMMAND;
  c.target_seat = seat;
  c.cmd = cmd;
  c.seq = seq;
  c.arg = arg;
  for (int i = 0; i < 5; i++) {
    esp_now_send(OAR_BROADCAST, (const uint8_t *)&c, sizeof(c));
    delay(30);
  }
}

// Returns true if the packet was an oar status packet (caller should stop there).
bool oarControlHandlePacket(const uint8_t *mac, const uint8_t *data, int len) {
  if (len != sizeof(rowing_status_t)) return false;
  rowing_status_t s;
  memcpy(&s, data, sizeof(s));
  if (s.magic != ROWING_MAGIC || s.type != MSG_STATUS) return false;
  if (s.seat == 0 || s.seat > OAR_MAX_SEATS) return true;

  OarRecord &r = g_oars[s.seat];
  bool changed = !r.seen || r.status.state != s.state || r.status.flags != s.flags ||
                 strncmp(r.status.fw_version, s.fw_version, sizeof(s.fw_version)) != 0;
  r.seen = true;
  r.lastSeenMs = millis();
  memcpy(r.mac, mac, 6);
  r.status = s;

  // NOTE: runs in the Wi-Fi task; short prints only on change.
  if (changed) {
    char fw[17] = {0};
    memcpy(fw, s.fw_version, 16);
    if (s.state == OAR_OTA_READY) {
      Serial.printf("Seat %u READY for OTA at %s (oar-seat-%u.local), fw %s\n",
                    s.seat, IPAddress(s.ip).toString().c_str(), s.seat, fw);
    } else {
      Serial.printf("Seat %u -> %s, fw %s%s%s%s\n", s.seat, oarStateName(s.state), fw,
                    (s.flags & OAR_FLAG_TRIAL) ? " [TRIAL]" : "",
                    (s.flags & OAR_FLAG_ROLLED_BACK) ? " [ROLLED BACK]" : "",
                    (s.flags & OAR_FLAG_IMU_TARED) ? " [IMU TARED]" : " [IMU UNTARED]");
    }
  }
  return true;
}

void oarPrintTable() {
  Serial.println("Seat | MAC               | State       | FW               | IP              | Ch | Last seen | Flags");
  bool any = false;
  for (int seat = 1; seat <= OAR_MAX_SEATS; seat++) {
    OarRecord &r = g_oars[seat];
    if (!r.seen) continue;
    any = true;
    char fw[17] = {0};
    memcpy(fw, r.status.fw_version, 16);
    Serial.printf("%4d | %02x:%02x:%02x:%02x:%02x:%02x | %-11s | %-16s | %-15s | %2u | %6lus ago | %s%s%s\n",
                  seat, r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5],
                  oarStateName(r.status.state), fw,
                  r.status.state == OAR_OTA_READY ? IPAddress(r.status.ip).toString().c_str() : "-",
                  r.status.channel, (millis() - r.lastSeenMs) / 1000,
                  (r.status.flags & OAR_FLAG_TRIAL) ? "TRIAL " : "",
                  (r.status.flags & OAR_FLAG_ROLLED_BACK) ? "ROLLED_BACK " : "",
                  (r.status.flags & OAR_FLAG_IMU_TARED) ? "" : "IMU_UNTARED");
  }
  if (!any) Serial.println("  (no oar status packets received yet)");
}

// Serial console. Commands (seat = number or "all"):
//   ota <seat> [seconds]   open OTA window (default 300 s)
//   exit <seat>            close OTA window
//   reboot <seat>
//   tare <seat> [imu|force] zero IMU angles and/or force (default both)
//   status                 print oar table
//   mon                   toggle per-packet telemetry printing
//   gps [on|off]          toggle GPS debug printing
void oarControlConsole(Stream &io) {
  static char line[48];
  static uint8_t n = 0;
  while (io.available()) {
    char ch = io.read();
    if (ch != '\n' && ch != '\r') {
      if (n < sizeof(line) - 1) line[n++] = ch;
      continue;
    }
    if (n == 0) continue;
    line[n] = 0;
    n = 0;

    char verb[12] = {0}, who[8] = {0}, extra[8] = {0};
    int parts = sscanf(line, "%11s %7s %7s", verb, who, extra);
    unsigned arg = (unsigned)atoi(extra);
    uint8_t seat = (strcmp(who, "all") == 0) ? ROWING_SEAT_ALL : (uint8_t)atoi(who);

    if (strcmp(verb, "status") == 0) {
      oarPrintTable();
    } else if (strcmp(verb, "gps") == 0) {
      if (strcmp(who, "on") == 0) g_gpsDebug = true;
      else if (strcmp(who, "off") == 0) g_gpsDebug = false;
      else g_gpsDebug = !g_gpsDebug;
      io.printf("GPS debug %s\n", g_gpsDebug ? "ON" : "OFF");
    } else if (strcmp(verb, "mon") == 0) {
      g_oarMonitor = !g_oarMonitor;
      io.printf("Telemetry monitor %s\n", g_oarMonitor ? "ON" : "OFF");
    } else if (parts >= 2 && seat != 0 && strcmp(verb, "ota") == 0) {
      oarSendCommand(seat, CMD_ENTER_OTA, (uint16_t)arg);
      io.printf("Sent ENTER_OTA to %s\n", who);
    } else if (parts >= 2 && seat != 0 && strcmp(verb, "exit") == 0) {
      oarSendCommand(seat, CMD_EXIT_OTA);
      io.printf("Sent EXIT_OTA to %s\n", who);
    } else if (parts >= 2 && seat != 0 && strcmp(verb, "tare") == 0) {
      uint16_t what = TARE_IMU | TARE_FORCE;
      if (strcmp(extra, "imu") == 0) what = TARE_IMU;
      else if (strcmp(extra, "force") == 0) what = TARE_FORCE;
      oarSendCommand(seat, CMD_TARE, what);
      io.printf("Sent TARE (%s) to %s\n", what == TARE_IMU ? "imu" : what == TARE_FORCE ? "force" : "imu+force", who);
    } else if (parts >= 2 && seat != 0 && strcmp(verb, "reboot") == 0) {
      oarSendCommand(seat, CMD_REBOOT);
      io.printf("Sent REBOOT to %s\n", who);
    } else {
      io.println("Commands: ota <seat|all> [seconds] | exit <seat|all> | reboot <seat|all> | "
                 "tare <seat|all> [imu|force] | status | mon | gps [on|off]");
    }
  }
}

} // namespace Rowing
