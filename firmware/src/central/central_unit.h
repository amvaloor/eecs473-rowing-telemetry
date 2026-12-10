// central_unit.h
#pragma once

#include "rowing_protocol.h"
#include "rowing_softap.h"
#include <Arduino.h>
#include <WiFiUdp.h>
#include <cstddef>
#include <cstdint>

namespace Rowing {

/// Maximum number of rowers (oar units) the central unit tracks.
constexpr size_t MAX_ROWERS = 8;

/// Latest telemetry the central keeps for one seat.
struct OarTelemetry {
  float force = 0.0f; // blade force (lbs)
  float angle = 0.0f; // sweep (catch/finish) angle (deg)
};

class CentralUnit {
private:
  SoftAP ap;
  WiFiUDP udp;

public:
  /**
   * @brief Create a unified network manager
   *
   * @param ap_ssid Name of wifi network to be hosted
   * @param ap_pwd Password for wifi network to be hosted
   */
  CentralUnit(const char *ap_ssid, const char *ap_pwd);

  /**
   * @brief Begin hosting the wifi network and the telemetry UDP socket
   *
   * @return True if success
   */
  bool begin();

  /**
   * @brief Stop wifi network and data processing
   *
   * @return True if success
   */
  bool stop();

  /**
   * @brief Run background tasks (expires stale seat packets)
   */
  void process();

  /**
   * @brief Send packet to coach units
   *
   * @return True if success
   */
  bool send_packet();

  /**
   * @brief Get most recent packet from a specified oar unit
   *
   * @param node_id Seat number, 1..MAX_ROWERS
   * @param p Receives the telemetry
   *
   * @return True if a fresh packet exists for that seat
   */
  bool get_packet(int node_id, OarTelemetry &p);

  /**
   * @brief Get packets from all oar units (stale seats are zeroed)
   *
   * @param ps The array into which the data should be copied
   * @param size Number of elements ps can hold
   *
   * @return True if success
   */
  bool get_all_packets(OarTelemetry *ps, uint32_t size);

  /**
   * @brief Registers a coach unit
   *
   * @param mac_addr The MAC address of the coach unit
   *
   * @return True if success
   */
  bool register_coach(const uint8_t *mac_addr);

  /**
   * @brief Registers an oar unit in the next free seat slot
   *
   * @param mac_addr The MAC address of the oar unit
   *
   * @return True if success (or already registered)
   */
  bool register_oar(const uint8_t *mac_addr);

  /**
   * @brief Gets the MAC address registered at a seat slot
   *
   * @param seat_index 0-based seat index
   * @param out_mac Receives the 6-byte MAC
   *
   * @return True if that slot is registered
   */
  bool get_oar_mac(size_t seat_index, uint8_t out_mac[6]) const;

  /**
   * @brief Finds the seat slot registered for a MAC address
   *
   * @return 0-based seat index, or -1 if not registered
   */
  int find_oar_index(const uint8_t *mac_addr) const;

  /**
   * @brief Stores telemetry from a registered oar (call from the ESP-NOW
   * receive callback)
   *
   * @return True if the MAC is a registered oar
   */
  bool ingest_oar_packet(const uint8_t *mac_addr, const OarTelemetry &p);

  /**
   * @brief Gets the channel used to host the network
   *
   * @return Wifi channel
   */
  uint8_t get_chan() const;

  /**
   * @brief Checks if wifi network is currently active
   *
   * @return True if active
   */
  bool is_active() const;

  /**
   * @brief Gets number of connected clients
   *
   * @return Number of connected clients
   */
  uint8_t get_client_count() const;

  /**
   * @brief Reads one raw UDP datagram (null-terminated) into msg
   *
   * @return Number of bytes read, 0 if nothing was waiting
   */
  int rower_data_receive(char *msg, int msg_len);

  /**
   * @brief Polls UDP for a phone message shaped like
   * {"user":1,"message":"hello"}
   *
   * @param out_user Target rower, 1..MAX_ROWERS
   * @param out_msg Receives the message text
   * @param out_msg_len Size of out_msg
   *
   * @return True if a valid message was read
   */
  bool poll_phone_message(int &out_user, char *out_msg, size_t out_msg_len);

  /**
   * @brief Broadcasts per-rower telemetry as JSON over UDP, and to the coach
   * over ESP-NOW if one is registered
   *
   * @return True if success
   */
  bool rower_data_send(const float angles[MAX_ROWERS],
                       const float forces[MAX_ROWERS],
                       const bool active[MAX_ROWERS], double lat, double lon);
};
// ---------------------------------------------------------------------
// Oar control (formerly central_oar_control.h)
//
//   - commands to oars over ESP-NOW (enter/exit OTA window, reboot, tare)
//   - a table of oar status (state, IP, firmware version, rollback flag)
//   - a small serial console to drive it from the laptop
//
// Usage from the Central's .cpp:
//   1. After esp_now_init():                 Rowing::oarControlBegin();
//   2. First line of the ESP-NOW receive callback:
//        if (Rowing::oarControlHandlePacket(mac, data, len)) return;
//   3. In loop():                            Rowing::oarControlConsole();
// ---------------------------------------------------------------------

/// Highest seat number tracked in the oar status table.
constexpr uint8_t OAR_MAX_SEATS = 16;
static_assert(MAX_ROWERS <= OAR_MAX_SEATS, "MAX_ROWERS exceeds OAR_MAX_SEATS");

struct OarRecord {
  bool seen;
  uint32_t lastSeenMs;
  uint8_t mac[6];
  rowing_status_t status;
};

/// Toggled by the "mon" console command: print every telemetry packet.
extern volatile bool g_oarMonitor;

/// Toggled by the "gps [on|off]" console command: print GPS debug output.
extern volatile bool g_gpsDebug;

/// Human-readable name for an OarState value.
const char *oarStateName(uint8_t s);

/// Adds the ESP-NOW broadcast peer used for oar commands. Call once after
/// esp_now_init().
bool oarControlBegin();

/// Broadcasts a command to one seat (or ROWING_SEAT_ALL). Broadcasts aren't
/// ACKed, so it's repeated; the oar ignores repeats with the same seq.
void oarSendCommand(uint8_t seat, RowingCommand cmd, uint16_t arg = 0);

/// Handles an oar status packet. Returns true if the packet was a status
/// packet (the caller should stop processing it).
bool oarControlHandlePacket(const uint8_t *mac, const uint8_t *data, int len);

/// Prints the oar status table to Serial.
void oarPrintTable();

/// Serial console. Commands (seat = number or "all"):
///   ota <seat> [seconds]    open OTA window (default 300 s)
///   exit <seat>             close OTA window
///   reboot <seat>
///   tare <seat> [imu|force] zero IMU angles and/or force (default both)
///   status                  print oar table
///   mon                     toggle per-packet telemetry printing
///   gps [on|off]            toggle GPS debug printing
void oarControlConsole(Stream &io = Serial);

} // namespace Rowing
