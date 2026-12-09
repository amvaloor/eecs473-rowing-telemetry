#pragma once

#include <Arduino.h>
#include <cstdint>
#include "rowing_espnow.h"
#include "rowing_imu.h"
#include "rowing_softap.h"
#include "rowing_strain_gauge.h"
#include "rowing_usb.h"

namespace Rowing {

struct OarUnitConfig {
  int seatNumber = 8;
  uint8_t wifiChannel = 1;

  // I2C pins for BNO08x IMU (-1 uses default hardware I2C)
  int imuSdaPin = -1;
  int imuSdcPin = -1;

  // HX711 pins and gain for primary (sg1) and secondary (sg2) strain gauges
  int sg1DoutPin = 32;
  int sg1SckPin  = 33;
  int sg2DoutPin = -1; // Set to valid GPIO if a second strain gauge is wired
  int sg2SckPin  = -1;
  uint8_t hx711Gain = 64;

  // Optional status/debug SoftAP & USB serial logging
  bool enableSoftAp = false;
  const char* apSsid = "Rowing-OarUnit";
  const char* apPassword = nullptr;
  uint32_t usbBaudRate = 115200;

  // Packet transmit interval (~77 Hz in original oar.cpp -> 13 ms)
  uint32_t sendIntervalMs = 13;

  StrainConfig sg1Config{};
  StrainConfig sg2Config{};
};

struct OarTelemetry {
  int seat_number = 0;
  float accX = 0.0f;
  float accY = 0.0f;
  float accZ = 0.0f;
  float gyroX = 0.0f;
  float gyroY = 0.0f;
  float gyroZ = 0.0f;
  float sweep_deg = 0.0f;
  float elevation_deg = 0.0f;
  float feather_deg = 0.0f;
  float force_lbs = 0.0f;
  float force_N = 0.0f;
  bool is_squared = true;
};

class OarUnit {
private:
  OarUnitConfig _cfg;

  ESP_NOW _esp;
  IMU _imu;
  StrainGauge _sg1;
  StrainGauge _sg2;
  SoftAP _softAp;
  USB _usb;

  OarTelemetry _telemetry{};
  bool _active = false;
  bool _hasCentral = false;
  uint8_t _centralMac[6]{0};
  uint32_t _lastSendMs = 0;

  // Helper methods
  void initWiFiStation(uint8_t channel);
  float computeCombinedForceLbs() const;
  void syncTelemetryFromSensors();
  void handleSerialCommands();
  void logUsbLine(const char* line);

public:
  /**
   * @brief Create an OarUnit with explicit IMU I2C pins and optional full config
   */
  explicit OarUnit(int imuSda, int imuSdc, const OarUnitConfig& config = OarUnitConfig());

  /**
   * @brief Create an OarUnit with default IMU pins and optional full config
   */
  explicit OarUnit(const OarUnitConfig& config = OarUnitConfig());

  ~OarUnit();

  /**
   * @brief Initialize IMU, strain gauges, USB, ESP-NOW, and optional SoftAP
   * @param channel Wi-Fi channel to use (must match SoftAP / central)
   * @return True if core subsystems initialize successfully
   */
  bool begin(uint8_t channel);

  /**
   * @brief Stop ESP-NOW, SoftAP, IMU, and USB subsystems
   * @return True if stopped cleanly
   */
  bool stop();

  /**
   * @brief Run background tasks: poll sensors, handle serial commands, process SoftAP, send packets
   */
  void process();

  /**
   * @brief Send current telemetry packet to the registered central unit
   * @return True if packet was dispatched
   */
  bool send_packet();

  /**
   * @brief Register the MAC address of the central unit
   * @param mac_addr 6-byte MAC address array
   * @return True if registration succeeds
   */
  bool register_central(const uint8_t* mac_addr);

  /**
   * @brief Get the Wi-Fi channel currently in use
   */
  uint8_t get_chan() const;

  /**
   * @brief Check if the unit is active
   */
  bool is_active() const;

  /**
   * @brief Read latest IMU and strain gauge values into telemetry state
   * @return True if at least one sensor updated
   */
  bool update();

  // Tare helpers
  void tare_strain(uint8_t samples = 20);
  void tare_imu();
  void tare_all(uint8_t strainSamples = 20);

  // Accessors matching oar_unit.h + helpful angle/telemetry getters
  float get_accX() const;
  float get_accY() const;
  float get_accZ() const;
  float get_gyroX() const;
  float get_gyroY() const;
  float get_gyroZ() const;
  float get_sweep() const;
  float get_elevation() const;
  float get_feather() const;
  int get_force();
  float get_force_newtons() const;
  const OarTelemetry& get_telemetry() const;
};

} // namespace Rowing
