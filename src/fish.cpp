#include "fish.h"
#include "crowd.h"
#include "fish_draw.h"
#include "food.h"
#include "reef.h"
#include "scenery.h"
#include "trace.h"

static_assert(FishTank::N + 3 <= Crowd::MAX, "crowd must hold every fish plus the 3 visitors");

const Species SPECIES[SPECIES_N] = {
    // name, draw, size, body, fin, speed, habit, layer top, layer bottom, home
    {"blue", D_OVAL, 14, pal::Blue, pal::Cyan, 1.0f, H_CRUISE, 0.2f, 0.7f, HK_CORAL},
    {"angelfish", D_ANGEL, 13, pal::Yellow, pal::Orange, 0.9f, H_GRACEFUL, 0.15f, 0.6f, HK_WEED},
    {"green", D_DANIO, 9, pal::Green, pal::Yellow, 1.1f, H_DART, 0.25f, 0.75f, HK_WEED},
    {"clownfish", D_CLOWN, 11, pal::Orange, pal::White, 1.0f, H_HOST, 0.6f, 1.0f, HK_ANEMONE},
    {"puffer", D_PUFFER, 11, pal::Lime, pal::Yellow, 0.7f, H_PUFFER, 0.4f, 0.85f, HK_CAVE},
    {"goldfish", D_GOLD, 11, pal::Red, pal::Orange, 0.8f, H_FORAGE, 0.45f, 0.9f, HK_SAND},
    {"angler", D_ANGLER, 13, pal::Pink, pal::Yellow, 0.7f, H_AMBUSH, 0.72f, 1.0f, HK_CAVE},
    {"tetras", D_SCHOOL, 5, pal::Cyan, pal::Red, 1.3f, H_SCHOOL, 0.2f, 0.6f, HK_WEED},
    {"tang", D_TANG, 12, pal::Sky, pal::Yellow, 1.0f, H_LAP, 0.1f, 0.5f, HK_CORAL},
    {"shark", D_SHARK, 20, pal::White, pal::Sky, 1.1f, H_FAR, 0.25f, 0.6f, HK_NONE},
    {"turtle", D_TURTLE, 17, pal::Teal, pal::Green, 0.6f, H_FAR, 0.35f, 0.8f, HK_NONE},
    {"manta", D_MANTA, 18, pal::Purple, pal::Pink, 0.7f, H_FAR, 0.1f, 0.45f, HK_NONE},
};

// ---------- body extents ----------
static float bodyRy(const Fish &f) {
  float s = f.s * f.grow * f.zoom;
  switch (speciesOf(f).draw) {
    case D_ANGEL: return s * 0.9f;
    case D_PUFFER: return s * 0.75f * (1 + 0.45f * f.puff);
    case D_ANGLER: return s * 0.75f;
    case D_SCHOOL: return 12;
    default: return s * 0.62f;
  }
}

// Half width including the tail, for overlap checks.
static float bodyRx(const Fish &f) {
  float s = f.s * f.grow * f.zoom;
  switch (speciesOf(f).draw) {
    case D_SCHOOL: return 22;
    case D_PUFFER: return s * (0.9f + 0.35f * f.puff);
    default: return s * 1.3f;
  }
}

static float zoneY(const Species &c, float r) {
  float top = SURFACE_Y + 16, bot = FLOOR_Y - 10;
  return top + (bot - top) * (c.zTop + (c.zBot - c.zTop) * r);
}

// Picks the next destination for the fish's habit: sample a few points in its
// water layer and keep the one farthest from everybody else.
// Residents spend about half their time around their home.
bool FishTank::asleep(const Fish &f) const {
  return night_ > 0.6f && f.state == 1 && speciesOf(f).hab != H_AMBUSH;
}

void FishTank::setNight(float night, uint32_t now) {
  bool was = night_ > 0.6f, is = night > 0.6f;
  night_ = night;
  if (was == is) return;
  for (auto &f : fish_) {
    if (!f.on) continue;
    f.retargetAt = now; f.mode = 0;  // off to bed / waking up
    if (is) f.look = 0;              // nobody stays up watching
    else if (viewer_ && f.state == 1) startLooking(f, now);  // morning, and someone is there
  }
}

void FishTank::pickTarget(Fish &f, uint32_t now, const Crowd &crowd) const {
  const Species &c = speciesOf(f);
  float ry = bodyRy(f);
  if (asleep(f)) {
    // A resting place low down: by its home (a resident), or below where it is (a visitor).
    float x = f.x, y;
    if (f.home >= 0) reef_->homeSpot(f.home, ry, x, y);
    if (c.hab == H_HOST) { f.tx = x; f.ty = FLOOR_Y - 14; }
    else {
      f.tx = clampf(x + frand(-15, 15), 50, W - 50);
      f.ty = FLOOR_Y - ry - frand(4, 14);
    }
    f.retargetAt = now + (uint32_t)frand(15000, 30000);
    return;
  }
  float bx = f.x, by = f.y, bs = -1;
  // Decided once, so all candidates are home spots: home is usually not the emptiest water.
  bool goHome = f.home >= 0 && c.hab != H_HOST && (f.glow > 0 || frand(0, 1) < 0.55f);
  int kidHome = f.role == R_KID ? reef_->kin(f.sp).home : -1;  // back to see where it grew up
  if (kidHome >= 0 && (f.glow > 0 || frand(0, 1) < 0.5f)) goHome = true;
  // Darting fish already by their home keep hopping about instead of re-picking the same spot.
  if (goHome && c.hab == H_DART && f.glow <= 0 && fabsf(f.x - HOMES[f.home].x) < 60) goHome = false;
  for (int i = 0; i < 6; i++) {
    float x = frand(40, W - 40), y = zoneY(c, frand(0, 1));
    switch (c.hab) {
      case H_GRACEFUL:  // angelfish like to hang around the seaweed (residents: their own, below)
        if (f.home < 0 && frand(0, 1) < 0.6f) x = frand(0, 1) < 0.5f ? frand(50 * SX, 90 * SX) : frand(250 * SX, 285 * SX);
        break;
      case H_HOST:  // clownfish never leave the anemone
        x = ANEMONE_X + frand(-26, 26); y = FLOOR_Y - 24 - frand(0, 26);
        break;
      case H_FORAGE:  // goldfish often nose along the bottom
        if (frand(0, 1) < 0.4f) y = FLOOR_Y - ry - 4;
        break;
      case H_LAP:  // head for the other end of the tank
        x = f.x < W / 2 ? frand(W - 80, W - 45) : frand(45, 80);
        break;
      case H_DART:  // short hops only, bouncing off the side walls (clamping parked it there)
        x = f.x + frand(-70, 70);
        if (x < 40) x = 80 - x;
        if (x > W - 40) x = 2 * (W - 40) - x;
        y = clampf(f.y + frand(-35, 35), zoneY(c, 0), zoneY(c, 1));
        break;
      default: break;
    }
    if (goHome) {
      reef_->homeSpot(kidHome >= 0 ? kidHome : f.home, ry, x, y);
      x = clampf(x, 40, W - 40);
      y = clampf(y, SURFACE_Y + 16, FLOOR_Y - ry - 2);
    }
    float sc = crowd.roomAt(x, y, &f);
    if (sc > bs) { bs = sc; bx = x; by = y; }
  }
  f.tx = bx; f.ty = by;
  float dur;
  switch (c.hab) {
    case H_SCHOOL: dur = frand(2000, 4000); break;
    case H_AMBUSH: dur = frand(10000, 20000); break;
    case H_HOST: dur = frand(1500, 3000); break;
    case H_LAP: dur = 15000; break;
    default: dur = frand(3000, 8000);
  }
  // Going home: enough time to get there and hang around a bit, even for slow swimmers.
  if (goHome && c.hab != H_DART) dur = fmaxf(dur, frand(9000, 16000));
  f.retargetAt = now + (uint32_t)dur;
}

// ---------- trace ----------
static void ev(const Fish &f, const char *what, long detail = -1) {
  if (!trace::on) return;
  if (detail >= 0) Serial.printf("E %lu %u %s %s %ld\n", (unsigned long)millis(), f.uid, speciesOf(f).name, what, detail);
  else Serial.printf("E %lu %u %s %s\n", (unsigned long)millis(), f.uid, speciesOf(f).name, what);
}

void FishTank::trace(uint32_t now) const {
  for (auto &f : fish_) {
    if (!f.on) continue;
    static const char roles[] = "?SKMF";
    char r = f.role ? roles[f.role] : (f.home >= 0 ? 'R' : 'V');
    Serial.printf("T %lu F %u %s %c %d %u %.0f %.0f %.2f %.2f %.0f %.0f %.2f %.1f %.1f %d %d %u %.2f %u\n", (unsigned long)now,
                  f.uid, speciesOf(f).name, r, f.home, f.state, f.x, f.y, f.vx, f.vy, f.tx, f.ty,
                  f.face, f.sat, f.appetite, f.full, f.chasing, f.mode, f.puff, f.leadUid);
  }
}

// ---------- roster ----------
int FishTank::slotsUsed() const {
  int n = 0;
  for (auto &f : fish_) n += f.on && f.state != 2 && !follower(f);
  return n;
}

int FishTank::alive() const {
  int n = 0;
  for (auto &f : fish_) n += f.on;
  return n;
}

int FishTank::fullCount() const {
  int n = 0;
  for (auto &f : fish_) if (f.on) n += f.full;
  return n;
}

int FishTank::residentsInView() const {
  int n = 0;
  for (auto &f : fish_) n += f.on && f.home >= 0 && f.state != 2 && !follower(f);
  return n;
}

uint16_t FishTank::inViewMask() const {
  uint16_t m = 0;
  for (auto &f : fish_) if (f.on && f.state != 2) m |= 1 << f.sp;
  return m;
}

bool FishTank::inView(int sp) const {
  for (auto &f : fish_) if (f.on && f.sp == sp) return true;
  return false;
}

// Puts a fish of species sp in a free slot, inside the tank or at an edge (residents
// enter on their home's side). The caller sets home / leave time and picks a target.
Fish *FishTank::place(int sp, bool inside, uint32_t now, const Crowd &crowd) {
  Fish *slot = nullptr;
  for (auto &f : fish_) if (!f.on) { slot = &f; break; }
  if (!slot) return nullptr;
  Fish &f = *slot;
  memset(&f, 0, sizeof(f));
  f.on = true;
  f.sp = sp;
  f.uid = nextUid_++;
  f.home = -1;
  const Species &c = SPECIES[sp];
  f.s = c.s * frand(0.9f, 1.1f);
  f.grow = 1;
  f.zoom = 1;
  f.y = zoneY(c, frand(0.2f, 0.8f));
  if (inside) {
    f.state = 1;
    f.x = frand(50, W - 50);
    f.vx = frand(-0.4f, 0.4f);
  } else {
    bool fromRight = esp_random() & 1;
    if (reef_->resident(sp)) fromRight = HOMES[reef_->kin(sp).home].x > W / 2;
    f.state = 0;
    f.x = fromRight ? W + 40 : -40;
    f.vx = fromRight ? -0.6f : 0.6f;
  }
  f.face = f.vx >= 0 ? 1 : -1;
  f.phase = frand(0, 6);
  f.appetite = c.draw == D_SCHOOL ? 16 : 12 + fminf(f.s, 16) * 0.4f + frand(0, 3);  // 14-22 bites
  f.sat = frand(0, f.appetite * 0.2f);
  return &f;
}

// Picks a species that is not a resident, not in the tank, does not share a body colour
// with anyone present and fits the slot budget. inside=true places it directly in the tank.
// Big animals never come in: they only pass by far away (far.h).
bool FishTank::spawnVisitor(bool inside, uint32_t now, const Crowd &crowd, int visitorsPresent) {
  int used = slotsUsed() + visitorsPresent;
  int cand[SPECIES_N], n = 0;
  for (int i = 0; i < SPECIES_N; i++) {
    const Species &c = SPECIES[i];
    if (reef_->resident(i)) continue;
    if (goneAt_[i] && now - goneAt_[i] < 60000) continue;  // just left: no U-turn
    if (c.hab == H_FAR || used + 1 > targetSlots_) continue;
    bool clash = false;
    for (auto &f : fish_)
      if (f.on && (f.sp == i || speciesOf(f).body.c == c.body.c)) clash = true;
    if (!clash) cand[n++] = i;
  }
  if (!n) return false;
  // Prefer water layers that are still empty: skip species whose layer already has 2+ fish.
  {
    int keep[SPECIES_N], m = 0;
    for (int ci = 0; ci < n; ci++) {
      const Species &c = SPECIES[cand[ci]];
      float mid = (c.zTop + c.zBot) / 2;
      int crowded = 0;
      for (auto &f : fish_)
        if (f.on && f.state != 2 && speciesOf(f).zTop <= mid && mid <= speciesOf(f).zBot) crowded++;
      if (crowded < 2) keep[m++] = cand[ci];
    }
    if (m) { memcpy(cand, keep, sizeof(int) * m); n = m; }
  }
  int sp = cand[esp_random() % n];
  Fish *f = place(sp, inside, now, crowd);
  if (!f) return false;
  f->leaveAt = now + (uint32_t)(inside ? frand(25000, 80000) : frand(45000, 100000));
  if (!inside) reef_->kin(sp).visits++;
  pickTarget(*f, now, crowd);
  ev(*f, inside ? "start" : "enter", reef_->kin(sp).visits);
  Serial.printf("[aquarium] %s %s (visit %u)\n", inside ? "start" : "enter", SPECIES[sp].name, reef_->kin(sp).visits);
  return true;
}

// A resident comes into view: at boot where it was, or back from exploring.
bool FishTank::spawnResident(int sp, bool inside, uint32_t now, const Crowd &crowd) {
  Fish *f = place(sp, inside, now, crowd);
  if (!f) return false;
  Kin &k = reef_->kin(sp);
  uint32_t ep = reef_->now();
  if (k.away || k.until <= ep) k.until = ep + (uint32_t)frand(STAY_MIN_S, STAY_MAX_S);
  k.away = 0;
  f->home = k.home;
  f->grow = clampf(k.grow / 1000.0f, 1, 1.25f);
  pickTarget(*f, now, crowd);
  ev(*f, inside ? "start" : "back", k.home);
  Serial.printf("[aquarium] %s %s (resident, home %d)\n", inside ? "start" : "back", SPECIES[sp].name, k.home);
  return true;
}

Fish *FishTank::byUid(uint16_t uid) {
  for (auto &f : fish_) if (f.on && f.uid == uid) return &f;
  return nullptr;
}
const Fish *FishTank::byUid(uint16_t uid) const {
  for (auto &f : fish_) if (f.on && f.uid == uid) return &f;
  return nullptr;
}

// A suitor (one of a lone resident's kind, while the resident is in view) or, now and then, one
// of the young that grew up here coming back for a look round its old home.
bool FishTank::spawnSpecial(uint32_t now, const Crowd &crowd) {
  if (night_ > 0.5f) return false;
  bool fed = lastFoodAt_ && now - lastFoodAt_ < 60000;  // food in the water draws suitors
  if (frand(0, 1) < (fed ? 2 * COURT_CHANCE : COURT_CHANCE)) {
    for (auto &r : fish_) {
      if (!r.on || r.state != 1 || r.home < 0 || r.role != R_NONE || !reef_->canCourt(r.sp)) continue;
      bool already = false;
      for (auto &g : fish_) if (g.on && g.sp == r.sp && (g.role == R_SUITOR || g.role == R_MATE)) already = true;
      if (already) continue;
      Fish *f = place(r.sp, false, now, crowd);
      if (!f) return false;
      f->role = R_SUITOR;
      f->leaveAt = now + (uint32_t)frand(60000, 110000);
      pickTarget(*f, now, crowd);
      ev(*f, "suitor", r.uid);
      return true;
    }
  }
  if (frand(0, 1) < KID_CHANCE && reef_->now() - kidAt_ > KID_GAP_S) {
    int cand[SPECIES_N], n = 0;
    for (int sp = 0; sp < SPECIES_N; sp++) {
      if (!reef_->kids(sp)) continue;
      bool already = false;
      for (auto &g : fish_) if (g.on && g.sp == sp && g.role == R_KID) already = true;
      if (!already) cand[n++] = sp;
    }
    if (!n) return false;
    Fish *f = place(cand[esp_random() % n], false, now, crowd);
    if (!f) return false;
    f->role = R_KID;
    kidAt_ = reef_->now();
    f->glow = 1;  // straight to its old home first
    f->leaveAt = now + (uint32_t)frand(45000, 90000);
    pickTarget(*f, now, crowd);
    ev(*f, "kid", reef_->kids(f->sp));
    return true;
  }
  return false;
}

// Mates and young go where their resident goes: they join it as it comes in (or once they exist)
// and leave with it. Young that have grown up swim off for good.
void FishTank::updateFamilies(uint32_t now) {
  for (auto &f : fish_) {
    if (!f.on || !follower(f) || f.state == 2) continue;
    const Fish *l = byUid(f.leadUid);
    bool fledged = f.role == R_FRY && (f.home < 0 || !reef_->nest(f.home).fry);
    if (!l || l->state == 2 || fledged) {
      f.state = 2;
      f.exitX = l && l->state == 2 ? l->exitX : (f.x < W / 2 ? -60 : W + 60);
      ev(f, fledged ? "fledge" : "leave");
    } else if (f.role == R_FRY) {
      f.s = SPECIES[f.sp].s * (0.35f + 0.45f * reef_->fryAge(f.home));  // growing up
    }
  }
  for (auto &l : fish_) {
    if (!l.on || l.home < 0 || l.role != R_NONE || l.state == 2) continue;
    const Nest &n = reef_->nest(l.home);
    int mates = 0, fry = 0;
    for (auto &g : fish_)
      if (g.on && g.leadUid == l.uid && g.state != 2) { mates += g.role == R_MATE; fry += g.role == R_FRY; }
    int want = (n.mate && !mates) + max(0, min((int)n.fry, 3) - fry);
    for (int i = 0; i < want; i++) {
      bool mate = n.mate && !mates;
      Fish *f = place(l.sp, true, now, Crowd());  // position and state copied from the resident below
      if (!f) return;
      f->role = mate ? R_MATE : R_FRY;
      f->home = l.home;
      f->leadUid = l.uid;
      f->state = l.state;
      f->x = l.x + (l.state == 0 ? 0 : frand(-12, 12)); f->y = l.y + frand(-6, 10);
      f->vx = l.vx; f->face = l.face;
      if (mate) { mates = 1; f->grow = clampf(reef_->kin(l.sp).grow / 1000.0f, 1, 1.25f); }
      else f->s = SPECIES[l.sp].s * (0.35f + 0.45f * reef_->fryAge(l.home));
      ev(*f, mate ? "mate" : "fry", l.uid);
    }
  }
}

void FishTank::bubbleUp(float x, float y) {
  int k = 0;
  for (auto &b : bubs_)
    if (!b.on && k < 3) { b = {x + frand(-2, 2), y - k * 5.0f, 1.5f + k * 0.5f, true}; k++; }
}

void FishTank::init(uint32_t now, const Crowd &crowd, int visitorsPresent, Reef &reef) {
  reef_ = &reef;
  targetSlots_ = 5;
  uint32_t ep = reef.now();
  // Residents that were in view when the tank went off are still here, up to the cap;
  // the others count as out exploring and come back over the next few minutes.
  for (int sp = 0; sp < SPECIES_N; sp++) {
    const Kin &k = static_cast<const Reef &>(reef).kin(sp);
    if (!reef.resident(sp) || k.away) continue;
    if (residentsInView() < RES_ON_MAX) { spawnResident(sp, true, now, crowd); continue; }
    Kin &w = reef.kin(sp);
    w.away = 1; w.until = ep + (uint32_t)frand(120, 600);
  }
  for (int i = 0; i < 3 && alive() < 3; i++) spawnVisitor(true, now, crowd, visitorsPresent);
  nextSpawnAt_ = now + 10000;
}

void FishTank::updateRoster(uint32_t now, bool foodSinking, int visitorsPresent, const Crowd &crowd) {
  const Reef &rf = *reef_;
  const uint32_t ep = rf.now();
  auto leave = [](Fish &f) { f.state = 2; f.exitX = f.x < W / 2 ? -60 : W + 60; ev(f, "leave"); };
  auto dueBack = [&](int sp) {
    const Kin &k = rf.kin(sp);
    return rf.resident(sp) && k.away && k.until <= ep && !inView(sp);
  };

  // Food going in calls the residents that are out exploring back home.
  if (foodSinking)
    for (int sp = 0; sp < SPECIES_N; sp++)
      if (rf.resident(sp) && rf.kin(sp).away && rf.kin(sp).until > ep + 15)
        reef_->kin(sp).until = ep + (uint32_t)frand(3, 15);

  if (foodSinking) lastFoodAt_ = now;
  bool mealtime = now - lastFoodAt_ < 60000;  // nobody goes exploring in the middle of a feed

  reef_->updateNests(night_);
  updateFamilies(now);

  int active = 0;
  for (auto &f : fish_) {
    if (!f.on) continue;
    active++;
    if (follower(f)) continue;  // they go with their resident (updateFamilies)
    if (f.state != 1 || f.chasing || foodSinking) continue;  // stay while food is falling
    if (f.home < 0) {
      if (now <= f.leaveAt) continue;
      if (f.role == R_SUITOR) {
        Fish *r = nullptr;
        for (auto &g : fish_) if (g.on && g.sp == f.sp && g.home >= 0 && g.role == R_NONE && g.state == 1) r = &g;
        // Remembered over visits: it stays after a few visits, sooner if it was fed.
        courtBites_[f.sp] = (uint8_t)min(255, courtBites_[f.sp] + f.biteN);
        courtVisits_[f.sp] = (uint8_t)min(255, courtVisits_[f.sp] + 1);
        f.biteN = 0;
        bool won = courtBites_[f.sp] >= COURT_BITES || courtVisits_[f.sp] >= COURT_VISITS;
        if (r && won && rf.canCourt(f.sp)) {  // it stays: the pair is made
          courtBites_[f.sp] = courtVisits_[f.sp] = 0;
          reef_->pair(f.sp);
          f.role = R_MATE; f.home = r->home; f.leadUid = r->uid; f.glow = 1;
          ev(f, "pair", r->uid);
        } else {
          leave(f);
        }
      } else if (f.role == R_NONE && rf.canSettle(f.sp)) {  // it doesn't leave this time: it moves in
        f.home = reef_->settle(f.sp);
        f.glow = 1;
        ev(f, "settle", f.home);
        if (residentsInView() > RES_ON_MAX) {  // make room: whoever is due out first goes in 1-3 min
          Fish *first = nullptr;
          for (auto &g : fish_)
            if (g.on && g.home >= 0 && g.state == 1 && &g != &f && (!first || rf.kin(g.sp).until < rf.kin(first->sp).until))
              first = &g;
          if (first) reef_->kin(first->sp).until = ep + (uint32_t)frand(60, 180);
        }
        pickTarget(f, now, crowd);
      } else {
        leave(f);
      }
    } else if (ep >= rf.kin(f.sp).until && night_ > 0.5f && residentsInView() <= RES_ON_MAX) {
      reef_->kin(f.sp).until = ep + (uint32_t)frand(STAY_MIN_S, STAY_MAX_S);  // asleep at home, no trips
    } else if (ep >= rf.kin(f.sp).until && (!mealtime || residentsInView() > RES_ON_MAX)) {
      bool waiting = false;
      for (int sp = 0; sp < SPECIES_N; sp++) waiting |= dueBack(sp);
      Kin &k = reef_->kin(f.sp);
      if ((waiting && residentsInView() >= RES_ON_MAX) || residentsInView() > RES_ON_MAX || frand(0, 1) < TRIP_CHANCE) {
        k.away = 1;
        k.until = ep + (uint32_t)frand(TRIP_MIN_S, TRIP_MAX_S);
        ev(f, "trip", (k.until - ep) / 60);
        leave(f);
        Serial.printf("[aquarium] %s goes exploring for %lu min\n", speciesOf(f).name, (unsigned long)((k.until - ep) / 60));
      } else {
        k.until = ep + (uint32_t)frand(STAY_MIN_S, STAY_MAX_S);
      }
    }
  }
  auto used = [&] { return slotsUsed() + visitorsPresent; };
  if ((foodSinking || active == 0) && used() < targetSlots_ && nextSpawnAt_ > now + 3000)
    nextSpawnAt_ = now + (uint32_t)frand(1500, 3000);
  if (now >= nextSpawnAt_) {
    targetSlots_ = night_ > 0.5f ? 3 + (esp_random() % 2)                     // 3-4 at night
                                 : 4 + (esp_random() % 2) + (frand(0, 1) < 0.25f ? 1 : 0);  // 4-6, visitors included
    bool came = false;
    if (residentsInView() < RES_ON_MAX)  // residents coming home go first
      for (int sp = 0; sp < SPECIES_N && !came; sp++)
        if (dueBack(sp) && used() < targetSlots_) came = spawnResident(sp, false, now, crowd);
    if (!came && used() < targetSlots_) came = spawnSpecial(now, crowd);
    if (!came && used() < targetSlots_) spawnVisitor(false, now, crowd, visitorsPresent);
    nextSpawnAt_ = now + (uint32_t)(frand(8000, 16000) * (1 + 2 * night_));  // fewer passers-by at night
  }
}

// ---------- someone at the glass ----------
void FishTank::startLooking(Fish &f, uint32_t now) {
  f.look = 0;
  if (speciesOf(f).hab == H_AMBUSH) return;  // the anglerfish stays put in its lurk
  if (asleep(f)) return;                     // asleep: doesn't notice you
  if (f.home >= 0) f.lookAt = now + (uint32_t)frand(300, 1000);  // residents know you
  else if (frand(0, 1) < 0.65f) f.lookAt = now + (uint32_t)frand(1500, 4000);
  else return;  // a shy visitor
  f.look = 1;
}

void FishTank::pickWatchSpot(Fish &f, const Crowd &crowd) const {
  const Species &c = speciesOf(f);
  if (c.hab == H_HOST) {  // peeks out over the top of the anemone
    float hx = f.home >= 0 ? HOMES[f.home].x : ANEMONE_X;
    f.lx = hx + frand(-8, 8); f.ly = FLOOR_Y - 38 - frand(0, 8);
    return;
  }
  // Front and centre, spread out: the emptiest of a few spots.
  float ry = bodyRy(f), bs = -1;
  for (int i = 0; i < 6; i++) {
    float x = frand(95, W - 95), y = clampf(zoneY(c, frand(0, 1)), SURFACE_Y + 40, FLOOR_Y - 50 - ry);
    float sc = crowd.roomAt(x, y, &f);
    if (sc > bs) { bs = sc; f.lx = x; f.ly = y; }
  }
}

void FishTank::setViewer(bool near, uint32_t now) {
  if (near == viewer_) return;
  viewer_ = near;
  if (trace::on) Serial.printf("V %lu %d\n", (unsigned long)now, near);
  for (auto &f : fish_) {
    if (!f.on) continue;
    if (near) { if (f.state == 1) startLooking(f, now); }
    else if (f.look) { if (f.look == 2) ev(f, "unlook"); f.look = 0; f.retargetAt = now; }
  }
}

void FishTank::knock(float x, float y, uint32_t now) {
  knockX_ = x; knockY_ = y; knockRing_ = 1;
  if (trace::on) Serial.printf("K %lu %.0f %.0f\n", (unsigned long)now, x, y);
  for (auto &f : fish_) {
    if (!f.on || f.state == 2) continue;
    float dx = f.x - x, dy = f.y - y, d = sqrtf(dx * dx + dy * dy) + 0.001f;
    if (d > 110) continue;
    const Species &c = speciesOf(f);
    float kick = 2.6f * c.speed * (1 - d / 160);
    f.vx += dx / d * kick; f.vy += dy / d * kick * 0.6f;
    f.scaredUntil = now + (uint32_t)frand(900, 1500);
    f.kx = x; f.ky = y; f.kside = dx >= 0 ? 1 : -1;
    f.chasing = false; f.reactAt = 0;
    // Then curiosity: residents soon, most visitors a bit later, some never (nor the lurking
    // anglerfish). curiousUntil is a cap; once back it looks for 2.5-4 s.
    if (c.hab == H_AMBUSH || asleep(f)) f.curiousAt = 0;  // woken at night: darts off, then back to bed
    else if (f.home >= 0) f.curiousAt = f.scaredUntil + (uint32_t)frand(400, 1200);
    else if (frand(0, 1) < 0.75f) f.curiousAt = f.scaredUntil + (uint32_t)frand(1800, 3500);
    else f.curiousAt = 0;
    f.curiousUntil = f.curiousAt ? f.curiousAt + 9000 : 0;
    f.kArrived = false;
    ev(f, "scared", (long)d);
  }
}

void FishTank::addBodies(Crowd &crowd) const {
  for (auto &f : fish_)
    if (f.on && !follower(f)) crowd.add({f.x, f.y, bodyRx(f), bodyRy(f) * 1.1f + 2, &f, f.chasing});  // family keeps close
}

void FishTank::draw(M5Canvas &cv, float t) const {
  if (knockRing_ > 0)  // a faint ring where the glass was tapped
    cv.drawCircle(knockX_, knockY_, 4 + (1 - knockRing_) * 18, knockRing_ > 0.5f ? pal::White.g : pal::Bubble.g);
  // Eggs by the homes: a little cluster, glowing softly in the parents' colour.
  for (int h = 0; h < HOME_N; h++) {
    const Nest &n = reef_->nest(h);
    if (!n.eggs || !reef_->homeOpen(h)) continue;
    int sp = -1;
    for (int i = 0; i < SPECIES_N; i++) if (reef_->kin(i).home == h) sp = i;
    if (sp < 0) continue;
    const Neon &col = SPECIES[sp].body;
    float pulse = 0.6f + 0.4f * sinf(t * 2 + h);
    for (int e = 0; e < n.eggs; e++) {
      int ex = (int)HOMES[h].x + (e % 3) * 4 - 4 + (h % 2 ? 6 : -6), ey = (int)FLOOR_Y - 5 - (e / 3) * 4;
      cv.drawCircle(ex, ey, 2, dim565(col.c, pulse));
      cv.drawPixel(ex, ey, pal::White.c);
    }
  }
  for (auto &b : bubs_) if (b.on) cv.drawCircle(b.x, b.y, b.r, pal::Bubble.c);
  if (heartAt_ && millis() - heartAt_ < 2200) {  // a little heart rising between them
    float u = (millis() - heartAt_) / 2200.0f;
    int hx = (int)heartX_, hy = (int)(heartY_ - 14 * u);
    uint16_t hc = dim565(pal::Pink.c, 1 - 0.6f * u);
    cv.fillCircle(hx - 2, hy, 2, hc); cv.fillCircle(hx + 2, hy, 2, hc);
    cv.fillTriangle(hx - 4, hy + 1, hx + 4, hy + 1, hx, hy + 5, hc);
  }
  for (auto &f : fish_) {
    if (!f.on) continue;
    drawFish(cv, f, t);
    if (f.glow > 0) {  // just moved in: a ring opens up around it
      const Neon &n = speciesOf(f).body;
      cv.drawCircle(f.x, f.y, f.s * f.grow * 1.4f + (1 - f.glow) * 26, f.glow > 0.4f ? n.c : n.g);
    }
  }
}

// ---------- behaviour ----------
void FishTank::update(const Tick &tk, FoodPool &food, const Crowd &crowd, uint32_t shakeAt) {
  const float k = tk.k;
  const uint32_t now = tk.now;
  knockRing_ = fmaxf(0, knockRing_ - 0.07f * k);
  for (auto &b : bubs_) {
    if (!b.on) continue;
    b.y -= (0.5f + b.r * 0.1f) * k; b.x += sinf(b.y * 0.2f) * 0.2f * k;
    if (b.y < SURFACE_Y + 2) b.on = false;
  }
  for (auto &f : fish_) {
    if (!f.on) continue;
    const Species &c = speciesOf(f);
    float s = f.s * f.grow;
    bool scared = now < f.scaredUntil;
    bool curious = !scared && f.curiousAt && now >= f.curiousAt && now < f.curiousUntil;
    if (f.curiousUntil && now >= f.curiousUntil) { f.curiousAt = f.curiousUntil = 0; ev(f, "calm"); f.retargetAt = now; }
    float reach = c.draw == D_SCHOOL ? 0 : s;
    float d = f.face >= 0 ? 1 : -1;
    float mx = f.x + d * reach, my = f.y;  // mouth

    // Puffer: inflates when the tank is shaken or the anglerfish strikes close by, then slowly deflates.
    if (c.hab == H_PUFFER) {
      bool threat = now - shakeAt < 2500 || scared;
      for (auto &g : fish_)
        if (g.on && &g != &f && speciesOf(g).hab == H_AMBUSH && g.chasing && fabsf(g.x - f.x) < 60 && fabsf(g.y - f.y) < 40) threat = true;
      f.puff += ((threat ? 1.0f : 0.0f) - f.puff) * clampf((threat ? 0.15f : 0.02f) * k, 0, 1);
    }
    float ry = bodyRy(f);

    // Full at the appetite limit; hungry again once digested down to 70%.
    if (!f.full && f.sat >= f.appetite) { f.full = true; ev(f, "full"); }
    if (f.full && f.sat <= f.appetite * 0.7f) { f.full = false; ev(f, "hungry"); }
    float hunger = clampf(1 - f.sat / f.appetite, 0, 1);

    // Hungry fish chase food: falling pieces first (sand counts double distance);
    // fish on their way out don't bother.
    Food *best = nullptr; float bestD = 1e9f;
    if (!f.full && f.state != 2 && !scared && f.x > 0 && f.x < W && f.puff < 0.5f) {
      for (auto &fd : food.items) {
        if (!fd.on || !fd.inWater) continue;
        float dd = (fd.x - mx) * (fd.x - mx) + (fd.y - my) * (fd.y - my);
        if (fd.rest) dd *= 4;
        if (dd < bestD) { bestD = dd; best = &fd; }
      }
      if (c.hab == H_AMBUSH && bestD > 110 * 110) best = nullptr;  // anglerfish only strike nearby food
    }
    if (!best) { f.chasing = false; f.reactAt = 0; }
    else if (!f.chasing) {
      if (!f.reactAt) f.reactAt = now + (uint32_t)(c.hab == H_AMBUSH ? frand(60, 150) : frand(80, 300));
      if (now >= f.reactAt) { f.chasing = true; ev(f, "chase"); } else best = nullptr;
    }

    // Coming over to the viewer: starts at lookAt, then holds a spot and shifts it now and then.
    if (f.look && f.state == 1 && now >= f.lookAt) {
      if (f.look == 1) { pickWatchSpot(f, crowd); ev(f, "look"); }
      else if (speciesOf(f).hab == H_HOST) f.lx = clampf(f.lx + frand(-5, 5), ANEMONE_X - 10, ANEMONE_X + 10);
      else {  // shift a little, it doesn't wander off
        f.lx = clampf(f.lx + frand(-25, 25), 95, W - 95);
        f.ly = clampf(f.ly + frand(-12, 12), SURFACE_Y + 40, FLOOR_Y - 50 - bodyRy(f));
      }
      f.look = 2;
      f.lookAt = now + (uint32_t)frand(4000, 8000);
    }
    bool watching = f.look == 2 && f.state == 1;
    bool attending = false;  // hovering and turned towards the glass (watching or curious)
    float faceTo = 0;

    float dx, dy, dist, sp, ax, ay, a;
    if (best) {
      // Aim the mouth at the food and lead it by its sink speed.
      float d0 = sqrtf((best->x - mx) * (best->x - mx) + (best->y - my) * (best->y - my));
      float lead = best->rest ? 0 : fminf(40, d0 / 1.8f);
      dx = best->x - mx; dy = best->y + best->vy * lead - my;
      dist = sqrtf(dx * dx + dy * dy) + 0.001f;
      sp = (1.4f + 0.6f * hunger) * c.speed * fminf(1.0f, dist / 8.0f + 0.5f);  // hungrier = faster
      if (c.hab == H_AMBUSH) sp *= 1.6f;  // the ambush strike is quick
      ax = dx / dist * sp; ay = dy / dist * sp;
      a = clampf(0.12f * k, 0, 1);
    } else if (f.state == 2) {
      dx = f.exitX - f.x; dy = 0;
      dist = fabsf(dx) + 0.001f;
      sp = 0.8f * c.speed;
      ax = dx / dist * sp; ay = sinf(f.phase * 0.2f) * 0.1f;
      a = clampf(0.04f * k, 0, 1);
    } else if (scared) {
      // Dart away from where the glass was knocked; the clownfish dives into its anemone.
      if (c.hab == H_HOST) {
        f.tx = f.home >= 0 ? HOMES[f.home].x : ANEMONE_X; f.ty = FLOOR_Y - 12;
      } else {
        float ex = f.x - f.kx, ey = f.y - f.ky, ed = sqrtf(ex * ex + ey * ey) + 0.001f;
        f.tx = clampf(f.x + ex / ed * 90, 30, W - 30);
        f.ty = clampf(f.y + ey / ed * 50, SURFACE_Y + 20, FLOOR_Y - 20);
        // Pinned against the floor or the surface (asleep at the bottom, say): dart off sideways.
        if (fabsf(f.tx - f.x) < 45) f.tx = clampf(f.x + (ex >= 0 ? 60 : -60), 30, W - 30);
      }
      dx = f.tx - f.x; dy = f.ty - f.y;
      dist = sqrtf(dx * dx + dy * dy) + 0.001f;
      sp = 2.0f * c.speed;
      ax = dx / dist * sp; ay = dy / dist * sp * 0.7f;
      a = clampf(0.15f * k, 0, 1);
    } else if (curious || watching) {
      // Hover close to what caught its eye: the knock, or its spot in front of the glass.
      if (curious && c.hab == H_HOST) {  // the clownfish only peeks out of its anemone towards it
        float hx = f.home >= 0 ? HOMES[f.home].x : ANEMONE_X;
        f.tx = hx + clampf(f.kx - hx, -12, 12); f.ty = FLOOR_Y - 38;
        faceTo = f.kx >= hx ? 1 : -1;
      } else if (curious) {
        f.tx = clampf(f.kx + f.kside * (s * 1.4f + 10), 30, W - 30);
        f.ty = clampf(f.ky, SURFACE_Y + 20, FLOOR_Y - 20);
        faceTo = -f.kside;
      } else {
        f.tx = f.lx; f.ty = f.ly;
        faceTo = f.lx <= W / 2 ? 1 : -1;  // turned in towards the middle of the glass
      }
      dx = f.tx - f.x; dy = f.ty - f.y;
      dist = sqrtf(dx * dx + dy * dy) + 0.001f;
      sp = 1.0f * c.speed * fminf(1.0f, dist / 40.0f + 0.08f);  // normal pace there, then hover
      ax = dx / dist * sp; ay = dy / dist * sp * 0.8f;
      a = clampf(0.06f * k, 0, 1);
      attending = dist < 30;
      if (curious && attending && !f.kArrived) {
        f.kArrived = true;
        f.curiousUntil = min(f.curiousUntil, now + (uint32_t)frand(2500, 4000));
      }
    } else {
      float base = (f.full ? 0.32f : 0.55f) * c.speed, acc = 0.05f;
      bool arrived = fabsf(f.tx - f.x) + fabsf(f.ty - f.y) < 12;
      bool mayRetarget = true;
      if (asleep(f)) {  // swim down to its bed, then doze there
        bool far = fabsf(f.tx - f.x) + fabsf(f.ty - f.y) > 25;
        base = (far ? 0.45f : 0.1f) * c.speed; acc = far ? 0.04f : 0.02f;
      }
      else switch (c.hab) {
        case H_GRACEFUL: base *= 0.7f; acc = 0.03f; break;
        case H_DART:
          // dash, pause, dash
          f.timer -= k * 0.033f;
          if (f.timer <= 0) {
            f.mode = !f.mode;
            f.timer = f.mode ? frand(0.5f, 0.9f) : frand(0.8f, 2.0f);
            if (f.mode) pickTarget(f, now, crowd);
          }
          base = f.mode ? 1.5f * c.speed : 0.06f;
          acc = f.mode ? 0.15f : 0.08f;
          mayRetarget = false;
          break;
        case H_HOST: base = 0.6f * c.speed; acc = 0.08f; break;
        case H_PUFFER: base *= 1 - 0.6f * f.puff; acc = 0.03f; break;
        case H_AMBUSH: base = night_ > 0.6f ? 0.35f : 0.2f; acc = 0.03f; break;  // hunts at night
        case H_SCHOOL: base = 1.0f * c.speed; acc = 0.08f; break;
        case H_LAP: base = 0.75f * c.speed; break;
        default: break;
      }
      // (At night the family sleeps by its home like everyone else: see pickTarget.)
      if (const Fish *l = follower(f) && !asleep(f) ? byUid(f.leadUid) : nullptr) {
        // Mate trails a little behind its resident, the young in a little group under it.
        float ld = l->face >= 0 ? 1 : -1, ls = l->s * l->grow;
        int i = f.uid % 3;
        if (f.role == R_MATE && !f.kissUntil && night_ < 0.3f && !asleep(f) && frand(0, 1) < k / (30.0f * 150))
          f.kissUntil = now + 7000;  // every few minutes, swims over to touch noses
        if (f.kissUntil && now > f.kissUntil) f.kissUntil = 0;
        if (f.kissUntil) {
          f.tx = l->x + ld * ls * 1.7f; f.ty = l->y;  // in front of its partner, facing it
          float mdx = (f.x - ld * f.s * f.grow) - (l->x + ld * ls), mdy = f.y - l->y;
          if (mdx * mdx + mdy * mdy < 36 && f.face * ld < 0) {
            heartX_ = (f.x + l->x) / 2; heartY_ = l->y - ls; heartAt_ = now; f.kissUntil = 0;
            ev(f, "kiss");
            reef_->see(M_KISS);
          }
        } else if (f.role == R_MATE) {
          f.tx = l->x - ld * (ls * 1.6f + 6); f.ty = l->y + 7;
        } else {
          f.tx = l->x - ld * (ls * 0.6f + 8 + 9 * i) + 5 * sinf(tk.t * 0.9f + i * 2); f.ty = l->y + ls * 0.6f + 5 + 4 * i;
        }
        // No room behind it (its resident is by a side wall): keep to the open side instead.
        float m = f.s * f.grow + 8;
        if (f.tx < m || f.tx > W - m) f.tx = 2 * l->x - f.tx;
        f.tx = clampf(f.tx, m, W - m);
        f.ty = clampf(f.ty, SURFACE_Y + 14, FLOOR_Y - 8);
        float fd = fabsf(f.tx - f.x) + fabsf(f.ty - f.y);
        base = c.speed * (fd > 50 ? 1.6f : fminf(0.9f, fd / 30 + 0.1f));
        acc = fd > 40 ? 0.12f : 0.07f;  // fall behind, catch up
        mayRetarget = false;
      }
      if (f.state == 0) base = fmaxf(base, 0.55f * c.speed);  // swim in properly, lurk once inside
      // Now and then, by day, an idle fish blows a few bubbles.
      if (f.role == R_NONE && f.state == 1 && night_ < 0.3f && frand(0, 1) < k / (30.0f * 900)) {
        float d = f.face >= 0 ? 1 : -1;
        bubbleUp(f.x + d * s, f.y - 2);
        ev(f, "bubble");
        reef_->see(M_BUBBLE);
      }
      if (mayRetarget && (now > f.retargetAt || arrived)) pickTarget(f, now, crowd);
      dx = f.tx - f.x; dy = f.ty - f.y;
      dist = sqrtf(dx * dx + dy * dy) + 0.001f;
      bool steady = c.hab == H_LAP;
      sp = base * (steady ? 1.0f : fminf(1.0f, dist / 20.0f + 0.3f));
      ax = dx / dist * sp; ay = dy / dist * sp * 0.7f;
      if (c.hab == H_PUFFER) ay += sinf(tk.t * 1.5f + f.phase * 0.1f) * 0.08f;  // gentle bob
      a = clampf(acc * k, 0, 1);
    }

    // Keep out of each other's way, except when racing for food (and family stays close).
    if (!best && !follower(f)) {
      float sx, sy;
      if (crowd.repel(&f, f.x, f.y, bodyRx(f), bodyRy(f) * 1.1f + 2, sx, sy)) {
        ax += sx * 1.2f; ay += sy * 1.2f;
        a = fmaxf(a, clampf(0.1f * k, 0, 1));
        if (f.state == 1 && f.mode == 0 && !scared && !curious && !watching && crowd.roomAt(f.tx, f.ty, &f) < 1)
          pickTarget(f, now, crowd);
      }
    }

    f.vx += (ax - f.vx) * a; f.vy += (ay - f.vy) * a;
    f.x += f.vx * k; f.y += f.vy * k;

    float minY = SURFACE_Y + ry * 0.6f + 2, maxY = FLOOR_Y - ry - 2;
    f.y = clampf(f.y, minY, maxY);
    float margin = s + 6;
    if (f.state == 1) f.x = clampf(f.x, margin, W - margin);
    if (f.state == 0 && f.x > margin && f.x < W - margin) {
      f.state = 1;
      if (viewer_) startLooking(f, now);  // swam in while someone is at the glass
    }
    if (f.state == 2 && (f.x < -50 || f.x > W + 50)) {
      Serial.printf("[aquarium] leave %s\n", c.name);
      ev(f, "gone");
      goneAt_[f.sp] = now;
      f.on = false;
      continue;
    }
    // Hovering at the glass it turns half towards you (a narrower outline); otherwise it faces
    // where it swims.
    // Small shifts right at the glass are sidled, still facing you.
    if (faceTo != 0 && fabsf(f.vx) < (attending ? 0.7f : 0.3f))
      f.face += (faceTo * (attending ? 0.5f : 1.0f) - f.face) * clampf(0.06f * k, 0, 1);
    else if (fabsf(f.vx) > 0.06f) f.face += ((f.vx > 0 ? 1 : -1) - f.face) * clampf(0.12f * k, 0, 1);
    f.zoom += ((watching && attending ? 1.12f : 1.0f) - f.zoom) * clampf(0.04f * k, 0, 1);
    f.phase += k * (0.18f + fabsf(f.vx) * 0.35f);
    f.chomp = fmaxf(0, f.chomp - 0.08f * k);
    f.glow = fmaxf(0, f.glow - 0.012f * k);
    f.sat = fmaxf(0, f.sat - k * 0.033f / 3.0f);  // digest one bite every 3 s

    d = f.face >= 0 ? 1 : -1;
    mx = f.x + d * reach; my = f.y;
    float er = c.draw == D_SCHOOL ? 12 : 4 + fminf(s, 16) * 0.3f;
    if (best && (best->x - mx) * (best->x - mx) + (best->y - my) * (best->y - my) < er * er) {
      best->on = false;
      f.chomp = 1; f.sat += 1; f.grow = fminf(1.25f, f.grow + 0.01f);
      ev(f, "eat", (long)f.sat);
      Kin &kn = reef_->kin(f.sp);
      if (f.biteN < 255) f.biteN++;
      if (f.home < 0) { if (kn.bites < 65535) kn.bites++; }  // the reef remembers who you fed
      else if (f.role == R_NONE) kn.grow = (uint16_t)(f.grow * 1000);
    }
  }
}
