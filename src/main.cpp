// Neon line-art aquarium for M5Stack CoreS3, plus a snowy night diorama (snow_scene.h).
// - Two scenes, the aquarium and the snowy night: tap the near edge twice within 1 s to switch.
//   The current scene is remembered; the aquarium pauses while the other one shows.
// - Bright lines on black, meant to be viewed through a beam-splitter prism.
// - Food comes from the phone (BLE), or from a tap on the far edge of the case / prism (tap.h):
//   a pinch drops in at the surface.
// - A tap on the left, right or near edge: knocking on the glass. Fish nearby dart off, then come
//   back to look.
// - Touching the screen does nothing (it is under the prism), except the hold below.
// - Come close to the screen (LTR-553 proximity): the fish come to the glass to see you.
// - Hold the screen 1.2 s: rotate the picture 180 degrees (for mounting the prism), remembered.
// - The phone (web/) pours food over BLE and sets the clock when it connects.
// - The reef (reef.h) remembers its homes and resident fish across reboots.
// - Serial (for testing): "reef" prints the reef, "age <days>" pretends the reef is that old,
//   "feed <n>" drops n pieces of food in the middle, "time <epoch> <tz minutes>" sets the clock like
//   the phone does, "reset" starts a new reef and reboots, "trace 1|0" turns the per-fish
//   behaviour trace on / off (trace.h), "speed <x>" runs the reef clock x times faster.
//   "near 1|0|auto" pretends someone is (not) at the glass, "knock <x> <y>" taps the glass,
//   "hour <h>|auto" pretends it is that hour of the day, "breed" gives every resident a mate and
//   eggs about to hatch, "family clear" undoes all families and the moment book, "whale" sends a whale shark past, "moon 1|0|auto" forces the full moon, "ps" prints the proximity reading, "taplog 1|0" prints every bump the accelerometer feels.
//
// This file only wires the modules together; each one owns its own state.
#include <M5Unified.h>
#include "ble_link.h"
#include "config.h"
#include "crowd.h"
#include "device_pose.h"
#include "far.h"
#include "fish.h"
#include "food.h"
#include "neon.h"
#include "night.h"
#include "proximity.h"
#include "reef.h"
#include "scenery.h"
#include "snow_scene.h"
#include "stats.h"
#include "tap.h"
#include "trace.h"
#include "visitors.h"

bool trace::on = false;

#if AQUA_TOUCH
// Whether a hold switches to the snowy night (the board's shim: AQUA_HOLD=0 says no, when the
// tank is one scene of another program's, which switches on a hold itself).
bool aquaHoldSwitches();
#endif

namespace {

M5Canvas canvas(&M5.Display);

struct Aquarium {
  Reef reef;
  Proximity prox;  // someone in front of the tank
  TapSensor tap;   // knocks on the prism / case
  DevicePose pose;
  BleLink ble;
  FoodPool food;
  FishTank fish;
  Visitors visitors;
  FarLayer far;  // distant rocks and big animals passing by
  Crowd crowd;  // body boxes of all animals, rebuilt around the fish update
  Scenery scenery;
  Ripples ripples;
  Stats stats;
  SnowScene snow;
  NightLayer night;  // day and night by the real clock
  Preferences scenePrefs;
  uint8_t scene = 0;    // SCENE_AQUARIUM / SCENE_SNOW
  uint32_t nearTapAt = 0;  // last single tap on the near edge, for the double tap that switches
  float t = 0;          // animation clock (s)
  uint32_t lastMs = 0;
};
Aquarium aq;
enum : uint8_t { SCENE_AQUARIUM, SCENE_SNOW, SCENE_N };

void switchScene() {
  aq.scene = (aq.scene + 1) % SCENE_N;
  aq.scenePrefs.putUChar("id", aq.scene);
  Serial.printf("[aquarium] scene %d\n", aq.scene);
}

void rebuildCrowd() {
  aq.crowd.clear();
  aq.fish.addBodies(aq.crowd);
  aq.visitors.addBodies(aq.crowd);
}

#if AQUA_TOUCH
// A tap on the screen (AQUA_TOUCH): what the case taps do on the CoreS3, where you tap.
void touchTap(int x, int y, const Tick &tk) {
  if (aq.scene == SCENE_SNOW) {
    if (y < H / 3) aq.snow.tapFar();          // high up: snow drops off the lamp
    else aq.snow.tapSide(x < W / 2 ? -1 : 1);  // left or right: a gust
  } else if (y < SURFACE_Y + 30) {
    // Near the surface: a pinch of food drops in right there.
    for (int i = 0; i < 4; i++)
      aq.food.spawn(x + frand(-8, 8), SURFACE_Y - 12 - frand(0, 6), frand(-0.3f, 0.3f), frand(0, 0.5f), tk.t);
  } else {
    aq.fish.knock(x, y, tk.now);  // in the water: a knock on the glass there
  }
}
#endif

void handleInput(const Tick &tk) {
  aq.pose.update(tk.now);  // tilt still sloshes sinking food; a jolt scares the puffer
  if (aq.tap.update(tk.now)) {
    TapSensor::Edge e = aq.tap.lastEdge(aq.pose.flipped());
    if (e == TapSensor::NEAR) {
      bool second = aq.nearTapAt && tk.now - aq.nearTapAt < 1000;
      aq.nearTapAt = second ? 0 : tk.now;
      if (second) { switchScene(); return; }
    }
    if (aq.scene == SCENE_SNOW) {
      if (e == TapSensor::FAR) aq.snow.tapFar();
      else if (e != TapSensor::NEAR) aq.snow.tapSide(e == TapSensor::LEFT ? -1 : 1);
    } else if (e == TapSensor::FAR) {
      // Tapped on the far edge: a pinch of food drops in somewhere along the middle.
      float x = frand(90, W - 90);
      for (int i = 0; i < 4; i++)
        aq.food.spawn(x + frand(-8, 8), SURFACE_Y - 12 - frand(0, 6), frand(-0.3f, 0.3f), frand(0, 0.5f), tk.t);
    } else {
      // Any other edge knocks on the glass there; the near edge knocks the middle.
      aq.fish.knock(e == TapSensor::LEFT ? W / 2 - 60 : e == TapSensor::RIGHT ? W / 2 + 60 : W / 2, H / 2, tk.now);
    }
  }
  auto td = M5.Touch.getDetail();
#if AQUA_TOUCH
  if (td.wasClicked()) touchTap(td.x, td.y, tk);
  if (td.wasHold() && aquaHoldSwitches()) switchScene();
#else
  if (td.wasHold()) aq.pose.toggleFlip();
#endif
}

// Serial commands for testing the reef (see the top of this file).
void handleSerial(float t) {
  static char line[32];
  static int n = 0;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch != '\n' && ch != '\r') { if (n < (int)sizeof(line) - 1) line[n++] = ch; continue; }
    line[n] = 0;
    if (!strcmp(line, "reef")) aq.reef.print();
    else if (!strncmp(line, "near ", 5)) aq.prox.force(!strcmp(line + 5, "auto") ? -1 : atoi(line + 5));
    else if (!strncmp(line, "knock ", 6)) { char *e; float x = strtof(line + 6, &e); aq.fish.knock(x, strtof(e, nullptr), millis()); }
    else if (!strcmp(line, "scene")) switchScene();
    else if (!strcmp(line, "breed")) { aq.reef.breed(); aq.reef.print(); }
    else if (!strcmp(line, "family clear")) { aq.reef.clearFamilies(); aq.reef.print(); }
    else if (!strcmp(line, "whale")) aq.far.forceWhale();
    else if (!strncmp(line, "moon ", 5)) aq.night.forceMoon(!strcmp(line + 5, "auto") ? -1 : atoi(line + 5));
    else if (!strncmp(line, "hour ", 5)) aq.night.forceHour(!strcmp(line + 5, "auto") ? -1 : atof(line + 5));
    else if (!strcmp(line, "turn")) aq.snow.print();
    else if (!strcmp(line, "tapdbg")) aq.tap.debug();
    else if (!strncmp(line, "taplog ", 7)) aq.tap.setLog(atoi(line + 7) != 0);
    else if (!strcmp(line, "ps")) Serial.printf("[prox] raw=%d base=%d near=%d tapSamples=%lu flipped=%d\n", aq.prox.raw(), aq.prox.baseline(), aq.prox.near(), (unsigned long)aq.tap.samples(), aq.pose.flipped());
    else if (!strncmp(line, "age ", 4)) { aq.reef.setAgeDays(atof(line + 4)); aq.reef.print(); }
    else if (!strncmp(line, "time ", 5)) { char *e; uint32_t ep = strtoul(line + 5, &e, 10); aq.reef.setTime(ep, atoi(e)); }
    else if (!strncmp(line, "trace ", 6)) trace::on = atoi(line + 6) != 0;
    else if (!strncmp(line, "speed ", 6)) aq.reef.setSpeed(atof(line + 6));
    else if (!strcmp(line, "reset")) { aq.reef.reset(); ESP.restart(); }
    else if (!strncmp(line, "feed ", 5))
      for (int i = atoi(line + 5); i > 0; i--) aq.food.spawn(W / 2 + frand(-40, 40), frand(-6, 4), frand(-0.3f, 0.3f), frand(0.5f, 1.5f), t);
    n = 0;
  }
}

void simulate(const Tick &tk) {
  bool near = aq.prox.update(tk.now);
  uint32_t epoch; int tz;
  if (aq.ble.takeTime(epoch, tz)) aq.reef.setTime(epoch, tz);
  aq.reef.update(tk.now);
  aq.ble.update(tk, aq.food);  // food poured in the snow scene waits above the tank
  aq.night.update(tk, aq.reef);
  if (aq.night.moonlit()) aq.reef.see(M_MOON);
  // Once a second: the archive the phone reads (fish, families, moments).
  static uint32_t archiveAt = 0;
  if (tk.now - archiveAt >= 1000 || !archiveAt) {
    archiveAt = tk.now | 1;
    uint8_t buf[Reef::SNAPSHOT_MAX];
    aq.ble.setArchive(buf, aq.reef.snapshot(buf, sizeof(buf), aq.fish.inViewMask()));
  }
  if (aq.scene == SCENE_SNOW) { aq.snow.update(tk, near, aq.night.level()); aq.stats.frame(false); return; }
  aq.fish.setViewer(near, tk.now);
  aq.fish.setNight(aq.night.level(), tk.now);
  aq.food.update(tk, aq.pose.tiltDeg(), aq.ripples);

  // The roster still sees last frame's crowd; fish then steer around a fresh one.
  aq.fish.updateRoster(tk.now, aq.food.anySinking(), aq.visitors.present(), aq.crowd);
  rebuildCrowd();
  aq.fish.update(tk, aq.food, aq.crowd, aq.pose.shakeAt());
  rebuildCrowd();
  aq.stats.frame(aq.crowd.anyOverlap());

  aq.visitors.update(tk, aq.food, aq.fish.slotsUsed(), aq.fish.targetSlots());
  if (aq.far.update(tk)) aq.reef.see(M_WHALE);
  aq.ripples.update(tk.k);
  aq.scenery.update(tk.k, tk.t);
}

void render(float t) {
  if (aq.scene == SCENE_SNOW) {
    aq.snow.draw(canvas, t);
    canvas.pushSprite(0, 0);
    return;
  }
  canvas.fillScreen(TFT_BLACK);
  aq.far.draw(canvas, t);
  aq.scenery.draw(canvas, t, aq.reef);
  aq.ripples.draw(canvas);
  aq.visitors.draw(canvas, t);
  aq.food.draw(canvas);
  aq.fish.draw(canvas, t);
  if (aq.night.level() > 0.01f) {
    aq.night.darken(canvas);
    aq.night.drawGlow(canvas, t);
    aq.visitors.drawJelly(canvas, t);  // the jellyfish and the food stay bright in the dark
    aq.food.draw(canvas);
  }
  // A rare moment seen for the first time: a little golden star twinkles in the corner.
  uint32_t since = millis() - aq.reef.newMomentMs();
  if (aq.reef.newMomentMs() && since < 6000) {
    float tw = 0.5f + 0.5f * sinf(since * 0.008f);
    uint16_t c = dim565(pal::Yellow.c, 0.5f + 0.5f * tw);
    int r = 3 + (int)(2 * tw);
    canvas.drawLine(12 - r, 10, 12 + r, 10, c); canvas.drawLine(12, 10 - r, 12, 10 + r, c);
    canvas.drawPixel(10, 8, c); canvas.drawPixel(14, 8, c); canvas.drawPixel(10, 12, c); canvas.drawPixel(14, 12, c);
  }
  if (aq.ble.connected()) {
    // small dot in the corner: the phone food jar is connected
    canvas.drawCircle(W - 10, 9, 4, pal::Cyan.g);
    canvas.fillCircle(W - 10, 9, 2, pal::Cyan.c);
  }
  canvas.pushSprite(0, 0);
}

void logTrace(uint32_t now) {
  static uint32_t last = 0;
  if (!trace::on || now - last < 1000) return;
  last = now;
  Serial.printf("T %lu R %lu %.3f %d %d %d %d %d %.2f\n", (unsigned long)now, (unsigned long)aq.reef.now(),
                aq.reef.ageDays(), aq.fish.residentsInView(), aq.fish.targetSlots(), aq.fish.slotsUsed(),
                aq.visitors.present(), aq.food.count(), aq.night.level());
  aq.fish.trace(now);
  aq.visitors.trace(now);
  aq.far.trace(now);
}

void logStats(uint32_t now) {
  if (!aq.stats.due(now)) return;
  StatsSnapshot s;
  s.accX = aq.pose.accX(); s.accY = aq.pose.accY(); s.accZ = aq.pose.accZ();
  s.tiltDeg = aq.pose.tiltDeg();
  s.food = aq.food.count();
  s.fullFish = aq.fish.fullCount(); s.aliveFish = aq.fish.alive();
  s.jellyState = aq.visitors.state(Visitors::JELLY);
  s.horseState = aq.visitors.state(Visitors::HORSE);
  s.crabState = aq.visitors.state(Visitors::CRAB);
  s.far = aq.far.present();
  s.psRaw = aq.prox.raw(); s.psBase = aq.prox.baseline(); s.near = aq.prox.near();
  s.phone = aq.ble.connected(); s.bleMsgs = aq.ble.messages();
  s.bleConnects = aq.ble.connects(); s.bleDisconnects = aq.ble.disconnects();
  s.resInView = aq.fish.residentsInView(); s.residents = aq.reef.residents();
  s.ageDays = aq.reef.ageDays(); s.clockReal = aq.reef.clockReal();
  aq.stats.print(now, s);
}

}  // namespace

// The reef's age in days (0 on the day it is born), for a board's overlay (the Linux shim's
// "DAY n" under the clock).
float tankAgeDays() { return aq.reef.ageDays(); }

void setup() {
  aq.stats.begin();
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Display.setBrightness(200);
  M5.Touch.setHoldThresh(1200);
  aq.pose.begin();
  aq.prox.begin();
  aq.tap.begin();

  canvas.setColorDepth(16);
  canvas.setPsram(false);  // internal RAM: PSRAM drops the frame rate from ~29 to ~20 fps
  bool ok = canvas.createSprite(W, H) != nullptr;
  Serial.printf("[aquarium] boot rot=%d flipped=%d sprite=%d imu=%d\n", aq.pose.baseRotation(), aq.pose.flipped(), ok,
                (int)M5.Imu.getType());

  aq.reef.begin();
  uint32_t now = millis();
  aq.visitors.init(now, aq.reef);
  aq.far.init(now);
  aq.fish.init(now, aq.crowd, aq.visitors.present(), aq.reef);
  aq.scenery.init();
  aq.night.init();
  aq.snow.init();
  aq.scenePrefs.begin("scene", false);
  aq.scene = aq.scenePrefs.getUChar("id", SCENE_AQUARIUM) % SCENE_N;
#if AQUA_TOUCH
  if (!aquaHoldSwitches()) aq.scene = SCENE_AQUARIUM;  // the tank only: another program switches
#endif
  aq.ble.begin();
  Serial.printf("[aquarium] ble ready, free heap=%u\n", ESP.getFreeHeap());
  aq.lastMs = millis();
}

void loop() {
  M5.update();
  uint32_t now = millis();
  float k = clampf((now - aq.lastMs) / 33.3f, 0.3f, 2.5f);
  aq.lastMs = now;
  aq.t += k * 0.033f;
  const Tick tk = {k, aq.t, now};

  handleSerial(aq.t);
  handleInput(tk);
  simulate(tk);
  render(aq.t);
  logStats(now);
  logTrace(now);
}
