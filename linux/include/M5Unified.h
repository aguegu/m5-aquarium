// Linux stand-in for M5Unified: the drawing is the real LovyanGFX (M5GFX is its fork),
// the canvas goes to the Linux framebuffer, and the CoreS3's sensors report "not there".
#pragma once
#include <time.h>
#include "Arduino.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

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

// The framebuffer. The canvas is written in the pixel format the kernel reports (its
// channel offsets: LovyanGFX's own framebuffer panel assumes one byte order), centred.
class LinuxDisplay {
 public:
  bool open(const char *dev);
  void present(lgfx::LGFX_Sprite &canvas, int x, int y);
  void setRotation(int r) { rot_ = r & 3; }  // 0 or 2 (upside down); 1 and 3 are not done
  int getRotation() const { return rot_; }
  void setBrightness(uint8_t) {}
  int width() const { return w_; }
  int height() const { return h_; }
  // AQUA_FLIP=h|v|hv: the picture mirrored left-right, top-bottom or both, for viewing in a
  // prism (a reflection). On top of the game's own 180 degree turn.
  bool flipH() const { return flipH_; }
  bool flipV() const { return flipV_; }

 private:
  uint8_t *mem_ = nullptr;
  int w_ = 0, h_ = 0, bpp_ = 0, stride_ = 0, rot_ = 0;
  bool flipH_ = false, flipV_ = false;
  int ro_ = 16, go_ = 8, bo_ = 0;  // channel offsets (32 bpp)
};

// The desk clock in the top right corner (linux/shim.cpp), drawn over each frame.
void drawClock(lgfx::LGFX_Sprite &canvas);

// M5GFX's canvas is a LovyanGFX sprite; pushing it presents it on the framebuffer.
class M5Canvas : public lgfx::LGFX_Sprite {
 public:
  explicit M5Canvas(LinuxDisplay *d) : d_(d) {}
  void pushSprite(int32_t x, int32_t y) { drawClock(*this); d_->present(*this, x, y); }

 private:
  LinuxDisplay *d_;
};

class M5Shim {
 public:
  struct Config {};
  // M5Unified's touch_detail_t, the parts the game uses: a tap (pressed and let go within
  // 400 ms, moved under 24 px), a hold (still pressed after the hold threshold, once), where.
  struct TouchDetail {
    bool wasClicked() const { return clicked; }
    bool wasHold() const { return hold; }
    bool isPressed() const { return pressed; }
    bool clicked = false, hold = false, pressed = false;
    int x = 0, y = 0;
  };
  // The first touch screen in /dev/input (one with multitouch positions), or $AQUA_TOUCH_DEV.
  struct TouchShim {
    void begin();
    void update();  // reads the events since the last frame
    void setHoldThresh(uint32_t ms) { holdMs = ms; }
    TouchDetail getDetail() const { return detail; }
    int fd = -1;
    uint32_t holdMs = 500, downAt = 0;
    int curX = 0, curY = 0, downX = 0, downY = 0;
    bool down = false, held = false, startPending = false;
    TouchDetail detail;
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
  void update() { Touch.update(); }

  LinuxDisplay Display;
  TouchShim Touch;
  RtcShim Rtc;
  ImuShim Imu;
  I2CShim In_I2C;
};
extern M5Shim M5;
