// rowing_softap.cpp
#include "rowing_softap.h"
#include "stdlib_noniso.h"
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFi.h>
#include <cstdint>
#include <cstring>
#include <string>

namespace Rowing {
SoftAP::SoftAP(const char *ssid, const char *password) {
this->ssid[0] = '\0';
if (ssid != nullptr) {
  strncpy(this->ssid, ssid, sizeof(this->ssid) - 1);
  this->ssid[sizeof(this->ssid) - 1] = '\0';
}

this->password[0] = '\0';
if (password != nullptr) {
  strncpy(this->password, password, sizeof(this->password) - 1);
  this->password[sizeof(this->password) - 1] = '\0';
}
  w = new WebServer(80);
  ws = new WebSocketsServer(81);
}

SoftAP::~SoftAP() {
  delete w;
  delete ws;
}

bool SoftAP::begin(uint8_t channel) {
  if (!WiFi.softAP(ssid, password, channel)) {
    return false;
  }
  w->begin();

  ws->begin();

  return true;
}

bool SoftAP::stop() { return WiFi.softAPdisconnect(true); }

void SoftAP::process() {
  if (w)
    w->handleClient();
  if (ws)
    ws->loop();
}

uint8_t SoftAP::get_chan() const { return WiFi.channel(); }

bool SoftAP::is_active() const {
  return WiFi.softAPIP() != IPAddress(0, 0, 0, 0);
}

uint8_t SoftAP::get_client_count() const { return WiFi.softAPgetStationNum(); }
void SoftAP::broadcastCounter(int counter) {
  if (ws) {
    ws->broadcastTXT(String(counter).c_str());
  }
}
void SoftAP::broadcastString(String message) {
    if (ws) {
      ws->broadcastTXT(message);
    }
  }
} // namespace Rowing