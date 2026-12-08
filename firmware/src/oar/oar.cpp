#include <esp_now.h>
#include <WiFi.h>
#include "rowing_imu.h"
#include "HX711.h"

// ---- Lab test switches ----------------------------------------------------
// LOG_CSV = 1: print one compact CSV line per packet sent (same values the coach receives)
//              columns: t_ms,sweep_deg,force_N,feather_deg
// LOG_CSV = 0: original verbose debug prints
#define LOG_CSV         0
// SIMULATE_STROKE = 1: ignore the sensors for angle and force and send a synthetic stroke
//              (tests the ESP-NOW link, central unit, and coach/rower displays with no oar motion)
#define SIMULATE_STROKE 0
// ---------------------------------------------------------------------------

const int HX711_DOUT_PIN = 32;
const int HX711_SCK_PIN  = 33;

HX711 strain_amplifier;
float pounds = 0.0f;
float curr_strain = 0.0f;
float prev_strain = 0.0f;
float zero_offset = 0.0f;

const float strain_pounds_ratio      = 11899.0f; // PCB-mounted neck calibration (Gain 64)
const float DRIFT_DEADBAND_COUNTS    = 5950.0f;  // 0.50 lbs: ignore noise & slow drift below this
const float MAX_UNLOAD_OFFSET_COUNTS = 41650.0f; // 3.50 lbs: max residual clamp shift to auto-zero
const float STABLE_DELTA_COUNTS      = 500.0f;   // 0.04 lbs: max sample-to-sample jitter when still
const int   STABLE_SAMPLES_REQUIRED  = 60;       // 0.75 sec at 80 Hz before snapping offset to 0

// lever-arm geometry (inches from strain gauges)
const float CAL_LEVER_ARM_IN         = (36.20f + 36.75f) * 0.5f; // 36.475 in (center of strap where weights were hanging during cal)
const float BLADE_START_IN           = 36.75f; //closest point of blade to the strain gauges
const float BLADE_LENGTH_IN          = 21.375f;                  // 21 3/8 in
const float BLADE_COP_FRACTION       = 0.5f;                     // 0.5 = midpoint of blade
const float BLADE_LEVER_ARM_IN       = BLADE_START_IN + (BLADE_LENGTH_IN * BLADE_COP_FRACTION); // 47.4375 in
const float CAL_TO_BLADE_SCALE       = CAL_LEVER_ARM_IN / BLADE_LEVER_ARM_IN; // ~0.7689

int stable_count = 0;
bool is_squared = true; // Later: set from IMU y_angle (blade feather angle)

uint8_t centralAddress[] = {0x48, 0xAF, 0xF3, 0x6A, 0x72, 0xF4}; // verify 
using namespace Rowing;

typedef struct struct_message {
  int seat_number;
  float accZ;
  float gyroY;
  float x_angle; // how feathered the blade is, y-axis of the IMU
  float y_angle; // catch/finish angle, z-axis of the IMU
  float force;   // blade force (lbs)
} struct_message;

IMU imu;
struct_message myData;
esp_now_peer_info_t peerInfo;
unsigned long lastSendMs = 0;

void OnDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  // Keep Wi-Fi interrupt callback fast
  Serial.print("\r\nLast Packet Send Status:\t");
  Serial.println(status == ESP_NOW_SEND_SUCCESS ? "Delivery Success" : "Delivery Fail");
  Serial.printf("Seat: %d | Force: %.2f | AngleY: %.2f | GyroY: %.2f\n",
                myData.seat_number, myData.force, myData.y_angle, myData.gyroY);
}

void setup() {
  Serial.begin(115200);
  delay(200);

  if (!imu.begin()) {
    Serial.println("Error: IMU failed to initialize! Check wiring or address (0x4A / 0x4B).");
  } else {
    Serial.println("IMU successfully initialized.");
  }

  WiFi.mode(WIFI_STA);

  // Initialize HX711 at Gain 64
  strain_amplifier.begin(HX711_DOUT_PIN, HX711_SCK_PIN, 64);

  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
    return;
  }

  esp_now_register_send_cb(esp_now_send_cb_t(OnDataSent));

  memcpy(peerInfo.peer_addr, centralAddress, 6);
  peerInfo.channel = 0;
  peerInfo.encrypt = false;

  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("Failed to add peer");
    return;
  }

  Serial.println("Taring load cell—keep oar unloaded...");
  while (!strain_amplifier.is_ready()) {
    delay(10);
  }
  strain_amplifier.tare(20);
  zero_offset = 0.0f;
  prev_strain = 0.0f;
  Serial.println("Tare complete. Send 't' anytime to force manual zero.");

#if LOG_CSV
  // Everything after this line in the log is CSV data
  Serial.println("t_ms,sweep_deg,force_N,feather_deg");
#endif
}

void loop() {
  imu.update();
  myData.seat_number = 8;
  myData.accZ = imu.get_accY();
  myData.gyroY = imu.get_gyroZ() * -1;
  myData.y_angle = imu.get_sweep();
  myData.x_angle = imu.get_feather();
  
  is_squared = true;//(myData.gyroY >= 0.0f) && (myData.accZ > 9.0f) ? true : false;
  
  if (strain_amplifier.is_ready()) {
    curr_strain = strain_amplifier.get_value(1);
    float net_counts = curr_strain - zero_offset;

    // Track whether the oar is physically still or still bouncing/swinging
    if (fabs(curr_strain - prev_strain) < STABLE_DELTA_COUNTS) {
      stable_count++;
    } else {
      stable_count = 0;
    }

    // 1. Inside 0.5 lb deadband: absorb slow drift and output exact 0.00 lbs
    if (fabs(net_counts) < DRIFT_DEADBAND_COUNTS) {
      zero_offset = 0.95f * zero_offset + 0.05f * curr_strain;
      pounds = 0.0f;
    }
    // 2. Post-unload clamp offset (< 3.5 lbs) that has settled still for ~0.75 s: snap to 0
    else if (fabs(net_counts) < MAX_UNLOAD_OFFSET_COUNTS && stable_count >= STABLE_SAMPLES_REQUIRED) {
      zero_offset = curr_strain;
      pounds = 0.0f;
      stable_count = 0;
    }
    // 3. Active load (>= 0.5 lbs, or >= 3.5 lbs steady): freeze zero_offset and compute blade force
    else if (is_squared) {
      float cal_pounds = net_counts / strain_pounds_ratio;
      pounds = cal_pounds * CAL_TO_BLADE_SCALE; // Equivalent force at blade center (lbs)
    }
    
    else {
      pounds = 0.0f; // blade is feathered
    }

    myData.force = (pounds * 4.44822); //pounds to newtons conversion

#if LOG_CSV
    Serial.printf("Raw: %.0f | ZeroOff: %.0f | Net: %.0f | Pounds: %.2f\n",
                  curr_strain, zero_offset, curr_strain - zero_offset, pounds);
    Serial.printf("Z-axis Acceleration: %.2f | Sweep Speed: %.2f | Feather(X): %.2f | Sweep(Y): %.2f | Squared: %d\n",
                  myData.accZ, myData.gyroY, myData.x_angle, myData.y_angle, is_squared);
#endif

    prev_strain = curr_strain;
  }

  // Manual tare shortcut via Serial Monitor ('t')
  if (Serial.available() > 0) {
    char cmd = Serial.read();
    if (cmd == 't' || cmd == 'T') {
      strain_amplifier.tare(20);
      zero_offset = 0.0f;
      prev_strain = 0.0f;
      stable_count = 0;
      Serial.println("Manual tare complete.");
    }
    else if (cmd == 'i' || cmd == 'I') {
      imu.update(); // Pull latest quaternion before taring
      imu.tare();
      Serial.println("IMU tare complete (current orientation set as 0°).");
    }
    else if (cmd == 'a' || cmd == 'A') {
      strain_amplifier.tare(20);
      zero_offset = 0.0f;
      prev_strain = 0.0f;
      stable_count = 0;
      imu.update();
      imu.tare();
      Serial.println("Load cell + IMU tare complete.");
    }
  }

#if SIMULATE_STROKE
  // Synthetic stroke: 24 strokes/min = 2.5 s per stroke (1.0 s drive, 1.5 s recovery).
  // Sweep goes from catch (-55 deg) to finish (+35 deg) during the drive, then back with no force.
  // Force is a bell shape peaking at 400 N mid-drive.
  {
    const float T_STROKE = 2.5f;
    const float T_DRIVE  = 1.0f;
    float t = fmodf(millis() / 1000.0f, T_STROKE);
    if (t < T_DRIVE) {
      float u = t / T_DRIVE;                        // 0..1 through the drive
      myData.y_angle = -55.0f + 90.0f * u;
      float s = sinf(PI * u);
      myData.force = 400.0f * s * s;
    } else {
      float u = (t - T_DRIVE) / (T_STROKE - T_DRIVE); // 0..1 through the recovery
      myData.y_angle = 35.0f - 90.0f * u;
      myData.force = 0.0f;
    }
  }
#endif

  //sends at 77hz
  if (millis() - lastSendMs >= 13) {
    lastSendMs = millis();
    esp_now_send(centralAddress, (uint8_t *) &myData, sizeof(myData));
#if LOG_CSV
    // Same values that go over the air: t_ms, sweep angle, force (N), feather angle
    Serial.printf("%lu,%.2f,%.2f,%.2f\n", lastSendMs, myData.y_angle, myData.force, myData.x_angle);
#endif
  }

}