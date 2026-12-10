// coach_unit.cpp
#include "coach_unit.h"

#include <Arduino.h>
#include <WiFi.h>
#include <cstring>
#include <esp_now.h>
#include <esp_wifi.h>

// Set to 1 (e.g. build_flags = -DCOACH_DEBUG=1) to print channel hops.
// Keep it 0 for the app: every non-JSON line is a parse error there.
#ifndef COACH_DEBUG
#define COACH_DEBUG 0
#endif

namespace Rowing {

namespace {

constexpr uint8_t MAX_CHANNEL = 13;
constexpr uint32_t CHANNEL_DWELL_MS = 350;  // Central sends every 100 ms
constexpr uint32_t RX_TIMEOUT_MS = 3000;    // silence this long -> search again
constexpr UBaseType_t QUEUE_DEPTH = 16;

CoachUnit *s_instance = nullptr;

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (s_instance != nullptr) {
    s_instance->on_receive(info != nullptr ? info->src_addr : nullptr, data, len);
  }
}
#else
void onDataRecv(const uint8_t *mac, const uint8_t *data, int len) {
  if (s_instance != nullptr) {
    s_instance->on_receive(mac, data, len);
  }
}
#endif

} // namespace

CoachUnit::CoachUnit(uint32_t baud_rate, const uint8_t *central_mac)
    : usb(baud_rate), central_mac{0}, filter_by_mac(central_mac != nullptr) {
  if (central_mac != nullptr) {
    memcpy(this->central_mac, central_mac, 6);
  }
}

bool CoachUnit::begin(uint8_t start_channel) {
  if (started) {
    return true;
  }
  if (start_channel < 1 || start_channel > MAX_CHANNEL) {
    start_channel = 1;
  }

  usb.begin();

  queue = xQueueCreate(QUEUE_DEPTH, sizeof(Frame));
  if (queue == nullptr) {
    return false;
  }

  // STA mode, not connected: ESP-NOW only, channel set by hand.
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, true);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);  // power save makes the radio miss packets
  set_channel(start_channel);

  if (esp_now_init() != ESP_OK) {
    vQueueDelete(queue);
    queue = nullptr;
    return false;
  }
  s_instance = this;
  esp_now_register_recv_cb(onDataRecv);

  state = RadioState::SEARCHING;
  last_rx_ms = 0;
  last_hop_ms = millis();
  forwarded = 0;
  dropped = 0;
  started = true;

  Serial.printf("Coach STA MAC: %s (put this in central.cpp COACH_MAC)\n",
                WiFi.macAddress().c_str());
  Serial.printf("Coach listening for the Central, starting on channel %u\n",
                channel);
  return true;
}

bool CoachUnit::stop() {
  if (!started) {
    return true;
  }
  esp_now_unregister_recv_cb();
  esp_now_deinit();
  s_instance = nullptr;
  started = false;
  if (queue != nullptr) {
    vQueueDelete(queue);
    queue = nullptr;
  }
  usb.stop();
  return true;
}

void CoachUnit::on_receive(const uint8_t *mac, const uint8_t *data, int len) {
  // Runs in the Wi-Fi task: copy and get out.
  if (!started || data == nullptr || len <= 0 || queue == nullptr) {
    return;
  }
  if (filter_by_mac && (mac == nullptr || memcmp(mac, central_mac, 6) != 0)) {
    return;
  }
  // Only telemetry JSON. The Central also broadcasts binary oar commands
  // (rowing_command_t), which every listener on the channel hears.
  if (data[0] != '{' || len > static_cast<int>(COACH_MAX_PAYLOAD)) {
    return;
  }

  last_rx_ms = millis();

  Frame f;
  f.len = static_cast<uint8_t>(len);
  memcpy(f.data, data, len);
  if (xQueueSend(queue, &f, 0) != pdTRUE) {
    dropped = dropped + 1;
  }
}

uint32_t CoachUnit::send_data() {
  if (!started || queue == nullptr) {
    return 0;
  }

  uint32_t lines = 0;
  Frame f;
  char line[COACH_MAX_PAYLOAD + 1];

  while (xQueueReceive(queue, &f, 0) == pdTRUE) {
    size_t n = f.len;
    // Drop trailing newline / CR / NUL / spaces the sender may include.
    while (n > 0 && (f.data[n - 1] == '\n' || f.data[n - 1] == '\r' ||
                     f.data[n - 1] == '\0' || f.data[n - 1] == ' ')) {
      n--;
    }
    if (n == 0) {
      continue;
    }
    // One object per line: no embedded line breaks.
    for (size_t i = 0; i < n; i++) {
      if (f.data[i] == '\n' || f.data[i] == '\r') {
        f.data[i] = ' ';
      }
    }
    memcpy(line, f.data, n);
    line[n] = '\n';

    if (usb.write(line, n + 1)) {
      forwarded++;
      lines++;
    } else {
      dropped = dropped + 1;
    }
  }
  return lines;
}

void CoachUnit::process() {
  if (!started) {
    return;
  }
  service_channel();
  send_data();
}

void CoachUnit::set_channel(uint8_t ch) {
  if (esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
    channel = ch;
  }
}

// The coach never transmits, so it can't use ACKs like the oar does.
// Instead: hop channels until telemetry arrives, then stay. If the Central
// goes quiet for RX_TIMEOUT_MS (off, rebooted onto another channel), search
// again.
void CoachUnit::service_channel() {
  uint32_t now = millis();
  // last_rx_ms is written in the Wi-Fi task and can be a few ms newer than
  // `now`; signed differences keep that from wrapping.
  uint32_t rx = last_rx_ms;

  if (state == RadioState::LOCKED) {
    if (WiFi.channel() != channel) {
      set_channel(channel);  // self-heal drift
    }
    if ((int32_t)(now - rx) > (int32_t)RX_TIMEOUT_MS) {
      state = RadioState::SEARCHING;
      last_hop_ms = now;
#if COACH_DEBUG
      Serial.println("Coach: no telemetry - searching channels...");
#endif
    }
    return;
  }

  // SEARCHING
  if (rx != 0 && (int32_t)(rx - last_hop_ms) > 0) {
    state = RadioState::LOCKED;
#if COACH_DEBUG
    Serial.printf("Coach: Central found on channel %u\n", channel);
#endif
    return;
  }
  if (now - last_hop_ms >= CHANNEL_DWELL_MS) {
    set_channel(channel % MAX_CHANNEL + 1);
    last_hop_ms = millis();
#if COACH_DEBUG
    Serial.printf("Coach: trying channel %u\n", channel);
#endif
  }
}

bool CoachUnit::is_locked() const { return state == RadioState::LOCKED; }

uint8_t CoachUnit::get_chan() const { return channel; }

uint32_t CoachUnit::forwarded_count() const { return forwarded; }

uint32_t CoachUnit::dropped_count() const { return dropped; }

} // namespace Rowing
