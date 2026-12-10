// coach.cpp - Coach unit
//
// Receives the Central's telemetry JSON over ESP-NOW and writes it to USB
// serial (115200 baud), one JSON object per line, for the Android app.
//
// Setup:
//   1. Flash this, open the serial monitor, copy the "Coach STA MAC" line.
//   2. In src/central/central.cpp set COACH_MAC to that MAC and
//      ENABLE_COACH_SEND = true, then reflash the Central.
#include "coach_unit.h"
#include <Arduino.h>

// Channel the Central's SoftAP normally uses. If it's elsewhere, the coach
// finds it by scanning.
constexpr uint8_t CENTRAL_CHANNEL = 1;

// nullptr accepts telemetry JSON from any sender. To accept only the
// Central, pass its STA MAC (printed by the Central at boot), e.g.:
//   constexpr uint8_t CENTRAL_MAC[6] = {0x48, 0xAF, 0xF3, 0x6A, 0xB4, 0xCC};
//   Rowing::CoachUnit coach(115200, CENTRAL_MAC);
Rowing::CoachUnit coach(115200, nullptr);

void setup() {
  if (!coach.begin(CENTRAL_CHANNEL)) {
    Serial.println("Coach: failed to start ESP-NOW");
  }
}

void loop() {
  coach.process();
  delay(1);
}
