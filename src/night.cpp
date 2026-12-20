#include "night.h"
#include "neon.h"
#include "reef.h"

float nightAt(float h) {
  float n;
  if (h < 5) n = 1;
  else if (h < 7) n = 1 - (h - 5) / 2;
  else if (h < 18) n = 0;
  else if (h < 20) n = (h - 18) / 2;
  else n = 1;
  return n * n * (3 - 2 * n);  // smooth at both ends
}

void NightLayer::init() {
  for (auto &s : specks_) s = {frand(10, W - 10), frand(SURFACE_Y + 10, FLOOR_Y - 10), 0, 0, frand(0, 6.28f)};
}

void NightLayer::update(const Tick &tk, const Reef &reef) {
  if (forced_ >= 0) hour_ = forced_;
  else if (reef.clockReal()) hour_ = (float)(((int64_t)reef.now() + reef.tzMin() * 60) % 86400) / 3600.0f;
  else hour_ = 12;
  level_ = nightAt(hour_);
  // Moon phase: days since a known new moon (2000-01-06 18:14 UTC), modulo the synodic month.
  float phase = 0;
  if (reef.clockReal()) {
    double days = ((double)reef.now() - 947182440.0) / 86400.0;
    phase = (float)(fmod(days, 29.530588) / 29.530588);
  }
  full_ = moonForced_ >= 0 ? moonForced_ == 1 : fabsf(phase - 0.5f) < 0.034f;
  if (level_ <= 0) return;
  for (auto &s : specks_) {  // a slow random walk, kept in the water
    s.vx = clampf(s.vx + frand(-0.01f, 0.01f), -0.12f, 0.12f);
    s.vy = clampf(s.vy + frand(-0.01f, 0.01f), -0.08f, 0.08f);
    s.x += s.vx * tk.k; s.y += s.vy * tk.k;
    if (s.x < 6 || s.x > W - 6) s.vx = -s.vx;
    if (s.y < SURFACE_Y + 8 || s.y > FLOOR_Y - 6) s.vy = -s.vy;
    s.ph += 0.05f * tk.k;
  }
}

void NightLayer::darken(M5Canvas &cv) const {
  if (level_ <= 0.01f) return;
  // Down to 40 % at night, red and green a little more than blue: moonlight.
  float k = 1 - 0.6f * level_;
  uint32_t kr = (uint32_t)(256 * k * (1 - 0.2f * level_)), kg = (uint32_t)(256 * k * (1 - 0.08f * level_)),
           kb = (uint32_t)(256 * k);
  uint16_t *p = (uint16_t *)cv.getBuffer();
  for (int i = 0; i < W * H; i++) {
    uint16_t v = p[i];
    if (!v) continue;
    v = (uint16_t)((v << 8) | (v >> 8));  // the canvas keeps RGB565 byte-swapped
    uint32_t r = ((v >> 11) * kr) >> 8, g = (((v >> 5) & 63) * kg) >> 8, b = ((v & 31) * kb) >> 8;
    v = (uint16_t)((r << 11) | (g << 5) | b);
    p[i] = (uint16_t)((v << 8) | (v >> 8));
  }
}

void NightLayer::drawGlow(M5Canvas &cv, float t) const {
  if (level_ <= 0.05f) return;
  if (moonlit()) {  // the moon's reflection: shimmering dashes on the surface, a faint shaft below
    for (int i = 0; i < 9; i++) {
      float w = 14 - i * 1.2f + 3 * sinf(t * 1.3f + i);
      int y = (int)surfaceAt(230 * SX, t) + i * 3, x = 230 * SX + (int)(4 * sinf(t * 0.8f + i * 0.7f));
      cv.drawLine(x - (int)w, y, x + (int)w, y, dim565(pal::White.c, level_ * (0.9f - i * 0.08f)));
    }
    for (int y = (int)SURFACE_Y + 28; y < FLOOR_Y; y += 3)
      cv.drawPixel(230 * SX + (int)(6 * sinf(y * 0.1f + t)), y, dim565(pal::Sky.c, level_ * 0.35f));
  }
  for (auto &s : specks_) {
    float tw = 0.5f + 0.5f * sinf(t * 1.7f + s.ph * 3);  // twinkle
    float b = level_ * (0.25f + 0.75f * tw * tw);
    cv.drawPixel((int)s.x, (int)s.y, dim565(pal::Teal.c, b));
    if (tw > 0.85f) cv.drawPixel((int)s.x + 1, (int)s.y, dim565(pal::Cyan.c, b * 0.6f));
  }
}
