// coach_unit.h
//
// Coach unit: receives the Central's telemetry JSON over ESP-NOW and writes
// it to the USB serial port, one JSON object per line, for the Android app
// (TelemetryViewModel.ingestTelemetryJson(line, TelemetryChannel.USB)):
//
//   {"latitude":42.2776,"longitude":-83.7409,"rowers":{"r1":{"angle":12.3,"force":45.6}}}
//
// The Central only sends to the coach when it has the coach's STA MAC
// registered (central.cpp: COACH_MAC + ENABLE_COACH_SEND). The coach prints
// its MAC at boot.
#pragma once

#include "rowing_usb.h"
#include <cstddef>
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace Rowing {

/// Largest ESP-NOW payload (ESP_NOW_MAX_DATA_LEN on Arduino-ESP32 2.x).
constexpr size_t COACH_MAX_PAYLOAD = 250;

class CoachUnit {
public:
  /**
   * @brief Create a new CoachUnit
   *
   * @param baud_rate USB serial baud rate
   * @param central_mac If non-null, only accept packets from this MAC (the
   * Central's STA MAC). Null accepts telemetry JSON from any sender.
   */
  explicit CoachUnit(uint32_t baud_rate = 115200,
                     const uint8_t *central_mac = nullptr);

  /**
   * @brief Start USB serial, the radio (STA, not connected) and ESP-NOW
   *
   * @param start_channel First channel to listen on (the Central's usual one)
   *
   * @return True if success
   */
  bool begin(uint8_t start_channel = 1);

  /**
   * @brief Stop ESP-NOW and USB serial
   *
   * @return True if success
   */
  bool stop();

  /**
   * @brief Call from loop(): runs the channel search and writes every
   * received JSON payload to USB
   */
  void process();

  /**
   * @brief Send any queued packets to the laptop/phone via USB
   *
   * @return Number of lines written
   */
  uint32_t send_data();

  /// True once telemetry is arriving on the current channel.
  bool is_locked() const;

  /// Channel the radio is currently on.
  uint8_t get_chan() const;

  /// Lines written to USB since begin().
  uint32_t forwarded_count() const;

  /// Packets dropped because the queue was full or the USB write failed.
  uint32_t dropped_count() const;

  /// Called by the ESP-NOW receive callback (Wi-Fi task). Not for user code.
  void on_receive(const uint8_t *mac, const uint8_t *data, int len);

private:
  struct Frame {
    uint8_t len;
    char data[COACH_MAX_PAYLOAD];
  };

  enum class RadioState : uint8_t { SEARCHING, LOCKED };

  void set_channel(uint8_t ch);
  void service_channel();

  USB usb;
  uint8_t central_mac[6];
  bool filter_by_mac;

  QueueHandle_t queue = nullptr;
  bool started = false;

  RadioState state = RadioState::SEARCHING;
  volatile uint8_t channel = 1;
  volatile uint32_t last_rx_ms = 0;  // written in the Wi-Fi task
  uint32_t last_hop_ms = 0;

  uint32_t forwarded = 0;
  volatile uint32_t dropped = 0;
};

} // namespace Rowing
