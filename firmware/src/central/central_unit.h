// central_unit.h
#pragma once
#include "rowing_softap.h"
#include <WiFiUdp.h>
#include <cstdint>
#include <string>

namespace Rowing {

constexpr size_t MAX_ROWERS = 8;

struct OarTelemetry {
  float force = 0.0f;
  float angle = 0.0f;
};

class CentralUnit {
private:
  SoftAP ap;
  WiFiUDP udp;
  uint8_t channel = 1;
  int imu_tare = 0;

public:
  /**
   * @brief Create a unified network manager
   *
   * @param ap_ssid Name of wifi network to be hosted
   * @param ap_pwd Password for wifi network to be hosted
   *
   * @return A Network object
   */
  CentralUnit(const char *ap_ssid, const char *ap_pwd);

  /**
   * @brief Begin hosting wifi network if needed and processing data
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
   * @brief Run background tasks and process data
   */
  void process();

  /**
   * @brief Send packet to coach units
   *
   * @return True if success
   */
  bool send_packet();

  /**
   * @brief Get most recent telemetry from a specified oar unit (1-based seat
   * ID)
   *
   * @param node_id Seat number (1..8)
   * @param p Output struct receiving latest telemetry
   *
   * @return True if seat has fresh data
   */
  bool get_packet(int node_id, OarTelemetry &p);

  /**
   * @brief Get telemetry slots for up to `size` oar units
   *
   * @param ps Array receiving telemetry entries
   * @param size Number of elements `ps` can hold
   *
   * @return True if success
   */
  bool get_all_packets(OarTelemetry *ps, uint32_t size);

  /**
   * @brief Registers a coach unit
   *
   * @param mac_addr 6-byte MAC address of the coach unit
   *
   * @return True if success
   */
  bool register_coach(const uint8_t *mac_addr);

  /**
   * @brief Registers an oar unit (up to MAX_ROWERS)
   *
   * @param mac_addr 6-byte MAC address of the oar unit
   *
   * @return True if success
   */
  bool register_oar(const uint8_t *mac_addr);

  /**
   * @brief Find registered seat index (0..MAX_ROWERS-1) for a MAC address
   *
   * @param mac_addr 6-byte MAC address
   *
   * @return Seat index 0..7, or -1 if unrecognized
   */
  int find_oar_index(const uint8_t *mac_addr) const;

  /**
   * @brief Store incoming telemetry for a registered oar MAC address
   *
   * @param mac_addr 6-byte MAC address of the sender
   * @param p Latest oar telemetry
   *
   * @return True if MAC is registered and stored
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

  int rower_data_receive(char *msg, int msg_len);

  bool rower_data_send(float force, float angle, double lat, double lon);

  bool rower_data_send(const float angles[MAX_ROWERS],
                       const float forces[MAX_ROWERS],
                       const bool active[MAX_ROWERS], double lat, double lon);
};

} // namespace Rowing
