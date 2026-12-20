#include "reef.h"
#include "trace.h"

// Two homes from day one, then one new home every one or two days for the first week.
const Home HOMES[HOME_N] = {
    {HK_ANEMONE, 100 * SX, 0},  // the clownfish's anemone
    {HK_WEED, 31 * SX, 0},      // left seaweed clump (stalks 0 and 1)
    {HK_CORAL, 72 * SX, 1},
    {HK_SAND, 186 * SX, 3},     // snail shell and starfish
    {HK_CAVE, 236 * SX, 5},     // rock arch
    {HK_WEED, 300 * SX, 7},     // right seaweed (stalk 2)
};

namespace {
constexpr uint32_t MAGIC = 0x52454631;  // "REF1"
constexpr float GROW_DAYS = 0.25f;      // a new home takes 6 h to grow to full size

struct ReefSave {
  uint32_t magic, born, last;
  int16_t tzMin;
  uint8_t real, pad;
  Kin kin[SPECIES_N];
};

uint32_t stayS() { return (uint32_t)frand(STAY_MIN_S, STAY_MAX_S); }

constexpr uint32_t NEST_MAGIC = 0x4E535431;  // "NST1"
struct NestSave {
  uint32_t magic;
  Nest nest[HOME_N];
  uint16_t kids[SPECIES_N];
  uint16_t book, pad;
  uint32_t bookAt[8];
};

// Family events go in the behaviour trace like the fish's own (uid 0: the reef).
void nestEv(int sp, const char *what, int n) {
  Serial.printf("[reef] %s %s %d\n", SPECIES[sp].name, what, n);
  if (trace::on) Serial.printf("E %lu 0 %s %s %d\n", (unsigned long)millis(), SPECIES[sp].name, what, n);
}
}  // namespace

const char *const MOMENT_NAMES[M_N] = {"kiss", "bubble", "whale", "moon"};

void Reef::begin() {
  prefs_.begin("reef", false);
  ReefSave s;
  bool ok = prefs_.getBytes("save", &s, sizeof(s)) == sizeof(s) && s.magic == MAGIC;
  clock_.begin(ok ? s.last : 0, ok && s.real);
  if (ok) {
    born_ = s.born; tzMin_ = s.tzMin;
    memcpy(kin_, s.kin, sizeof(kin_));
    NestSave ns;
    if (prefs_.getBytes("nest", &ns, sizeof(ns)) == sizeof(ns) && ns.magic == NEST_MAGIC) {
      memcpy(nest_, ns.nest, sizeof(nest_));
      memcpy(kids_, ns.kids, sizeof(kids_));
      book_ = ns.book;
      memcpy(bookAt_, ns.bookAt, sizeof(bookAt_));
    }
  } else {
    reset();
  }
  saveNow();
  Serial.printf("[reef] %s age=%.2fd clock=%s rtc=%d residents=%d\n", ok ? "loaded" : "new", ageDays(),
                clock_.real() ? "real" : "stand-in", clock_.rtcValid(), residents());
}

// A new reef: the clownfish already lives in the anemone, everything else is still a visitor.
void Reef::reset() {
  born_ = now();
  for (auto &k : kin_) { k = {}; k.home = -1; }
  memset(nest_, 0, sizeof(nest_)); memset(kids_, 0, sizeof(kids_));
  book_ = 0; memset(bookAt_, 0, sizeof(bookAt_));
  for (int i = 0; i < SPECIES_N; i++)
    if (SPECIES[i].home == HK_ANEMONE) { settle(i); break; }
  saveNow();
}

void Reef::saveNow() {
  ReefSave s = {};
  s.magic = MAGIC; s.born = born_; s.last = now(); s.tzMin = tzMin_; s.real = clock_.real();
  memcpy(s.kin, kin_, sizeof(kin_));
  prefs_.putBytes("save", &s, sizeof(s));
  NestSave ns = {};
  ns.magic = NEST_MAGIC; ns.book = book_;
  memcpy(ns.nest, nest_, sizeof(nest_)); memcpy(ns.kids, kids_, sizeof(kids_)); memcpy(ns.bookAt, bookAt_, sizeof(bookAt_));
  prefs_.putBytes("nest", &ns, sizeof(ns));
  dirty_ = false;
  savedAtMs_ = millis();
}

void Reef::update(uint32_t nowMs) {
  uint32_t since = nowMs - savedAtMs_;
  // Every 5 min regardless, so a clock without RTC resumes close to where it stopped.
  if ((dirty_ && since > 60000) || since > 300000) saveNow();
}

void Reef::setTime(uint32_t epoch, int tzMin) {
  int64_t shift = clock_.set(epoch);
  if (shift) shiftTimes(shift);
  tzMin_ = tzMin;
  saveNow();
  Serial.printf("[reef] time set epoch=%lu tz=%d shift=%lld rtc=%d\n", (unsigned long)epoch, tzMin, (long long)shift,
                clock_.rtcValid());
}

void Reef::shiftTimes(int64_t by) {
  born_ += by;
  for (auto &k : kin_) {
    if (k.until) k.until += by;
    if (k.since) k.since += by;
  }
  for (auto &n : nest_)
    for (uint32_t *t : {&n.mateSince, &n.eggsAt, &n.fryBorn, &n.restUntil}) if (*t) *t += by;
  for (auto &t : bookAt_) if (t) t += by;
}

float Reef::ageDays() const { return ((int64_t)now() - (int64_t)born_) / 86400.0f; }

float Reef::homeGrowth(int i) const {
  float age = ageDays(), u = HOMES[i].unlockDay;
  if (u <= 0) return 1;
  if (age < u) return 0;
  return 0.35f + 0.65f * clampf((age - u) / GROW_DAYS, 0, 1);
}

void Reef::homeSpot(int i, float ry, float &x, float &y) const {
  const Home &h = HOMES[i];
  switch (h.kind) {
    case HK_ANEMONE: x = h.x + frand(-26, 26); y = FLOOR_Y - 24 - frand(0, 26); break;
    case HK_WEED:  // in front of the stalks, on the open-water side
      x = h.x < W / 2 ? frand(h.x + 8, h.x + 45) : frand(h.x - 45, h.x - 8);
      y = FLOOR_Y - frand(30, 80);
      break;
    case HK_CORAL: x = h.x + frand(-18, 18); y = FLOOR_Y - 26 - frand(0, 20); break;
    case HK_SAND: x = h.x + frand(-30, 30); y = FLOOR_Y - ry - 4; break;
    case HK_CAVE: x = h.x + frand(-20, 20); y = FLOOR_Y - ry - frand(4, 16); break;
    default: x = h.x; y = FLOOR_Y - 40; break;
  }
}

int Reef::residents() const {
  int n = 0;
  for (auto &k : kin_) n += k.home >= 0;
  return n;
}

int Reef::freeHomeFor(int sp) const {
  for (int i = 0; i < HOME_N; i++) {
    if (HOMES[i].kind != SPECIES[sp].home || homeGrowth(i) < 1) continue;  // moves in once it has grown
    bool taken = false;
    for (auto &k : kin_) if (k.home == i) taken = true;
    if (!taken) return i;
  }
  return -1;
}

bool Reef::canSettle(int sp) const {
  const Kin &k = kin_[sp];
  return k.home < 0 && SPECIES[sp].home != HK_NONE && k.visits >= SETTLE_VISITS && k.bites >= SETTLE_BITES &&
         freeHomeFor(sp) >= 0;
}

int Reef::settle(int sp) {
  int h = freeHomeFor(sp);
  if (h < 0) return -1;
  Kin &k = kin_[sp];
  k.home = h; k.away = 0; k.since = now(); k.until = now() + stayS();
  if (!k.grow) k.grow = 1000;
  saveNow();
  Serial.printf("[reef] %s settled in home %d\n", SPECIES[sp].name, h);
  return h;
}

int Reef::speciesAt(int home) const {
  for (int sp = 0; sp < SPECIES_N; sp++) if (kin_[sp].home == home) return sp;
  return -1;
}

bool Reef::canCourt(int sp) const {
  const Kin &k = kin_[sp];
  return k.home >= 0 && !nest_[k.home].mate && now() - k.since >= PAIR_AFTER_S;
}

void Reef::pair(int sp) {
  Nest &n = nest_[kin_[sp].home];
  n.mate = 1; n.mateSince = now();
  nestEv(sp, "pair", kin_[sp].home);
  saveNow();
}

void Reef::updateNests(float night) {
  uint32_t t = now();
  for (int h = 0; h < HOME_N; h++) {
    Nest &n = nest_[h];
    if (!n.mate) continue;
    int sp = speciesAt(h);
    if (sp < 0) continue;
    if (!n.eggs && !n.fry && t >= n.restUntil && t - n.mateSince >= LAY_AFTER_S && night < 0.3f) {
      n.eggs = 2 + esp_random() % 3; n.eggsAt = t; dirty_ = true;
      nestEv(sp, "lay", n.eggs);
    } else if (n.eggs && t - n.eggsAt >= HATCH_S) {
      n.fry = n.eggs; n.eggs = 0; n.fryBorn = t; dirty_ = true;
      nestEv(sp, "hatch", n.fry);
    } else if (n.fry && t - n.fryBorn >= GROW_S) {
      kids_[sp] = (uint16_t)min(65535, kids_[sp] + n.fry);
      nestEv(sp, "fledge", n.fry);
      n.fry = 0; n.restUntil = t + REST_S; dirty_ = true;
    }
  }
}

float Reef::fryAge(int home) const {
  const Nest &n = nest_[home];
  return n.fry ? clampf((float)(now() - n.fryBorn) / GROW_S, 0, 1) : 0;
}

bool Reef::see(Moment m) {
  if (book_ & (1 << m)) return false;
  book_ |= 1 << m; bookAt_[m] = now(); dirty_ = true; newMs_ = millis();
  Serial.printf("[reef] moment %s seen for the first time\n", MOMENT_NAMES[m]);
  return true;
}

void Reef::breed() {
  uint32_t t = now();
  for (int sp = 0; sp < SPECIES_N; sp++) {
    int h = kin_[sp].home;
    if (h < 0) continue;
    Nest &n = nest_[h];
    n.mate = 1; n.mateSince = t - LAY_AFTER_S; n.eggs = 3; n.eggsAt = t - HATCH_S + 30; n.fry = 0; n.restUntil = 0;
  }
  saveNow();
}

void Reef::clearFamilies() {
  memset(nest_, 0, sizeof(nest_)); memset(kids_, 0, sizeof(kids_));
  book_ = 0; memset(bookAt_, 0, sizeof(bookAt_)); newMs_ = 0;
  saveNow();
}

namespace {
struct Out {
  uint8_t *b; int n, max;
  void u8(uint32_t v) { if (n < max) b[n] = (uint8_t)v; n++; }
  void u16(uint32_t v) { u8(v); u8(v >> 8); }
  void u32(uint32_t v) { u16(v); u16(v >> 16); }
};
}  // namespace

int Reef::snapshot(uint8_t *buf, int max, uint16_t inView) const {
  Out o{buf, 0, max};
  o.u8(0x03); o.u8(1);  // kind, layout version
  o.u32(now()); o.u32(born_); o.u16((uint16_t)tzMin_); o.u8(clock_.real());
  o.u8(SPECIES_N); o.u8(HOME_N); o.u8(M_N);
  o.u8(SETTLE_VISITS); o.u8(SETTLE_BITES);
  o.u32(HATCH_S); o.u32(GROW_S);
  o.u16(inView); o.u16(book_);
  for (int sp = 0; sp < SPECIES_N; sp++) {
    const Kin &k = kin_[sp];
    o.u16(k.visits); o.u16(k.bites); o.u8((uint8_t)k.home); o.u8(k.away); o.u16(k.grow);
    o.u32(k.since); o.u32(k.until); o.u16(kids_[sp]); o.u8(SPECIES[sp].home); o.u8(0);
  }
  for (int h = 0; h < HOME_N; h++) {
    const Nest &n = nest_[h];
    o.u8(HOMES[h].kind); o.u8((uint8_t)(homeGrowth(h) * 100 + 0.5f));
    o.u8(n.mate); o.u8(n.eggs); o.u8(n.fry); o.u8((uint8_t)HOMES[h].unlockDay);
    o.u32(n.mateSince); o.u32(n.eggsAt); o.u32(n.fryBorn);
  }
  for (int m = 0; m < M_N; m++) o.u32(bookAt_[m]);
  return o.n <= max ? o.n : 0;
}

void Reef::setAgeDays(float d) {
  born_ = now() - (uint32_t)(d * 86400);
  saveNow();
}

void Reef::print() const {
  Serial.printf("[reef] age=%.2fd clock=%s rtc=%d tz=%d now=%lu\n", ageDays(), clock_.real() ? "real" : "stand-in",
                clock_.rtcValid(), tzMin_, (unsigned long)now());
  for (int i = 0; i < HOME_N; i++) {
    const Nest &n = nest_[i];
    Serial.printf("[reef] home %d growth=%.2f mate=%d eggs=%d fry=%d fryAge=%.2f\n", i, homeGrowth(i), n.mate, n.eggs,
                  n.fry, fryAge(i));
  }
  Serial.printf("[reef] book=0x%x kids:", book_);
  for (int i = 0; i < SPECIES_N; i++) if (kids_[i]) Serial.printf(" %s=%u", SPECIES[i].name, kids_[i]);
  Serial.printf("\n");
  for (int i = 0; i < SPECIES_N; i++) {
    const Kin &k = kin_[i];
    Serial.printf("[reef] %-9s visits=%u bites=%u home=%d away=%d grow=%u in=%lds\n", SPECIES[i].name, k.visits,
                  k.bites, k.home, k.away, k.grow, k.until ? (long)((int64_t)k.until - now()) : 0L);
  }
}
