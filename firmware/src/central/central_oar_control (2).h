// =====================================================================
//  central_oar_control.h  -  drop into the Central Unit project
//
//  Gives the Central:
//    - commands to oars over ESP-NOW (enter/exit OTA window, reboot)
//    - a table of oar status (state, IP, firmware version, rollback flag)
//    - a tiny serial console to drive it from the laptop
//
//  Integration (Central's .cpp):
//    1. #include "rowing_protocol.h" and "central_oar_control.h"
//       (and delete the Central's own struct_message typedef)
//    2. After esp_now_init():         oarControlBegin();
//    3. First line of your ESP-NOW receive callback:
//         if (oarControlHandlePacket(mac, data, len)) return;
//       (mac = info->src_addr on Arduino-ESP32 v3.x)
//    4. In loop():                    oarControlConsole();
//
//  Include this header from ONE .cpp file only.
// =====================================================================
#pragma once
#include "rowing_protocol.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>

#define OAR_MAX_SEATS 16

struct OarRecord {
  bool seen;
  uint32_t lastSeenMs;
  uint8_t mac[6];
  rowing_status_t status;
};

static OarRecord g_oars[OAR_MAX_SEATS + 1];  // index = seat number
static volatile bool g_oarMonitor = false;   // "mon" console command toggles per-packet telemetry printing
static const uint8_t OAR_BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static const char *oarStateName(uint8_t s) {
  switch (s) {
    case OAR_NORMAL:      return "NORMAL";
    case OAR_SEARCHING:   return "SEARCHING";
    case OAR_OTA_JOINING: return "OTA_JOINING";
    case OAR_OTA_READY:   return "OTA_READY";
  }
  return "?";
}

// Call once after esp_now_init().
static bool oarControlBegin() {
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
static void oarSendCommand(uint8_t seat, RowingCommand cmd, uint16_t arg = 0) {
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
static bool oarControlHandlePacket(const uint8_t *mac, const uint8_t *data, int len) {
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

static void oarPrintTable() {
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
static void oarControlConsole(Stream &io = Serial) {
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
                 "tare <seat|all> [imu|force] | status | mon");
    }
  }
}
