#include "scenery.h"
#include "neon.h"
#include "reef.h"

// The water's slow push, shared by every stalk: three slow waves whose periods (about 27, 17
// and 10 s) never line up, so calm spells and stronger pushes come and go without a pattern.
static float current(float t) {
  return 0.55f * sinf(t * 0.23f) + 0.35f * sinf(t * 0.37f + 1.7f) + 0.25f * sinf(t * 0.61f + 0.4f);
}

// How much segment j (of n) of stalk i bends from the one below it. The push reaches the
// tip a little after the base (a ribbon, not a stick); the base is stiff and the tip loose;
// a small quicker ripple runs near the tip. Scaled by the length, so a long stalk sways as
// far as a short one, not further. (Was one sine per segment, the same for all: the stalk
// repeated itself every 4.5 s.)
static float stalkBend(int i, int j, int n, float t) {
  const float ph = STALKS[i].ph, u = (j + 1) / (float)n;
  const float push = current(t + ph * 0.8f - u * 1.4f) * 0.05f * (0.4f + 0.6f * u);
  const float wave = sinf(t * 1.1f - j * 0.35f + ph) * 0.035f * u + sinf(t * 2.3f - j * 0.7f + ph * 1.7f) * 0.015f * u * u;
  return (push + wave) * 11.0f / n;
}

void stalkPoint(int i, int seg, float t, float &px, float &py) {
  float x = STALKS[i].x, y = floorAt(x), ang = 0;
  const int n = stalkSegs(i);
  for (int j = 0; j < seg; j++) {
    ang += stalkBend(i, j, n, t);
    x += sinf(ang) * 9; y -= cosf(ang) * 9;
  }
  px = x; py = y;
}

// ---------- ripples ----------
void Ripples::add(float x) {
  for (auto &r : rings_) if (r.life <= 0) { r = {x, 1, 1}; return; }
}

void Ripples::update(float k) {
  for (auto &r : rings_) if (r.life > 0) { r.r += 0.6f * k; r.life -= 0.05f * k; }
}

void Ripples::draw(M5Canvas &cv) const {
  for (auto &r : rings_)
    if (r.life > 0) cv.drawEllipse(r.x, SURFACE_Y, r.r, r.r * 0.25f + 1, r.life > 0.5f ? pal::Cyan.c : pal::Cyan.g);
}

// ---------- scenery ----------
void Scenery::init() {
  for (auto &b : bubbles_) b = {282 * SX + frand(-3, 3), frand(SURFACE_Y, FLOOR_Y), frand(1.5f, 3), frand(0, 6)};
}

void Scenery::update(float k, float t) {
  for (auto &b : bubbles_) {
    b.y -= (0.5f + b.r * 0.12f) * k; b.ph += 0.1f * k;
    if (b.y < surfaceAt(b.x, t) + 2) { b.y = FLOOR_Y - 4; b.r = frand(1.5f, 3); }
  }
}

static void drawSeaweed(M5Canvas &cv, int k, float t, float g) {
  const Stalk &s = STALKS[k];
  float x = s.x, y = floorAt(s.x), ang = 0;
  const int full = stalkSegs(k);
  int segs = g >= 1 ? full : max(2, (int)(full * g + 0.5f));
  for (int i = 0; i < segs; i++) {
    ang += stalkBend(k, i, full, t);
    float nx = x + sinf(ang) * 9, ny = y - cosf(ang) * 9;
    cv.drawLine(x + 1, y, nx + 1, ny, pal::Green.g);
    cv.drawLine(x, y, nx, ny, pal::Green.c);
    x = nx; y = ny;
  }
}

static void drawCoral(M5Canvas &cv, float cx, float g) {
  float cy = FLOOR_Y;
  auto ln = [&](float x0, float y0, float x1, float y1) { cv.drawLine(cx + x0 * g, cy + y0 * g, cx + x1 * g, cy + y1 * g, pal::Pink.c); };
  ln(0, 0, 0, -14);
  ln(0, -8, -7, -16);
  ln(0, -10, 6, -19);
  ln(-7, -16, -9, -22);
  ln(6, -19, 9, -24);
}

// Rock arch: the cave the anglerfish and the puffer live in.
static void drawCave(M5Canvas &cv, float cx, float g) {
  float r = 18 * g, ri = 9 * g;
  cv.drawArc(cx, FLOOR_Y, r + 1, r, 180, 360, pal::Sky.g);
  cv.drawArc(cx, FLOOR_Y, r, r - 1, 180, 360, pal::Sky.c);
  cv.drawArc(cx, FLOOR_Y, ri, ri - 1, 180, 360, pal::Sky.c);
  cv.drawCircle(cx - r * 0.55f, FLOOR_Y - r * 0.8f, 3 * g, pal::Sky.c);   // loose stones on top
  cv.drawCircle(cx + r * 0.35f, FLOOR_Y - r * 0.95f, 2 * g, pal::Sky.c);
}

static void drawAnemone(M5Canvas &cv, float t) {
  cv.drawEllipse(ANEMONE_X, FLOOR_Y - 2, 9, 3, pal::Purple.c);
  for (int i = 0; i < 7; i++) {
    float x = ANEMONE_X - 9 + i * 3, y = FLOOR_Y - 4, ang = (i - 3) * 0.18f;
    for (int j = 0; j < 3; j++) {
      ang += sinf(t * 2 + i * 0.7f + j) * 0.12f;
      float nx = x + sinf(ang) * 5, ny = y - cosf(ang) * 5;
      cv.drawLine(x, y, nx, ny, pal::Pink.c);
      x = nx; y = ny;
    }
    cv.fillCircle(x, y, 1, pal::Purple.c);
  }
}

// Snail shell and starfish: the goldfish's patch of sand.
static void drawShells(M5Canvas &cv, float cx, float g) {
  cv.drawCircle(cx - 14, FLOOR_Y - 4 * g, 4 * g, pal::Orange.c); cv.drawCircle(cx - 13, FLOOR_Y - 5 * g, 1, pal::Orange.c);
  for (int i = 0; i < 5; i++) {
    float a = i * 2 * PI / 5 - PI / 2;
    cv.drawLine(cx + 14, FLOOR_Y - 5 * g, cx + 14 + cosf(a) * 6 * g, FLOOR_Y - 5 * g + sinf(a) * 6 * g, pal::Orange.c);
  }
}

static void drawClam(M5Canvas &cv) {
  cv.drawArc(268 * SX, FLOOR_Y, 11, 10, 180, 360, pal::Pink.c);
  cv.drawArc(268 * SX, FLOOR_Y, 12, 11, 180, 360, pal::Pink.g);
}

void Scenery::draw(M5Canvas &cv, float t, const Reef &reef) const {
  for (int x = 0; x < W; x += 8) {
    cv.drawLine(x, surfaceAt(x, t) - 1, x + 8, surfaceAt(x + 8, t) - 1, pal::Blue.g);
    cv.drawLine(x, surfaceAt(x, t), x + 8, surfaceAt(x + 8, t), pal::Blue.c);
  }
  for (int x = 0; x < W; x += 8) {
    cv.drawLine(x, floorAt(x) + 1, x + 8, floorAt(x + 8) + 1, pal::Sand.g);
    cv.drawLine(x, floorAt(x), x + 8, floorAt(x + 8), pal::Sand.c);
  }
  for (int i = 0; i < STALK_N; i++) {
    float g = reef.homeGrowth(i == 2 ? HOME_WEED_RIGHT : 1);
    if (g > 0) drawSeaweed(cv, i, t, g);
  }
  for (int i = 0; i < HOME_N; i++) {
    float g = reef.homeGrowth(i);
    if (g <= 0) continue;
    switch (HOMES[i].kind) {
      case HK_ANEMONE: drawAnemone(cv, t); break;
      case HK_CORAL: drawCoral(cv, HOMES[i].x, g); break;
      case HK_SAND: drawShells(cv, HOMES[i].x, g); break;
      case HK_CAVE: drawCave(cv, HOMES[i].x, g); break;
      default: break;  // seaweed is drawn above
    }
  }
  drawClam(cv);
  for (auto &b : bubbles_) cv.drawCircle(b.x + sinf(b.ph) * 2, b.y, b.r, pal::Bubble.c);
}
