#include "visitors.h"
#include "crowd.h"
#include "food.h"
#include "reef.h"
#include "scenery.h"
#include "visitor_draw.h"

static constexpr uint32_t STAGGER_MS = 8000;  // minimum gap between two visitor moves
static constexpr float HORSE_SWIM_Y = FLOOR_Y - 60;

bool Visitors::rightWeed() const { return reef_->homeOpen(HOME_WEED_RIGHT); }

void Visitors::init(uint32_t now, const Reef &reef) {
  reef_ = &reef;
  visit_[JELLY] = {"jellyfish", V_IN, now + (uint32_t)frand(40000, 90000), 1};
  visit_[HORSE] = {"seahorse", V_IN, now + (uint32_t)frand(50000, 100000), 1};
  visit_[CRAB] = {"crab", V_OFF, now + (uint32_t)frand(15000, 40000), 1};
  jelly_ = {120 * SX, SURFACE_Y + 44, 0.12f, 0, 0, 0};
  horse_ = {300 * SX, FLOOR_Y - 52, 0, 0, -1, 0, 4, 0, 2, 0, 0};
  if (!rightWeed()) { horse_.x = 60 * SX; horse_.face = 1; horse_.stalk = 1; }
  crab_ = {150 * SX, 1, 0, 0, true};
}

int Visitors::present() const {
  int n = 0;
  for (auto &v : visit_) if (v.state == V_ENTER || v.state == V_IN) n++;
  return n;
}

void Visitors::enterDone(Kind k, uint32_t now) {
  visit_[k].state = V_IN;
  visit_[k].at = now + (uint32_t)frand(45000, 100000);  // how long it stays
}

void Visitors::leaveDone(Kind k, uint32_t now) {
  visit_[k].state = V_OFF;
  visit_[k].at = now + (uint32_t)frand(25000, 60000);   // earliest comeback
}

void Visitors::update(const Tick &tk, FoodPool &food, int fishSlots, int targetSlots) {
  schedule(tk.now, fishSlots, targetSlots);
  updateJelly(tk);
  updateHorse(tk, food);
  updateCrab(tk, food);
}

void Visitors::schedule(uint32_t now, int fishSlots, int targetSlots) {
  for (int i = 0; i < KIND_N; i++) {
    if (now - lastMove_ < STAGGER_MS) break;
    Kind kind = (Kind)i;
    Visit &v = visit_[i];
    if (v.state == V_IN && now > v.at) {
      bool busy = false;
      if (kind == HORSE) busy = horse_.mode != 0 || horse_.chomp > 0;  // changing stalks or eating
      if (kind == CRAB) busy = crab_.sat > 0.5f && crab_.sat < 5.5f && !crab_.moving;
      if (busy) continue;
      float x = kind == JELLY ? jelly_.x : (kind == HORSE ? horse_.x : crab_.x);
      v.dir = x < W / 2 ? -1 : 1;
      v.state = V_LEAVE;
      lastMove_ = now;
      Serial.printf("[aquarium] leave %s\n", v.name);
    } else if (v.state == V_OFF && now > v.at) {
      // Tank is full, or two visitors are already in: try again a bit later.
      if (present() >= 2 || fishSlots + present() + 1 > targetSlots) { v.at = now + (uint32_t)frand(5000, 10000); continue; }
      bool fromRight = esp_random() & 1;
      v.dir = fromRight ? -1 : 1;
      v.state = V_ENTER;
      lastMove_ = now;
      float edge = fromRight ? W + 20 : -20;
      switch (kind) {
        case JELLY:
          jelly_.x = edge; jelly_.y = frand(SURFACE_Y + 35, FLOOR_Y - 90); jelly_.vx = v.dir * 0.28f; jelly_.vy = 0;
          break;
        case HORSE:
          horse_.x = edge; horse_.y = frand(SURFACE_Y + 60, FLOOR_Y - 40); horse_.vx = horse_.vy = 0;
          horse_.stalk = fromRight && rightWeed() ? 2 : (int)(esp_random() % 2);
          horse_.mode = 1; horse_.face = v.dir; horse_.sat = 0;
          break;
        default:
          crab_.x = edge; crab_.sat = 0; crab_.pauseUntil = 0;
          break;
      }
      Serial.printf("[aquarium] enter %s\n", v.name);
    }
  }
}

void Visitors::updateJelly(const Tick &tk) {
  const float k = tk.k;
  const Visit &v = visit_[JELLY];
  Jelly &j = jelly_;
  if (v.state == V_OFF) return;
  if (j.y > FLOOR_Y - 90 && j.next > tk.now + 300) j.next = tk.now + 300;
  if (tk.now > j.next && j.y > SURFACE_Y + 40) {
    j.vy -= 0.7f; j.pulse = 1;
    j.next = tk.now + (uint32_t)frand(1800, 3200);
  }
  j.vy = (j.vy + 0.01f * k) * powf(0.97f, k);
  j.y = clampf(j.y + j.vy * k, SURFACE_Y + 25, FLOOR_Y - 70);
  if (v.state == V_IN) {
    if (frand(0, 1) < 0.003f) j.vx = frand(-0.15f, 0.15f);
    if (j.x < 40) j.vx = fabsf(j.vx);
    if (j.x > W - 40) j.vx = -fabsf(j.vx);
  } else {
    j.vx += (v.dir * 0.28f - j.vx) * clampf(0.02f * k, 0, 1);  // drift in / out with the current
  }
  j.x += j.vx * k;
  if (v.state == V_ENTER && j.x > 45 && j.x < W - 45) enterDone(JELLY, tk.now);
  if (v.state == V_LEAVE && (j.x < -25 || j.x > W + 25)) leaveDone(JELLY, tk.now);
  j.pulse = fmaxf(0, j.pulse - 0.04f * k);
}

void Visitors::updateHorse(const Tick &tk, FoodPool &food) {
  const float k = tk.k;
  const uint32_t now = tk.now;
  const Visit &v = visit_[HORSE];
  Seahorse &h = horse_;
  if (v.state == V_OFF) return;
  if (v.state == V_LEAVE) {
    // let go of the stalk and drift out of the tank
    float tx = v.dir > 0 ? W + 30 : -30;
    float a = clampf(0.04f * k, 0, 1);
    h.vx += (clampf((tx - h.x) * 0.05f, -0.3f, 0.3f) - h.vx) * a;
    h.vy += (clampf((HORSE_SWIM_Y - h.y) * 0.02f, -0.1f, 0.1f) - h.vy) * a;
    h.x += h.vx * k; h.y += h.vy * k;
    h.face = v.dir; h.mode = 1;
    if (h.x < -25 || h.x > W + 25) leaveDone(HORSE, now);
    return;
  }
  // Grip point: segment 3 of the stalk; the tail curls there, the body sits above it.
  float gx, gy;
  stalkPoint(h.stalk, 3, tk.t, gx, gy);
  float holdFace = STALKS[h.stalk].x < W / 2 ? 1 : -1;
  float face = h.mode == 0 ? holdFace : h.face;
  float ax = gx + face * 4, ay = gy - 15;

  float sx = h.x + h.face * 10, sy = h.y - 17;  // snout tip
  Food *near = nullptr; float nd = 40 * 40;     // only food within 40 px of the snout
  if (h.sat < h.appetite) {
    for (auto &fd : food.items) {
      if (!fd.on || !fd.inWater || fd.rest) continue;
      float dd = (fd.x - sx) * (fd.x - sx) + (fd.y - sy) * (fd.y - sy);
      if (dd < nd) { nd = dd; near = &fd; }
    }
  }

  float tx = ax, ty = ay, sp, a;
  if (v.state == V_ENTER) near = nullptr;  // reach a stalk before eating
  if (h.mode == 0) {
    // holding on: lean out at most 12 px to suck in food
    if (near) { tx += clampf(near->x - sx, -12, 12); ty += clampf(near->y - sy, -12, 12); }
    sp = 0.5f; a = clampf(0.15f * k, 0, 1);
    if (now > h.until && !near) {
      int next = rightWeed() ? (h.stalk + 1 + esp_random() % 2) % 3 : 1 - (h.stalk % 2);
      h.stalk = next; h.mode = 1;
    }
  } else {
    // swim slowly to another stalk
    sp = 0.22f; a = clampf(0.04f * k, 0, 1);
    if (fabsf(ax - h.x) + fabsf(ay - h.y) < 3) {
      h.mode = 0;
      h.until = now + (uint32_t)frand(25000, 50000);
      if (v.state == V_ENTER) enterDone(HORSE, now);
    }
  }
  h.vx += (clampf((tx - h.x) * 0.05f, -sp, sp) - h.vx) * a;
  h.vy += (clampf((ty - h.y) * 0.05f, -sp, sp) - h.vy) * a;
  h.x += h.vx * k; h.y += h.vy * k;
  h.face = h.mode == 0 ? holdFace : (fabsf(h.vx) > 0.03f ? (h.vx > 0 ? 1 : -1) : h.face);
  h.sat = fmaxf(0, h.sat - k * 0.033f / 10.0f);
  h.chomp = fmaxf(0, h.chomp - 0.08f * k);
  sx = h.x + h.face * 10; sy = h.y - 17;
  if (near && (near->x - sx) * (near->x - sx) + (near->y - sy) * (near->y - sy) < 7 * 7) {
    near->on = false; h.sat += 1; h.chomp = 1;
  }
}

void Visitors::updateCrab(const Tick &tk, FoodPool &food) {
  const float k = tk.k;
  const uint32_t now = tk.now;
  const Visit &v = visit_[CRAB];
  Crab &c = crab_;
  if (v.state == V_OFF) return;
  if (v.state != V_IN) {
    // scuttle sideways in / out
    c.moving = true;
    c.dir = v.dir;
    c.x += c.dir * 0.35f * k;
    if (v.state == V_ENTER && c.x > 120 * SX && c.x < 235 * SX) enterDone(CRAB, now);
    if (v.state == V_LEAVE && (c.x < -25 || c.x > W + 25)) leaveDone(CRAB, now);
    return;
  }
  Food *near = nullptr; float nd = 70;
  if (c.sat < 6) {
    for (auto &fd : food.items) {
      if (!fd.on || !fd.rest || fd.x < 112 * SX || fd.x > 243 * SX) continue;
      float dd = fabsf(fd.x - c.x);
      if (dd < nd) { nd = dd; near = &fd; }
    }
  }
  if (near) {
    c.dir = near->x > c.x ? 1 : -1;
    if (nd < 6) { near->on = false; c.sat += 1; c.pauseUntil = now + 600; }
  } else if (now > c.pauseUntil && frand(0, 1) < 0.004f) {
    c.pauseUntil = now + (uint32_t)frand(1000, 3000);
  }
  c.moving = now > c.pauseUntil;
  if (c.moving) c.x += c.dir * (near ? 0.45f : 0.3f) * k;
  if (!near && (c.x < 115 * SX || c.x > 240 * SX || frand(0, 1) < 0.002f)) c.dir = -c.dir;
  c.x = clampf(c.x, 115 * SX, 240 * SX);
  c.sat = fmaxf(0, c.sat - k * 0.033f / 8.0f);
}

void Visitors::addBodies(Crowd &crowd) const {
  if (visit_[HORSE].state != V_OFF) crowd.add({horse_.x, horse_.y - 4, 9, 22, &horse_, false});
  if (visit_[JELLY].state != V_OFF) crowd.add({jelly_.x, jelly_.y + 8, 12, 18, &jelly_, false});
  if (visit_[CRAB].state != V_OFF) crowd.add({crab_.x, FLOOR_Y - 7, 15, 9, &crab_, false});
}

void Visitors::trace(uint32_t now) const {
  static const char *names[KIND_N] = {"jellyfish", "seahorse", "crab"};
  float xs[KIND_N] = {jelly_.x, horse_.x, crab_.x}, ys[KIND_N] = {jelly_.y, horse_.y, FLOOR_Y - 7};
  for (int i = 0; i < KIND_N; i++)
    if (visit_[i].state != V_OFF)
      Serial.printf("T %lu X %s %d %.0f %.0f\n", (unsigned long)now, names[i], visit_[i].state, xs[i], ys[i]);
}

void Visitors::drawJelly(M5Canvas &cv, float t) const {
  if (visit_[JELLY].state != V_OFF) ::drawJelly(cv, jelly_, t);
}

void Visitors::draw(M5Canvas &cv, float t) const {
  if (visit_[JELLY].state != V_OFF) ::drawJelly(cv, jelly_, t);
  if (visit_[CRAB].state != V_OFF) drawCrab(cv, crab_, t);
  if (visit_[HORSE].state != V_OFF) drawSeahorse(cv, horse_, t);
}
