// Linux stand-in for M5Unified: the drawing is the real LovyanGFX (M5GFX is its fork),
// the display is the Linux framebuffer, and the CoreS3's sensors report "not there".
#pragma once
#include <time.h>
#include "Arduino.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/platforms/framebuffer/Panel_fb.hpp>

using M5Canvas = lgfx::LGFX_Sprite;

namespace m5 {
struct rtc_time_t {
  int8_t hours = 0, minutes = 0, seconds = 0;
  bool isValid() const { return hours >= 0 && hours < 24 && minutes >= 0 && minutes < 60 && seconds >= 0 && seconds < 61; }
};
struct rtc_date_t {
  int16_t year = 2000;
  int8_t month = 1, date = 1, weekDay = 0;
};
struct rtc_datetime_t {
  rtc_date_t date;
  rtc_time_t time;
};
}  // namespace m5

// The framebuffer, sized from the device at begin().
class LinuxDisplay : public lgfx::LGFX_Device {
 public:
  bool setup(const char *dev);

 private:
  lgfx::Panel_fb panel_;
  bool init_impl(bool, bool use_clear) override { return LGFX_Device::init_impl(false, use_clear); }
};

class M5Shim {
 public:
  struct Config {};
  struct TouchDetail {
    bool wasHold() const { return hold; }
    bool hold = false;
  };
  struct TouchShim {
    void setHoldThresh(uint32_t) {}
    TouchDetail getDetail() const { return {}; }
  };
  // The system clock stands in for the CoreS3's RTC: Linux keeps it (NTP, and the
  // board's own RTC at boot). Writing it from the game is refused.
  struct RtcShim {
    bool isEnabled() const { return true; }
    bool getDateTime(m5::rtc_datetime_t *dt) const;
    bool setDateTime(const struct tm *) const { return false; }
  };
  // No IMU on the board: no taps, no tilt.
  struct ImuShim {
    bool update() { return false; }
    int getType() const { return 0; }
    bool getAccel(float *, float *, float *) { return false; }
  };
  // No CoreS3 I2C devices either (LTR-553 proximity, BMI270 taps): every read fails.
  struct I2CShim {
    uint8_t readRegister8(uint8_t, uint8_t, uint32_t) { return 0; }
    bool readRegister(uint8_t, uint8_t, uint8_t *, size_t, uint32_t) { return false; }
    bool writeRegister8(uint8_t, uint8_t, uint8_t, uint32_t) { return false; }
  };

  Config config() const { return {}; }
  void begin(const Config &);
  void update() {}

  LinuxDisplay Display;
  TouchShim Touch;
  RtcShim Rtc;
  ImuShim Imu;
  I2CShim In_I2C;
};
extern M5Shim M5;
