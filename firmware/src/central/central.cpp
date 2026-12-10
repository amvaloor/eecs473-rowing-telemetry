#include "central_unit.h"
#include "rowing_imu.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
uint8_t coachAddress[] = {0x48, 0xAF, 0xF3,
                          0x69, 0x9D, 0x94}; // verify these two addresses
uint8_t seat1Address[] = {0x48, 0xAF, 0xF3, 0x6A, 0x6E, 0x98};

// Structure example to receive data
// Must match the sender structure
typedef struct struct_message {
  int seat_number;
  float accZ;
  float gyroY;
  float x_angle; // how feathered the blade is, y-axis of the IMU
  float y_angle; // catch/finish angle, z-axis of the IMU
  float force;   // blade force (lbs)
} struct_message;

struct seat_state {
  struct_message data{};
  unsigned long last_seen = 0;
  bool active = false;
};

const int max_seats = 8;

seat_state seats[max_seats];

// callback function that will be executed when data is received
void OnDataRecv(const uint8_t *mac, const uint8_t *incomingData, int len) {
  if (len != sizeof(struct_message))
    return;

  struct_message incoming{};
  memcpy(&incoming, incomingData, sizeof(incoming));

  int idx =
}

esp_now_peer_info_t peerInfo;

// callback when data is sent
void OnDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  char macStr[18];
  Serial.print("Packet to: ");
  // Copies the sender mac address to a string
  snprintf(macStr, sizeof(macStr), "%02x:%02x:%02x:%02x:%02x:%02x", mac_addr[0],
           mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4], mac_addr[5]);
  Serial.print(macStr);
  Serial.print(" send status:\t");
  Serial.println(status == ESP_NOW_SEND_SUCCESS ? "Delivery Success"
                                                : "Delivery Fail");
}

Rowing::CentralUnit cu("RowingTelemetry", "RowingPassword");

void setup() {
  // Initialize Serial Monitor
  Serial.begin(115200);
  if (!cu.begin()) {
    Serial.println("Failed to start CentralUnit (SoftAP / UDP)");
    return;
  }

  // Set device as a Wi-Fi Station
  WiFi.mode(WIFI_AP_STA);
  esp_wifi_set_max_tx_power(78);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G |
                                         WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);

  Serial.print("SoftAP IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("Central STA MAC: ");
  Serial.println(WiFi.macAddress());
  Serial.print("Central Wi-Fi Channel: ");
  Serial.println(WiFi.channel());

  // Init ESP-NOW
  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
    return;
  }

  // // Once ESPNow is successfully Init, we will register for recv CB to
  // // get recv packer info
  esp_now_register_recv_cb(esp_now_recv_cb_t(OnDataRecv));

  esp_now_register_send_cb(esp_now_send_cb_t(OnDataSent));

  // // register peer
  peerInfo.channel = 0;
  peerInfo.encrypt = false;

  // register first peer
  memcpy(peerInfo.peer_addr, coachAddress, 6);
  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("Failed to add peer");
    return;
  }

  // register second peer
  memcpy(peerInfo.peer_addr, seat1Address, 6);
  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("Failed to add peer");
    return;
  }
}

void loop() {

  // Main execution loop
  char buf[10];
  cu.rower_data_receive(buf, 10);
  float force = myData.force;
  float angle = myData.y_angle;
  static int dist = 0;
  static int speed = 0;
  static double lat = 42.2776;
  static double lon = -83.7409;
  static unsigned long lastSend = 0;
  if (millis() - lastSend >= 13) {
    lastSend = millis();
    cu.rower_data_send(force, angle, dist, speed, lat, lon);
    dist += speed;
    speed = random(10);
    lat -= 0.001;
    lon += 0.001;
    // Serial.println("1");
  }
  // delay(2);

  // esp_err_t result = esp_now_send(0, (uint8_t *) &myData, sizeof(myData));

  // if (result == ESP_OK) {
  //   Serial.println("Sent with success");
  // }
  // else {
  //   Serial.println("Error sending the data");
  // }
  // delay(2000);
}
