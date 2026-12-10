// central_unit.h
#pragma once
#include "rowing_softap.h"
#include <WiFiUdp.h>
#include <cstddef>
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
  CentralUnit(const char *ap_ssid, const char *ap_pwd);

  bool begin();
  bool stop();
  void process();
  bool send_packet();

  bool get_packet(int node_id, OarTelemetry &p);
  bool get_all_packets(OarTelemetry *ps, uint32_t size);

  bool register_coach(const uint8_t *mac_addr);
  bool register_oar(const uint8_t *mac_addr);
  bool get_oar_mac(size_t seat_index, uint8_t out_mac[6]) const;
  int find_oar_index(const uint8_t *mac_addr) const;
  bool ingest_oar_packet(const uint8_t *mac_addr, const OarTelemetry &p);

  uint8_t get_chan() const;
  bool is_active() const;
  uint8_t get_client_count() const;

  int rower_data_receive(char *msg, int msg_len);
  bool poll_phone_message(int &out_user, char *out_msg, size_t out_msg_len);

  bool rower_data_send(float force, float angle,
                       double lat, double lon);

  bool rower_data_send(const float angles[MAX_ROWERS],
                       const float forces[MAX_ROWERS],
                       const bool active[MAX_ROWERS],
                       double lat, double lon);
};

} // namespace Rowing