// Tank geometry, tuning constants and tiny math helpers shared by every module.
#pragma once
#include <Arduino.h>
#include <math.h>

// Measured on this CoreS3: the IMU x axis points opposite to screen-right.
constexpr float TILT_SIGN = -1.0f;

// The CoreS3's screen is 320x240. A bigger screen (-DAQUA_W / -DAQUA_H, see linux/Makefile)
// gets a bigger tank, not a zoomed one: the animals keep their size in pixels, the reef spreads
// across the width (x positions laid out for 320 px scale by SX), the water gets deeper (the
// sand stays 28 px above the bottom).
#ifndef AQUA_W
#define AQUA_W 320
#endif
#ifndef AQUA_H
#define AQUA_H 240
#endif
constexpr int W = AQUA_W, H = AQUA_H;
constexpr float SX = W / 320.0f;
// AQUA_TOUCH=1: a touch screen in front, no prism (linux/Makefile). The screen is the input:
// tap near the surface to feed there, tap the water to knock there, hold to switch scenes.
// 0 (the CoreS3 under its prism): touching does nothing but the hold that flips the picture.
#ifndef AQUA_TOUCH
#define AQUA_TOUCH 0
#endif
constexpr float SURFACE_Y = 46;     // resting water line
constexpr float FLOOR_Y = H - 28;   // resting sand line

// Residents (see reef.h). Real clock; the reef grows over days, not months.
constexpr int RES_ON_MAX = 3;          // residents in view at once; the rest are out exploring
constexpr int SETTLE_VISITS = 3;       // visits before a species may settle
constexpr int SETTLE_BITES = 5;        // food it must have eaten here as a visitor
constexpr uint32_t STAY_MIN_S = 600, STAY_MAX_S = 1500;  // a resident stays in view 10-25 min
constexpr float TRIP_CHANCE = 0.3f;    // then may go exploring (always, if another one waits to come in)
constexpr uint32_t TRIP_MIN_S = 900, TRIP_MAX_S = 3600;  // 15-60 min out

// Families (see reef.h): a resident settled a day may be courted by one of its own kind; the pair
// lays eggs half a day later (by day), they hatch in a day, the young grow for two days and leave.
constexpr uint32_t PAIR_AFTER_S = 86400, LAY_AFTER_S = 43200, HATCH_S = 86400, GROW_S = 172800, REST_S = 86400;
constexpr float COURT_CHANCE = 0.35f;  // a new visitor is a suitor, when one may come
constexpr int COURT_BITES = 3;         // a suitor stays once its kind has eaten this much here...
constexpr int COURT_VISITS = 3;        // ...or after this many visits anyway (no feeding needed)
constexpr float KID_CHANCE = 0.25f;    // a new visitor is one of the young that left, back to see home
constexpr uint32_t KID_GAP_S = 3600;   // at most one such visit an hour

// One frame of simulation time, handed to every update().
struct Tick {
  float k;        // frame length relative to 30 fps (1.0 = 33.3 ms)
  float t;        // animation clock in seconds
  uint32_t now;   // millis() at the start of the frame
};

inline float frand(float a, float b) { return a + (b - a) * (esp_random() / 4294967295.0f); }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

// Wavy water line and sand line.
inline float surfaceAt(float x, float t) { return SURFACE_Y + 2.0f * sinf(x * 0.05f + t * 2.0f); }
inline float floorAt(float x) { return FLOOR_Y + 1.5f * sinf(x * 0.08f); }
