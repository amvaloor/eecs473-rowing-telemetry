// rowing_softap.cpp
#include "rowing_softap.h"
#include <WiFi.h>
#include <cstdint>
#include <cstring>

namespace Rowing {

SoftAP::SoftAP(const char *ssid, const char *password) {
  this->ssid[0] = '\0';
  this->password[0] = '\0';

  if (ssid != nullptr) {
    strlcpy(this->ssid, ssid, sizeof(this->ssid));
  }
  if (password != nullptr) {
    strlcpy(this->password, password, sizeof(this->password));
  }
}

bool SoftAP::begin(uint8_t channel) {
  if (channel == 0) {
    channel = 1;
  }
  return WiFi.softAP(ssid, password, channel);
}

bool SoftAP::stop() {
  return WiFi.softAPdisconnect(true);
}

void SoftAP::process() {}

uint8_t SoftAP::get_chan() const {
  int ch = WiFi.channel();
  return (ch > 0) ? static_cast<uint8_t>(ch) : 0;
}

bool SoftAP::is_active() const {
  return WiFi.softAPIP() != IPAddress(0, 0, 0, 0);
}

uint8_t SoftAP::get_client_count() const {
  return static_cast<uint8_t>(WiFi.softAPgetStationNum());
}

} // namespace Rowing