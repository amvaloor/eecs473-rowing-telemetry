// central_unit.h
#pragma once

#include "rowing_espnow.h"
#include "rowing_softap.h"
#include <WiFiUdp.h>
#include <cstdint>
#include <string>
namespace Rowing {
class CentralUnit {
private:
  //ESP_NOW esp;
  SoftAP ap;
  WiFiUDP udp;
  uint8_t channel;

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
   * @param channel Wifi channel to use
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
   * @brief Get most recent packet from a specified oar unit
   *
   * @param node_id The identification of the node from which to check the
   * packet
   * @param p The packet into which the collected data should be stored
   *
   * @return True if success
   */
  bool get_packet(int node_id, Packet &p);

  /**
   * @brief Get packets from all oar units
   *
   * @param ps The array into which the data should be copied
   * @param size Number of elements ps can hold
   *
   * @return True if success
   */
  bool get_all_packets(Packet *ps, uint32_t size);

  /**
   * @brief Registers a coach unit
   *
   * @param mac_addr The MAC address of the coach unit in the form of an array
   *
   * @return True if success
   */
  bool register_coach(const uint8_t *mac_addr);

  /**
   * @brief Registers an oar unit
   *
   * @param mac_addr The MAC address of the oar unit in the form of an array
   *
   * @return True if success
   */
  bool register_oar(const uint8_t *mac_addr);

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

  bool rower_data_send(float force, float angle, float dist, float speed,
                       double lat, double lon);
};
} // namespace Rowing