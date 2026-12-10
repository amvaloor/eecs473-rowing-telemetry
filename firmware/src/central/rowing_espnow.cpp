#include "rowing_espnow.h"

namespace Rowing {
  ESP_NOW::ESP_NOW() {}

  ESP_NOW::~ESP_NOW() {}

  bool ESP_NOW::begin(uint8_t channel, int follower_count) {}

  bool ESP_NOW::stop() {}

  bool ESP_NOW::get_packet(int node_id, Packet &p) {}

  bool ESP_NOW::get_all_packets(Packet *ps, uint32_t size) {}

  bool ESP_NOW::send_packet(const Packet &p) {}

  bool ESP_NOW::register_target(const uint8_t *mac_addr) {}

  bool ESP_NOW::register_follower(const uint8_t *mac_addr) {}
} // namespace Rowing
