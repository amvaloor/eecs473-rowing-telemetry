#include "central_unit.h"
#include <Arduino.h>
#include <WiFi.h>

Rowing::CentralUnit cu("RowingTelemetry", "RowingPassword");

void setup() {
  // Initialization code

  Serial.begin(115200);
  delay(200);

  cu.begin();

  Serial.println("I got here in the code yippee");
}

void loop() {
  // Main execution loop
  char buf[10];
  cu.rower_data_receive(buf, 10);
  static int force = 0;
  static int angle = 0;
  static int dist = 0;
  static int speed = 0;
  static double lat = 42.2776;
  static double lon = -83.7409;

  static unsigned long lastSend = 0;
  if (millis() - lastSend >= 50) {
    lastSend = millis();
    cu.rower_data_send(force, angle, dist, speed, lat, lon);
    force = (force + 20) % 900;
    angle = (angle + 20) % 800;
    dist += speed;
    speed = random(10);
    lat -= 0.001;
    lon += 0.001;
  }

  uint8_t num = WiFi.getMode();

  if(num == 3 || num == 2){
    Serial.println("I am working");
  } else {
    Serial.println("I'm probably not working");
  }

  delay(1000);


  delay(2);
}
