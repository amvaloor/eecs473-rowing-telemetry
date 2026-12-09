#include "rowing_usb.h"
#include <Arduino.h>

namespace Rowing {

USB::USB(uint32_t baud_rate) : baud_rate(baud_rate) {}

bool USB::begin() {
  Serial.begin(baud_rate);
  return true;
}

bool USB::stop() {
  Serial.end();
  return true;
}

bool USB::write(char *data, uint32_t data_size) {
  if (data == nullptr || data_size == 0) {
    return false;
  }
  return Serial.write(reinterpret_cast<const uint8_t *>(data), data_size) == data_size;
}

} // namespace Rowing