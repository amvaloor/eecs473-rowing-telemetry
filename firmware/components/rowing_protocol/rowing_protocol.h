// =====================================================================
//  rowing_protocol.h  -  shared by the Central Unit AND every Oar Unit
//  Any change here must be built into both firmwares.
// =====================================================================
#pragma once
#include <stdint.h>

#define ROWING_MAGIC     0x31574F52u  // "ROW1" - marks command/status packets
#define ROWING_SEAT_ALL  0xFF         // target_seat value meaning "every oar"

// ---------------------------------------------------------------------
// Oar -> Central, 50 Hz telemetry. Layout unchanged from the original
// firmware, so the Central's existing parsing keeps working.
// (Delete the Central's own copy of this typedef and include this file.)
// ---------------------------------------------------------------------
typedef struct struct_message {
  int seat_number;
  float accZ;
  float gyroY;
  float x_angle;  // feather: blade twist about the shaft (IMU x-axis)
  float y_angle;  // sweep: catch/finish angle about vertical (IMU y-axis)
  float force;    // blade force (lbs)
} struct_message;

enum RowingMsgType : uint8_t {
  MSG_COMMAND = 1,  // Central -> Oar
  MSG_STATUS  = 2,  // Oar -> Central, 1 Hz
};

enum RowingCommand : uint8_t {
  CMD_ENTER_OTA = 1,  // arg = OTA window length in seconds (0 = oar default)
  CMD_EXIT_OTA  = 2,  // leave the Wi-Fi network, back to ESP-NOW only
  CMD_REBOOT    = 3,
  CMD_TARE      = 4,  // arg = TARE_* bits (0 = both)
};

#define TARE_IMU    0x01  // current oar orientation becomes zero angle
#define TARE_FORCE  0x02  // current load becomes zero force (oar must be unloaded)

// Central -> Oar (sent as broadcast, repeated a few times; same seq = same command)
typedef struct __attribute__((packed)) {
  uint32_t magic;        // ROWING_MAGIC
  uint8_t  type;         // MSG_COMMAND
  uint8_t  target_seat;  // 1..N, or ROWING_SEAT_ALL
  uint8_t  cmd;          // RowingCommand
  uint8_t  seq;          // new value for every new command
  uint16_t arg;
} rowing_command_t;

enum OarState : uint8_t {
  OAR_NORMAL       = 0,  // ESP-NOW only, locked to the Central's channel
  OAR_SEARCHING    = 1,  // no ACKs for a while: sweeping channels for the Central
  OAR_OTA_JOINING  = 2,  // joining the Central's Wi-Fi
  OAR_OTA_READY    = 3,  // on the Wi-Fi, waiting for an upload (ip is valid)
};

#define OAR_FLAG_ROLLED_BACK  0x01  // this boot is the old firmware after a rollback
#define OAR_FLAG_TRIAL        0x02  // running new firmware that hasn't proven itself yet
#define OAR_FLAG_IMU_TARED    0x04  // IMU tared since this boot (cleared on reboot / IMU re-init)

// Oar -> Central, 1 Hz
typedef struct __attribute__((packed)) {
  uint32_t magic;          // ROWING_MAGIC
  uint8_t  type;           // MSG_STATUS
  uint8_t  seat;
  uint8_t  state;          // OarState
  uint8_t  flags;          // OAR_FLAG_*
  uint32_t ip;             // IPAddress as uint32, valid in OAR_OTA_READY
  uint8_t  channel;
  uint8_t  reserved[3];
  char     fw_version[16];
} rowing_status_t;
