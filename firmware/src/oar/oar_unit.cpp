#include "oar_unit.h"
#include <WiFi.h>
#include <cstdio>
#include <cstring>
#include <esp_wifi.h>

namespace Rowing {

namespace {
constexpr int MAX_ESPNOW_FOLLOWERS = 8;
constexpr float LBS_TO_NEWTONS = 4.44822f;
} // namespace

OarUnit::OarUnit(int imuSda, int imuSdc, const OarUnitConfig& config)
  : _cfg(config),
    _imu(imuSda, imuSdc),
    _sg1(config.sg1Config),
    _sg2(config.sg2Config),
    _softAp(config.apSsid, config.apPassword),
    _usb(config.usbBaudRate) {
  _cfg.imuSdaPin = imuSda;
  _cfg.imuSdcPin = imuSdc;
  _telemetry.seat_number = _cfg.seatNumber;
}

OarUnit::OarUnit(const OarUnitConfig& config)
  : _cfg(config),
    _imu(),
    _sg1(config.sg1Config),
    _sg2(config.sg2Config),
    _softAp(config.apSsid, config.apPassword),
    _usb(config.usbBaudRate) {
  _telemetry.seat_number = _cfg.seatNumber;
}

OarUnit::~OarUnit() {
  stop();
}

void OarUnit::initWiFiStation(uint8_t channel) {
  _cfg.wifiChannel = channel;
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
}

bool OarUnit::begin(uint8_t channel) {
  _usb.begin();
  initWiFiStation(channel);

  bool ok = true;

  if (!_imu.begin()) {
    logUsbLine("Warning: IMU failed to initialize.\r\n");
    ok = false;
  } else {
    logUsbLine("IMU initialized.\r\n");
  }

  if (_cfg.sg1DoutPin >= 0 && _cfg.sg1SckPin >= 0) {
    _sg1.begin(_cfg.sg1DoutPin, _cfg.sg1SckPin, _cfg.hx711Gain);
  }
  if (_cfg.sg2DoutPin >= 0 && _cfg.sg2SckPin >= 0) {
    _sg2.begin(_cfg.sg2DoutPin, _cfg.sg2SckPin, _cfg.hx711Gain);
  }

  if (_cfg.sg1DoutPin >= 0 && _cfg.sg1SckPin >= 0) {
    logUsbLine("Taring strain gauge(s) - keep oar unloaded...\r\n");
    tare_strain(20);
    logUsbLine("Strain tare complete.\r\n");
  }

  if (!_esp.begin(channel, MAX_ESPNOW_FOLLOWERS)) {
    logUsbLine("Error: ESP-NOW failed to initialize.\r\n");
    ok = false;
  }

  if (_hasCentral) {
    if (!_esp.register_target(_centralMac)) {
      logUsbLine("Warning: Failed to register central MAC.\r\n");
      ok = false;
    }
  }

  if (_cfg.enableSoftAp) {
    if (!_softAp.begin(channel)) {
      logUsbLine("Warning: SoftAP failed to start.\r\n");
      ok = false;
    }
  }

  _active = ok;
  return _active;
}

bool OarUnit::stop() {
  bool espStopped = _esp.stop();
  bool apStopped = _cfg.enableSoftAp ? _softAp.stop() : true;
  bool imuStopped = _imu.stop();
  bool usbStopped = _usb.stop();
  _active = false;
  return espStopped && apStopped && imuStopped && usbStopped;
}

bool OarUnit::register_central(const uint8_t* mac_addr) {
  if (mac_addr == nullptr) {
    return false;
  }
  std::memcpy(_centralMac, mac_addr, sizeof(_centralMac));
  _hasCentral = true;
  return _esp.register_target(_centralMac);
}

uint8_t OarUnit::get_chan() const {
  if (_cfg.enableSoftAp && _softAp.is_active()) {
    return _softAp.get_chan();
  }
  return static_cast<uint8_t>(WiFi.channel());
}

bool OarUnit::is_active() const {
  return _active;
}

void OarUnit::tare_strain(uint8_t samples) {
  if (_cfg.sg1DoutPin >= 0 && _cfg.sg1SckPin >= 0) {
    _sg1.tare(samples);
  }
  if (_cfg.sg2DoutPin >= 0 && _cfg.sg2SckPin >= 0) {
    _sg2.tare(samples);
  }
  _telemetry.force_lbs = 0.0f;
  _telemetry.force_N = 0.0f;
}

void OarUnit::tare_imu() {
  _imu.update();
  _imu.tare();
  syncTelemetryFromSensors();
}

void OarUnit::tare_all(uint8_t strainSamples) {
  tare_strain(strainSamples);
  tare_imu();
}

float OarUnit::computeCombinedForceLbs() const {
  const bool hasSg1 = (_cfg.sg1DoutPin >= 0 && _cfg.sg1SckPin >= 0);
  const bool hasSg2 = (_cfg.sg2DoutPin >= 0 && _cfg.sg2SckPin >= 0);

  if (hasSg1 && hasSg2) {
    return _sg1.getForcePounds() + _sg2.getForcePounds();
  }
  if (hasSg1) {
    return _sg1.getForcePounds();
  }
  if (hasSg2) {
    return _sg2.getForcePounds();
  }
  return 0.0f;
}

void OarUnit::syncTelemetryFromSensors() {
  _telemetry.seat_number = _cfg.seatNumber;
  _telemetry.accX = _imu.get_accX();
  _telemetry.accY = _imu.get_accY();
  _telemetry.accZ = _imu.get_accZ();
  _telemetry.gyroX = _imu.get_gyroX();
  _telemetry.gyroY = _imu.get_gyroY();
  _telemetry.gyroZ = _imu.get_gyroZ();
  _telemetry.sweep_deg = _imu.get_sweep();
  _telemetry.elevation_deg = _imu.get_elevation();
  _telemetry.feather_deg = _imu.get_feather();
  _telemetry.force_lbs = computeCombinedForceLbs();
  _telemetry.force_N = _telemetry.force_lbs * LBS_TO_NEWTONS;
}

bool OarUnit::update() {
  const bool imuUpdated = _imu.update();

  // Preserve blade-squared gate behavior from oar.cpp
  _telemetry.is_squared = true;

  bool sg1Updated = false;
  bool sg2Updated = false;

  if (_cfg.sg1DoutPin >= 0 && _cfg.sg1SckPin >= 0) {
    sg1Updated = _sg1.update(_telemetry.is_squared);
  }
  if (_cfg.sg2DoutPin >= 0 && _cfg.sg2SckPin >= 0) {
    sg2Updated = _sg2.update(_telemetry.is_squared);
  }

  syncTelemetryFromSensors();
  return imuUpdated || sg1Updated || sg2Updated;
}

bool OarUnit::send_packet() {
  if (!_hasCentral) {
    return false;
  }

  // Construct a Packet matching your Rowing::Packet definition once fields are added.
  // Until Rowing::Packet has fields defined, we verify central registration and
  // call _esp.send_packet(pkt) when ready.
  Packet pkt{};
  return _esp.send_packet(pkt);
}

void OarUnit::handleSerialCommands() {
  while (Serial.available() > 0) {
    const char cmd = static_cast<char>(Serial.read());
    if (cmd == 't' || cmd == 'T') {
      tare_strain(20);
      logUsbLine("Manual strain tare complete.\r\n");
    } else if (cmd == 'i' || cmd == 'I') {
      tare_imu();
      logUsbLine("Manual IMU tare complete.\r\n");
    } else if (cmd == 'a' || cmd == 'A') {
      tare_all(20);
      logUsbLine("Load cell + IMU tare complete.\r\n");
    }
  }
}

void OarUnit::logUsbLine(const char* line) {
  if (line == nullptr) {
    return;
  }
  char buf[160];
  std::snprintf(buf, sizeof(buf), "%s", line);
  _usb.write(buf, static_cast<uint32_t>(std::strlen(buf)));
}

void OarUnit::process() {
  update();
  handleSerialCommands();

  if (_cfg.enableSoftAp) {
    _softAp.process();
    if (_softAp.is_active() && _softAp.get_client_count() > 0) {
      char jsonBuf[160];
      std::snprintf(jsonBuf, sizeof(jsonBuf),
                    "{\"seat\":%d,\"force_N\":%.2f,\"sweep\":%.2f,\"feather\":%.2f}",
                    _telemetry.seat_number,
                    _telemetry.force_N,
                    _telemetry.sweep_deg,
                    _telemetry.feather_deg);
      _softAp.broadcastString(String(jsonBuf));
    }
  }

  const uint32_t now = millis();
  if (now - _lastSendMs >= _cfg.sendIntervalMs) {
    _lastSendMs = now;
    send_packet();
  }
}

float OarUnit::get_accX() const { return _telemetry.accX; }
float OarUnit::get_accY() const { return _telemetry.accY; }
float OarUnit::get_accZ() const { return _telemetry.accZ; }
float OarUnit::get_gyroX() const { return _telemetry.gyroX; }
float OarUnit::get_gyroY() const { return _telemetry.gyroY; }
float OarUnit::get_gyroZ() const { return _telemetry.gyroZ; }
float OarUnit::get_sweep() const { return _telemetry.sweep_deg; }
float OarUnit::get_elevation() const { return _telemetry.elevation_deg; }
float OarUnit::get_feather() const { return _telemetry.feather_deg; }

int OarUnit::get_force() {
  return static_cast<int>(_telemetry.force_N);
}

float OarUnit::get_force_newtons() const {
  return _telemetry.force_N;
}

const OarTelemetry& OarUnit::get_telemetry() const {
  return _telemetry;
}

} // namespace Rowing


