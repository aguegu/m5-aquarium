// Set dressing and ambient effects: water surface, sand, the reef's homes (seaweed, coral,
// anemone, shells, rock arch), a clam, rising bubbles and surface ripples.
#pragma once
#include <M5Unified.h>
#include "config.h"

class Reef;

// Seaweed stalks: x, segment count, sway phase. The seahorse curls its tail around them.
struct Stalk { float x; int segs; float ph; };
constexpr int STALK_N = 3;
constexpr Stalk STALKS[STALK_N] = {{24 * SX, 13, 0}, {38 * SX, 9, 1.3f}, {300 * SX, 11, 2.1f}};
// A deeper tank (a taller screen) grows taller seaweed: segment counts above are for the
// CoreS3's 166 px of water, scaled by the depth here. The segments keep their 9 px and sway.
constexpr float STALK_DEPTH = (FLOOR_Y - SURFACE_Y) / 166.0f;
constexpr int stalkSegs(int i) { return (int)(STALKS[i].segs * STALK_DEPTH + 0.5f); }

// Where segment `seg` of stalk `i` currently is (it sways with time).
void stalkPoint(int i, int seg, float t, float &px, float &py);

constexpr float ANEMONE_X = 100 * SX;  // home of the clownfish

// Rings spreading on the water where food lands or the turtle breathes.
class Ripples {
 public:
  void add(float x);
  void update(float k);
  void draw(M5Canvas &cv) const;

 private:
  struct Ring { float x, r, life; };
  static constexpr int N = 10;
  Ring rings_[N] = {};
};

class Scenery {
 public:
  void init();
  void update(float k, float t);
  // Homes that haven't grown yet are left out; new ones are drawn small and grow (see reef.h).
  void draw(M5Canvas &cv, float t, const Reef &reef) const;

 private:
  struct Bubble { float x, y, r, ph; };
  static constexpr int BUBBLE_N = 7;
  Bubble bubbles_[BUBBLE_N] = {};
};
