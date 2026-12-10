// =====================================================================
//  Rowing Telemetry - Oar Unit
//
//  Normal operation : ESP-NOW only. Radio locked to the Central's channel.
//                     Nothing to "disconnect" from, so nothing to reconnect.
//  OTA              : Central sends CMD_ENTER_OTA -> oar joins the Central's
//                     Wi-Fi for a limited window, accepts an upload, then
//                     returns to ESP-NOW only (on timeout, failure or command).
//  Safety nets      : - channel search if the Central stops ACKing
//                     - task watchdog (hangs -> reboot)
//                     - firmware trial + automatic rollback after OTA
//                     - CMD_REBOOT / CMD_TARE (IMU and/or force) over ESP-NOW
//                     - IMU re-initialized automatically if its reports stop
//                     - 1 Hz status packet so the Central sees state/IP/version
// =====================================================================
#include "rowing_protocol.h"
#include "rowing_imu.h"
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <HX711.h>
#include <Preferences.h>
#include <WiFi.h>
#include <cmath>
#include <esp_now.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>

// --- Pin Definitions (Adjust to match your PCB/wiring) ---
#define HX711_DOUT_PIN 32
#define HX711_SCK_PIN  33
// IMU uses Rowing::IMU defaults (SDA 21, SCL 22, address 0x4B then 0x4A)

// --- Per-oar config: change before each build ---
const uint8_t SEAT_NUMBER = 1;
const char   *FW_VERSION  = "1.1.0";              // bump every release; shows up on the Central
const float   HX711_CALIBRATION_FACTOR = 2280.0f;  // Calibrate to output force in lbs

// --- Central Unit network ---
const char   *CENTRAL_SSID     = "RowingTelemetry";
const char   *CENTRAL_PASSWORD = "RowingPassword";
const uint8_t CENTRAL_CHANNEL  = 1;           // starting guess; oar searches if wrong
const char   *OTA_PASSWORD     = "rowing-ota";

// MAC of the Central interface that's actually up. If the Central runs only
// as an access point, this is the Central's WiFi.softAPmacAddress().
uint8_t centralAddress[] = {0x48, 0xAF, 0xF3, 0x6A, 0xB4, 0xCC};  // verify

// --- Timing / safety tuning ---
const uint32_t WDT_TIMEOUT_S        = 10;      // loop must check in this often
const uint16_t OTA_WINDOW_DEFAULT_S = 300;     // how long to stay on Wi-Fi waiting for an upload
const uint32_t OTA_JOIN_TIMEOUT_MS  = 20000;   // give up joining after this
const uint32_t NO_ACK_SEARCH_MS     = 15000;   // no ACKs this long -> sweep channels
const uint32_t CHANNEL_DWELL_MS     = 300;     // time on each channel while sweeping
const uint8_t  MAX_CHANNEL          = 13;
const uint32_t STABLE_UPTIME_MS     = 60000;   // new firmware must run this long...
const uint32_t TRIAL_TIMEOUT_MS     = 180000;  // ...and reach the Central within this
const uint8_t  MAX_UNSTABLE_BOOTS   = 3;       // trial boots that die early before rollback
const uint32_t REBOOT_GRACE_MS      = 5000;    // ignore REBOOT this soon after boot (repeats)
const uint32_t IMU_STALE_MS         = 2000;    // no IMU data this long -> re-initialize it

// --- Objects ---
HX711 scale;
Rowing::IMU imu;
Preferences prefs;
esp_now_peer_info_t peerInfo;

struct_message outgoingData;
bool imuReady = false;
bool scaleReady = false;
bool imuTared = false;         // game rotation vector yaw restarts every boot -> re-tare after each boot
uint32_t lastImuDataMs = 0;

// --- Radio state ---
OarState radioState = OAR_NORMAL;
uint8_t  currentChannel = CENTRAL_CHANNEL;
volatile uint32_t lastAckMs = 0;          // last ESP-NOW ACK from the Central
volatile bool     lastSendSuccess = false;
volatile bool     centralEverHeard = false;
uint32_t lastHopMs = 0;

// --- OTA window state ---
volatile bool wifiGotIP = false;
bool     otaStarted = false;
volatile bool otaInProgress = false;
uint32_t otaWindowStart = 0;
uint32_t otaWindowMs = 0;
uint32_t otaJoinStart = 0;
char     otaHostname[32];

// --- Incoming command mailbox (filled in Wi-Fi task, consumed in loop) ---
rowing_command_t  pendingCmd;
volatile bool     cmdPending = false;
int16_t           lastCmdSeq = -1;

// --- Firmware trial / rollback ---
bool onTrialFirmware = false;
bool lastBootWasRollback = false;

// =====================================================================
//  Firmware trial + rollback
//  After an OTA, the new firmware is "on trial". If it reboots repeatedly
//  before running STABLE_UPTIME_MS, or never hears the Central within
//  TRIAL_TIMEOUT_MS, the oar switches back to the previous firmware, which
//  is still in the other OTA partition.
// =====================================================================
void rollbackToPreviousFirmware(const char *reason) {
  const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
  esp_app_desc_t desc;

  prefs.putUChar("trial", 0);
  prefs.putUChar("unstable", 0);
  onTrialFirmware = false;

  if (other && esp_ota_get_partition_description(other, &desc) == ESP_OK &&
      esp_ota_set_boot_partition(other) == ESP_OK) {
    prefs.putUChar("rolledback", 1);
    Serial.printf("ROLLBACK (%s): rebooting into previous firmware in %s\n", reason, other->label);
    delay(100);
    ESP.restart();
  }
  Serial.printf("Rollback wanted (%s) but no valid previous firmware - staying on this one.\n", reason);
}

// Runs first thing in setup(), before anything that could crash.
void bootSafetyCheck() {
  prefs.begin("oarsafety", false);

  lastBootWasRollback = prefs.getUChar("rolledback", 0);
  if (lastBootWasRollback) prefs.putUChar("rolledback", 0);

  onTrialFirmware = prefs.getUChar("trial", 0);
  if (onTrialFirmware) {
    uint8_t unstable = prefs.getUChar("unstable", 0) + 1;
    prefs.putUChar("unstable", unstable);
    Serial.printf("Trial firmware boot #%u\n", unstable);
    if (unstable > MAX_UNSTABLE_BOOTS) {
      rollbackToPreviousFirmware("crash/reboot loop");
    }
  }
}

void serviceFirmwareTrial() {
  if (!onTrialFirmware) return;
  uint32_t up = millis();
  if (centralEverHeard && up >= STABLE_UPTIME_MS) {
    prefs.putUChar("trial", 0);
    prefs.putUChar("unstable", 0);
    onTrialFirmware = false;
    Serial.println("New firmware confirmed good.");
  } else if (!centralEverHeard && up >= TRIAL_TIMEOUT_MS) {
    rollbackToPreviousFirmware("never reached the Central");
  }
}

// =====================================================================
//  Watchdog
// =====================================================================
void startWatchdog() {
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  esp_task_wdt_config_t cfg = {
      .timeout_ms = WDT_TIMEOUT_S * 1000,
      .idle_core_mask = 0,
      .trigger_panic = true,
  };
  if (esp_task_wdt_reconfigure(&cfg) != ESP_OK) {
    esp_task_wdt_init(&cfg);
  }
#else
  esp_task_wdt_init(WDT_TIMEOUT_S, true);  // reconfigures if already running
#endif
  esp_task_wdt_add(NULL);  // watch the setup()/loop() task
}

// =====================================================================
//  ESP-NOW callbacks (run in the Wi-Fi task - keep them short)
// =====================================================================
static void noteSendResult(esp_now_send_status_t status) {
  lastSendSuccess = (status == ESP_NOW_SEND_SUCCESS);
  if (lastSendSuccess) {
    lastAckMs = millis();
    centralEverHeard = true;
  }
}

static void handleIncoming(const uint8_t *data, int len) {
  if (len != sizeof(rowing_command_t)) return;
  rowing_command_t c;
  memcpy(&c, data, sizeof(c));
  if (c.magic != ROWING_MAGIC || c.type != MSG_COMMAND) return;
  if (c.target_seat != SEAT_NUMBER && c.target_seat != ROWING_SEAT_ALL) return;
  centralEverHeard = true;
  if (cmdPending) return;  // previous command not handled yet; repeats will follow
  pendingCmd = c;
  cmdPending = true;
}

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) { noteSendResult(status); }
void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) { handleIncoming(data, len); }
#else
void onDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) { noteSendResult(status); }
void onDataRecv(const uint8_t *mac, const uint8_t *data, int len) { handleIncoming(data, len); }
#endif

void onWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) wifiGotIP = true;
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) wifiGotIP = false;
}

// =====================================================================
//  Channel handling (ESP-NOW-only mode)
// =====================================================================
void lockChannel(uint8_t ch) {
  if (esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
    currentChannel = ch;
  }
}

// If the Central stops ACKing (off, rebooted onto another channel, etc.),
// sweep channels until an ACK comes back, then stay there.
void serviceChannel() {
  uint32_t now = millis();

  if (radioState == OAR_NORMAL) {
    if (WiFi.channel() != currentChannel) lockChannel(currentChannel);  // self-heal drift
    // lastAckMs is written by the send callback in the Wi-Fi task, so it can be
    // a few ms newer than `now`. Unsigned `now - lastAckMs` would then wrap to
    // ~4 billion and trigger a false search; the signed difference goes negative.
    if ((int32_t)(now - lastAckMs) > (int32_t)NO_ACK_SEARCH_MS) {
      radioState = OAR_SEARCHING;
      lastHopMs = now;
      Serial.println("No ACKs from Central - searching channels...");
    }
    return;
  }

  if (radioState == OAR_SEARCHING) {
    if ((int32_t)(lastAckMs - lastHopMs) > 0) {  // ACK arrived on this channel
      radioState = OAR_NORMAL;
      Serial.printf("Central found on channel %u\n", currentChannel);
      return;
    }
    if (now - lastHopMs >= CHANNEL_DWELL_MS) {
      lockChannel(currentChannel % MAX_CHANNEL + 1);
      lastHopMs = millis();
    }
  }
}

// =====================================================================
//  OTA window
// =====================================================================
void setupOTACallbacks() {
  ArduinoOTA.setHostname(otaHostname);
  ArduinoOTA.setPassword(OTA_PASSWORD);

  ArduinoOTA.onStart([]() {
    otaInProgress = true;
    Serial.println("OTA Start...");
  });
  ArduinoOTA.onEnd([]() {
    // Next boot runs the new firmware on trial.
    prefs.putUChar("trial", 1);
    prefs.putUChar("unstable", 0);
    Serial.println("\nOTA Complete! Rebooting into trial firmware...");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    esp_task_wdt_reset();  // upload blocks inside handle(); keep the watchdog fed
    Serial.printf("OTA Progress: %u%%\r", (progress / (total / 100)));
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA Error[%u]\n", error);
    otaInProgress = false;
    otaWindowStart = millis();  // failed upload: restart the window for another try
  });
}

void enterOtaWindow(uint16_t seconds) {
  otaWindowStart = millis();
  otaWindowMs = (uint32_t)(seconds ? seconds : OTA_WINDOW_DEFAULT_S) * 1000UL;

  if (radioState == OAR_OTA_JOINING || radioState == OAR_OTA_READY) {
    Serial.println("OTA window extended.");
    return;
  }
  Serial.printf("Entering OTA window (%lu s): joining %s\n", otaWindowMs / 1000, CENTRAL_SSID);
  radioState = OAR_OTA_JOINING;
  otaJoinStart = millis();
  wifiGotIP = false;
  WiFi.begin(CENTRAL_SSID, CENTRAL_PASSWORD, currentChannel);
}

void exitOtaWindow(const char *why) {
  if (radioState != OAR_OTA_JOINING && radioState != OAR_OTA_READY) return;
  Serial.printf("Leaving OTA window (%s)\n", why);
  if (otaStarted) {
    ArduinoOTA.end();
    otaStarted = false;
  }
  WiFi.disconnect(false, false);
  wifiGotIP = false;
  radioState = OAR_NORMAL;
  lockChannel(currentChannel);  // serviceChannel() retries if the radio was still busy
  lastAckMs = millis();         // fresh grace period before any channel search
}

void serviceOtaWindow() {
  if (radioState == OAR_OTA_JOINING) {
    if (wifiGotIP) {
      currentChannel = WiFi.channel();
      ArduinoOTA.begin();
      otaStarted = true;
      radioState = OAR_OTA_READY;
      Serial.printf("OTA ready: %s.local (%s)\n", otaHostname, WiFi.localIP().toString().c_str());
    } else if (millis() - otaJoinStart > OTA_JOIN_TIMEOUT_MS) {
      exitOtaWindow("couldn't join Wi-Fi");
    }
    return;
  }

  if (radioState == OAR_OTA_READY) {
    ArduinoOTA.handle();  // blocks for the whole upload if one starts
    if (!WiFi.isConnected()) {
      exitOtaWindow("lost Wi-Fi");
    } else if (!otaInProgress && millis() - otaWindowStart >= otaWindowMs) {
      exitOtaWindow("window ended");
    }
  }
}

// =====================================================================
//  Serial (USB) commands - works whenever the oar is plugged into a PC
//
//   t / T  - tare the load cell (oar must be unloaded)
//   i / I  - tare the IMU (hold the oar at its reference angle first)
//   a / A  - tare both load cell and IMU
//   ?      - print this help
// =====================================================================
void serviceSerialCommands() {
  while (Serial.available() > 0) {
    char c = static_cast<char>(Serial.read());
    switch (c) {
      case 't': case 'T':
        if (scaleReady) {
          scale.tare();
          Serial.println("Force tared (load cell zeroed).");
        } else {
          Serial.println("Load cell not ready.");
        }
        break;
      case 'i': case 'I':
        if (imuReady) {
          imu.tare();
          imuTared = true;
          Serial.println("IMU tared (angles zeroed).");
        } else {
          Serial.println("IMU not ready.");
        }
        break;
      case 'a': case 'A':
        if (scaleReady) { scale.tare(); Serial.println("Force tared."); }
        else             { Serial.println("Load cell not ready."); }
        if (imuReady)   { imu.tare(); imuTared = true; Serial.println("IMU tared."); }
        else             { Serial.println("IMU not ready."); }
        break;
      case '?':
        Serial.println("USB tare commands:");
        Serial.println("  t/T  - zero load cell (unload oar first)");
        Serial.println("  i/I  - zero IMU angles (hold at reference angle first)");
        Serial.println("  a/A  - zero both");
        break;
      default:
        break;  // ignore newlines, CR, and anything else
    }
  }
}

// =====================================================================
//  Commands from the Central
// =====================================================================
void serviceCommands() {
  if (!cmdPending) return;
  rowing_command_t c = pendingCmd;
  cmdPending = false;

  if (c.seq == lastCmdSeq) return;  // repeat of a command already handled
  lastCmdSeq = c.seq;

  switch (c.cmd) {
    case CMD_ENTER_OTA:
      enterOtaWindow(c.arg);
      break;
    case CMD_EXIT_OTA:
      exitOtaWindow("commanded");
      break;
    case CMD_REBOOT:
      if (millis() > REBOOT_GRACE_MS) {
        Serial.println("Reboot commanded.");
        delay(50);
        ESP.restart();
      }
      break;
    case CMD_TARE: {
      uint16_t what = c.arg ? c.arg : (TARE_IMU | TARE_FORCE);
      if ((what & TARE_IMU) && imuReady) {
        imu.tare();  // current orientation becomes the zero reference
        imuTared = true;
        Serial.println("IMU tared.");
      }
      if ((what & TARE_FORCE) && scaleReady) {
        scale.tare();  // blocks ~1 s at 10 SPS; oar must be unloaded
        Serial.println("Force tared.");
      }
      break;
    }
    default:
      break;
  }
}

// =====================================================================
//  Status packet (1 Hz) - lets the Central show state, IP and version
// =====================================================================
void sendStatus() {
  rowing_status_t s;
  memset(&s, 0, sizeof(s));
  s.magic = ROWING_MAGIC;
  s.type = MSG_STATUS;
  s.seat = SEAT_NUMBER;
  s.state = radioState;
  s.flags = (lastBootWasRollback ? OAR_FLAG_ROLLED_BACK : 0) |
            (onTrialFirmware ? OAR_FLAG_TRIAL : 0) |
            (imuTared ? OAR_FLAG_IMU_TARED : 0);
  s.ip = (radioState == OAR_OTA_READY) ? (uint32_t)WiFi.localIP() : 0;
  s.channel = currentChannel;
  strncpy(s.fw_version, FW_VERSION, sizeof(s.fw_version) - 1);
  esp_now_send(centralAddress, (uint8_t *)&s, sizeof(s));
}

// =====================================================================
//  Sensors
// =====================================================================
void readSensors() {
  // --- IMU (Rowing::IMU: angles are relative to the last tare) ---
  if (imuReady) {
    if (imu.update()) {
      lastImuDataMs = millis();
      //   x_angle = feather (blade twist, about the shaft / IMU x-axis)
      //   y_angle = sweep   (catch/finish angle, about vertical / IMU y-axis)
      outgoingData.x_angle = imu.get_feather();
      outgoingData.y_angle = imu.get_sweep();
      outgoingData.accZ = imu.get_accZ();
      outgoingData.gyroY = imu.get_gyroY();
    } else if (millis() - lastImuDataMs > IMU_STALE_MS) {
      // Reports stopped (BNO08x reset / I2C glitch): re-initialize.
      // The tare reference is kept, but yaw restarts, so flag it for re-tare.
      Serial.println("IMU stale - re-initializing.");
      imuReady = imu.begin();
      imuTared = false;
      lastImuDataMs = millis();
    }
  } else if (millis() - lastImuDataMs > IMU_STALE_MS) {
    imuReady = imu.begin();  // keep retrying if it wasn't found at boot
    lastImuDataMs = millis();
  }

  // --- Strain gauge (unchanged from the original oar firmware) ---
  if (scaleReady && scale.is_ready()) {
    outgoingData.force = scale.get_units(1);
  }
}

// =====================================================================
//  setup / loop
// =====================================================================
static const char *stateName(OarState s) {
  switch (s) {
    case OAR_NORMAL:      return "NORMAL";
    case OAR_SEARCHING:   return "SEARCHING";
    case OAR_OTA_JOINING: return "OTA_JOINING";
    case OAR_OTA_READY:   return "OTA_READY";
  }
  return "?";
}

void setup() {
  Serial.begin(115200);
  delay(200);

  // 0. Safety first: rollback check, then watchdog
  bootSafetyCheck();
  startWatchdog();

  snprintf(otaHostname, sizeof(otaHostname), "oar-seat-%u", SEAT_NUMBER);

  // 1. Radio: STA mode, NOT connected, locked to the Central's channel.
  WiFi.persistent(false);          // never store credentials in flash
  WiFi.onEvent(onWiFiEvent);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, true);    // clear any credentials an older firmware saved
  WiFi.setAutoReconnect(false);    // joining is managed by the OTA window only
  WiFi.setHostname(otaHostname);
  WiFi.setSleep(false);
  lockChannel(CENTRAL_CHANNEL);

  // 2. ESP-NOW: Central as unicast peer (ACKed), receive commands from anyone.
  if (esp_now_init() == ESP_OK) {
    esp_now_register_send_cb(onDataSent);
    esp_now_register_recv_cb(onDataRecv);

    memset(&peerInfo, 0, sizeof(peerInfo));
    memcpy(peerInfo.peer_addr, centralAddress, 6);
    peerInfo.channel = 0;  // 0 = current radio channel (follows search / Wi-Fi)
    peerInfo.ifidx = WIFI_IF_STA;
    peerInfo.encrypt = false;

    if (esp_now_add_peer(&peerInfo) == ESP_OK) {
      Serial.println("ESP-NOW initialized and Central peer added.");
    } else {
      Serial.println("Error: Failed to add ESP-NOW peer.");
    }
  } else {
    Serial.println("Error: ESP-NOW init failed.");
  }
  esp_task_wdt_reset();

  // 3. HX711 Strain Gauge
  scale.begin(HX711_DOUT_PIN, HX711_SCK_PIN);
  if (scale.wait_ready_timeout(500)) {
    scale.set_scale(HX711_CALIBRATION_FACTOR);
    scale.tare();
    scaleReady = true;
    Serial.println("HX711 initialized & tared.");
  } else {
    Serial.println("Warning: HX711 not detected.");
  }
  esp_task_wdt_reset();

  // 4. BNO08x IMU (Rowing::IMU). Not tared at boot: the oar's resting
  //    position is arbitrary. Send a TARE command with the oar at its
  //    reference position.
  if (imu.begin()) {
    imuReady = true;
    Serial.println("BNO08x initialized.");
  } else {
    Serial.println("Warning: BNO08x not detected (will keep retrying).");
  }
  lastImuDataMs = millis();
  esp_task_wdt_reset();

  // 5. OTA callbacks (OTA itself only runs inside an OTA window)
  setupOTACallbacks();

  outgoingData.seat_number = SEAT_NUMBER;
  lastAckMs = millis();

  Serial.printf("FW %s | Seat %u | Oar MAC %s | %s%s\n",
                FW_VERSION, SEAT_NUMBER, WiFi.macAddress().c_str(),
                onTrialFirmware ? "TRIAL " : "",
                lastBootWasRollback ? "(rolled back)" : "");
}

void loop() {
  esp_task_wdt_reset();

  serviceCommands();
  serviceSerialCommands();
  serviceOtaWindow();
  if (otaInProgress) return;  // upload running: nothing else touches the radio
  serviceChannel();
  serviceFirmwareTrial();

  readSensors();

  // --- Telemetry, 50 Hz ---
  static unsigned long lastSend = 0;
  if (millis() - lastSend >= 20) {
    lastSend = millis();
    esp_now_send(centralAddress, (uint8_t *)&outgoingData, sizeof(outgoingData));
  }

  // --- Status packet + serial line, 1 Hz ---
  static unsigned long lastStatus = 0;
  if (millis() - lastStatus >= 1000) {
    lastStatus = millis();
    sendStatus();
    Serial.printf("[%s ch%u | ESPNOW:%s | Seat:%u | IMU:%s] Force:%.2f lbs | Feather(x_ang):%.2f | Sweep(y_ang):%.2f | Elev:%.2f | accZ:%.2f | gyroY:%.2f\n",
                  stateName(radioState), currentChannel,
                  lastSendSuccess ? "ACK" : "NO_ACK",
                  SEAT_NUMBER,
                  !imuReady ? "MISSING" : (imuTared ? "TARED" : "UNTARED"),
                  outgoingData.force,
                  outgoingData.x_angle,
                  outgoingData.y_angle,
                  imuReady ? imu.get_elevation() : 0.0f,
                  outgoingData.accZ,
                  outgoingData.gyroY);
  }
}