// BLE link to the phone food jar (the web page in web/).
//
// Contract (do not change, the phone side depends on it):
//   device name    "Aquarium-S3"
//   service        a9a10001-7c3e-4f1a-9b8e-6d2f0c0a5e11
//   characteristic a9a10002-7c3e-4f1a-9b8e-6d2f0c0a5e11 (write / write without response)
//   food           3 bytes [0x01, count, angle int8 (+ = poured to the right)]
//   landing x      160 + sin(angle) * 110 (on 320 px; scaled by SX on a bigger tank)
//   time           7 bytes [0x02, UTC epoch seconds uint32 LE, UTC offset in minutes int16 LE],
//                  sent once on connect; sets the reef clock and the RTC
//   characteristic a9a10003-7c3e-4f1a-9b8e-6d2f0c0a5e11 (read): the fish archive, all little endian
//     header   u8 0x03, u8 layout 1, u32 reef now, u32 reef born, i16 UTC offset min, u8 clock real,
//              u8 species n, u8 homes n, u8 moments n, u8 settle visits, u8 settle bites,
//              u32 hatch s, u32 grow s, u16 in-tank species bits, u16 moments seen bits
//     species  n x 20: u16 visits, u16 bites, i8 home (-1 visitor), u8 away, u16 size x1000,
//              u32 settled at, u32 stay ends / back at, u16 young grown up, u8 home kind it wants, u8 0
//     homes    n x 18: u8 kind, u8 growth %, u8 mate, u8 eggs, u8 fry, u8 reef day it starts growing,
//              u32 mate since, u32 eggs laid, u32 fry born
//     moments  n x u32 first seen (0 = not yet)
//   Times are reef epoch seconds: the same clock as "reef now".
#pragma once
#include <Arduino.h>
#include "config.h"

class FoodPool;

class BleLink {
 public:
  void begin();
  // Drops the food the phone poured since the last frame.
  void update(const Tick &tk, FoodPool &food);

  // A time the phone sent since the last call (once per connection).
  bool takeTime(uint32_t &epoch, int &tzMin);
  // The archive the phone reads next (main loop; copied on the BLE task when read).
  void setArchive(const uint8_t *data, int n);

  bool connected() const { return connected_; }
  int messages() const { return msgs_; }
  int connects() const { return connects_; }
  int disconnects() const { return disconnects_; }

 private:
  friend class BleCallbacks;  // runs on the BLE task, see ble_link.cpp
  friend class ArchiveCallbacks;

  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  volatile int pending_ = 0, angle_ = 0, msgs_ = 0;  // guarded by mux_
  volatile uint32_t timeEpoch_ = 0;                  // guarded by mux_, 0 = none pending
  volatile int timeTz_ = 0;
  volatile bool connected_ = false;
  volatile int connects_ = 0, disconnects_ = 0;
  float smoothAngle_ = 0;  // main loop only
  uint8_t archive_[420];   // guarded by mux_
  int archiveN_ = 0;
};
