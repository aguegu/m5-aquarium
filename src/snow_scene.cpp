#include "snow_scene.h"
#include "neon.h"

namespace {
// Camera: 18 degrees down from the front, 5.2 m away, looking at (0, 0.05, 0.45). World -> camera
// rows; the camera looks down its -z. Zoomed so the diorama fills the screen for the whole turn
// (lantern top to the near corner of the base: 4..236 px), shifted up by OFFSET_Y to centre it.
constexpr float CAM[3][4] = {{1, 0, 0, 0},
                             {0, 0.303695f, 0.952769f, -0.443931f},
                             {0, -0.952769f, 0.303695f, -5.192824f}};
constexpr float ZOOM = 1.2f;
constexpr float FOCAL_PX = 444.44f * ZOOM * SX;  // lens 50 mm on a 36 mm sensor at 320 px, zoomed
constexpr float OFFSET_Y = -18 * SX;

constexpr float BASE_HALF = 1.0f, CORNER = 0.22f, BASE_H = 0.16f;  // m, base top at z = 0
constexpr float SNOW_TOP = 0.02f;
constexpr float LAMP_X = -0.62f, LAMP_Y = 0.05f, LANTERN_Z = 1.12f;
constexpr float BENCH_X = 0.28f, BENCH_Y = 0.22f, BENCH_ROT = -0.14f, BENCH_S = 1.15f;

// Line colours, and whether they get the dim glow line beside them.
// C_WOOD / C_FRAME: the bench, kept warm so it stands apart from the blue lamp post.
enum : uint8_t { C_SNOW, C_BASE, C_DRIFT, C_STONE, C_IRON, C_WOOD, C_FRAME, C_LANTERN, C_POLE, C_N };
const Neon COL[C_N] = {neon(235, 245, 255), pal::Blue, neon(150, 170, 215), neon(30, 36, 52),
                       pal::Sky, neon(255, 150, 40), neon(225, 95, 30), pal::Yellow, pal::Sky};
const bool GLOW[C_N] = {true, false, false, false, true, true, true, true, true};
// How much a line dims from the near to the far side of the diorama; the bench stays brighter.
const float FADE[C_N] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.5f, 0.25f};

inline uint16_t swap16(uint16_t v) { return (uint16_t)((v << 8) | (v >> 8)); }

struct RGB { float r, g, b; };
uint16_t mix(RGB a, RGB b, float t) {
  t = clampf(t, 0, 1);
  return rgb565((uint8_t)(a.r + (b.r - a.r) * t), (uint8_t)(a.g + (b.g - a.g) * t), (uint8_t)(a.b + (b.b - a.b) * t));
}
constexpr RGB SNOW_THIN = {34, 40, 56}, SNOW_DEEP = {78, 90, 120}, MOUND = {120, 134, 168}, CAP = {200, 212, 235};
// Snow mounds on the ground (turntable frame): x, y, radius x, radius y.
constexpr float MOUNDS[][4] = {{0.72f, -0.62f, 0.16f, 0.1f}, {-0.2f, -0.72f, 0.2f, 0.09f}, {0.75f, 0.7f, 0.14f, 0.1f},
                               {-0.8f, 0.6f, 0.12f, 0.16f}, {0.1f, -0.25f, 0.12f, 0.07f}};

// Inside the base's rounded square, in turntable coordinates.
bool onBase(float x, float y) {
  float h = BASE_HALF - 0.03f, r = CORNER;
  float qx = fabsf(x) - (h - r), qy = fabsf(y) - (h - r);
  return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r <= 0;
}

// Outline of a rounded square (half size h, corner radius r) at height z: 4 * (n + 1) points.
int roundedSquare(float h, float r, float z, int n, float cx, float cy, float (*out)[3]) {
  int k = 0;
  const float cs[4][3] = {{h - r, h - r, 0}, {-(h - r), h - r, 90}, {-(h - r), -(h - r), 180}, {h - r, -(h - r), 270}};
  for (auto &c : cs)
    for (int i = 0; i <= n; i++) {
      float a = (c[2] + 90.0f * i / n) * DEG_TO_RAD;
      out[k][0] = cx + c[0] + r * cosf(a); out[k][1] = cy + c[1] + r * sinf(a); out[k][2] = z;
      k++;
    }
  return k;
}
}  // namespace

int SnowScene::point(float x, float y, float z) {
  if (ptN_ >= PT_MAX) return ptN_ - 1;
  pts_[ptN_] = {x, y, z};
  return ptN_++;
}

void SnowScene::line(const P3 *p, int n, uint8_t col, bool closed) {
  int first = -1, prev = -1;
  for (int i = 0; i < n; i++) {
    int k = point(p[i].x, p[i].y, p[i].z);
    if (prev >= 0 && segN_ < SEG_MAX) segs_[segN_++] = {(uint16_t)prev, (uint16_t)k, col};
    if (first < 0) first = k;
    prev = k;
  }
  if (closed && n > 2 && segN_ < SEG_MAX) segs_[segN_++] = {(uint16_t)prev, (uint16_t)first, col};
}

void SnowScene::panel(const P3 *c, uint8_t col) {
  if (quadN_ < PANEL_MAX) {
    Quad &q = quads_[quadN_++];
    for (int i = 0; i < 4; i++) q.p[i] = (uint16_t)point(c[i].x, c[i].y, c[i].z);
    q.col = col;
  }
  line(c, 4, col, true);
}

void SnowScene::build() {
  ptN_ = segN_ = quadN_ = 0;
  P3 p[40];
  float q[40][3];
  auto fromQ = [&](int n) { for (int i = 0; i < n; i++) p[i] = {q[i][0], q[i][1], q[i][2]}; };

  // Base: a solid slab (outline rings for drawBase) with a snowy rim along the top.
  roundedSquare(BASE_HALF, CORNER, 0, 6, 0, 0, q);
  for (int i = 0; i < RING_N; i++) top_[i] = (uint16_t)point(q[i][0], q[i][1], 0);
  roundedSquare(BASE_HALF, CORNER, -BASE_H, 6, 0, 0, q);
  for (int i = 0; i < RING_N; i++) bot_[i] = (uint16_t)point(q[i][0], q[i][1], -BASE_H);
  centre_ = (uint16_t)point(0, 0, 0);
  int n = roundedSquare(BASE_HALF - 0.02f, CORNER, 0, 6, 0, 0, q); fromQ(n); line(p, n, C_SNOW, true);

  // Wind-blown ridges in the snow, broken off under the bench.
  float bc = cosf(BENCH_ROT), bs = sinf(BENCH_ROT);
  auto underBench = [&](float x, float y) {
    float dx = (x - BENCH_X) * bc + (y - BENCH_Y) * bs, dy = -(x - BENCH_X) * bs + (y - BENCH_Y) * bc;
    return fabsf(dx) < 0.68f * BENCH_S && dy > -0.3f * BENCH_S && dy < 0.35f * BENCH_S;
  };
  for (int j = 0; j < 4; j++) {
    float y0 = -0.7f + j * 0.45f;
    int m = 0;
    for (int i = 0; i <= 13; i++) {
      float x = -0.72f + i * 0.12f, y = y0 + 0.05f * sinf(x * 4.5f + j * 1.7f);
      if (i < 13 && !underBench(x, y)) { p[m++] = {x, y, 0.01f}; continue; }
      if (m > 1) line(p, m, C_DRIFT);
      m = 0;
    }
  }

  // Cobblestones showing through where the snow melted: a path from the front to the lamp.
  uint32_t seed = 12345;
  auto rnd = [&](float a, float b) { seed = seed * 1664525u + 1013904223u; return a + (b - a) * (seed >> 8) / 16777216.0f; };
  for (int i = 0; i < 16; i++) {
    float t = rnd(0, 1), x = -0.05f + (LAMP_X + 0.2f + 0.05f) * t + rnd(-0.18f, 0.18f), y = -0.9f + 0.8f * t;
    float s = rnd(0.035f, 0.05f), a = rnd(-0.3f, 0.3f), c = cosf(a), sn = sinf(a);
    const float sq[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int k = 0; k < 4; k++) p[k] = {x + s * (sq[k][0] * c - sq[k][1] * sn), y + s * (sq[k][0] * sn + sq[k][1] * c), 0.005f};
    line(p, 4, C_STONE, true);
  }

  // Street lamp: octagonal plinth, pole, collar, lantern box, cap with snow on it.
  auto octagon = [&](float r, float z, uint8_t col) {
    for (int k = 0; k < 8; k++) {
      float a = (22.5f + 45 * k) * DEG_TO_RAD;
      p[k] = {LAMP_X + r * cosf(a), LAMP_Y + r * sinf(a), z};
    }
    line(p, 8, col, true);
  };
  octagon(0.11f, 0, C_IRON);
  octagon(0.09f, 0.14f, C_IRON);
  octagon(0.06f, 0.47f, C_IRON);
  p[0] = {LAMP_X, LAMP_Y, 0.14f}; p[1] = {LAMP_X, LAMP_Y, LANTERN_Z - 0.09f}; line(p, 2, C_POLE);
  {
    float zb = LANTERN_Z - 0.085f, zt = LANTERN_Z + 0.085f, rb = 0.075f * 1.414f, rt = 0.105f * 1.414f;
    P3 bot[4], top[4];
    for (int k = 0; k < 4; k++) {
      float a = (45 + 90 * k) * DEG_TO_RAD;
      bot[k] = {LAMP_X + rb * cosf(a), LAMP_Y + rb * sinf(a), zb};
      top[k] = {LAMP_X + rt * cosf(a), LAMP_Y + rt * sinf(a), zt};
    }
    line(bot, 4, C_LANTERN, true);
    line(top, 4, C_LANTERN, true);
    for (int k = 0; k < 4; k++) { p[0] = bot[k]; p[1] = top[k]; line(p, 2, C_LANTERN); }
    for (int k = 0; k < 4; k++) {  // cap: a low pyramid
      float a = (45 + 90 * k) * DEG_TO_RAD;
      p[0] = {LAMP_X + 0.15f * 1.414f * cosf(a), LAMP_Y + 0.15f * 1.414f * sinf(a), zt + 0.01f};
      p[1] = {LAMP_X, LAMP_Y, zt + 0.1f};
      line(p, 2, C_IRON);
    }
    octagon(0.12f, zt + 0.04f, C_SNOW);
  }

  // Bench: seat and back as panels with slats, warm legs and armrests, snow on the seat.
  auto B = [&](float dx, float dy, float z) {
    dx *= BENCH_S; dy *= BENCH_S; z *= BENCH_S;
    return P3{BENCH_X + dx * bc - dy * bs, BENCH_Y + dx * bs + dy * bc, z};
  };
  const float L = 0.54f;
  P3 q4[4] = {B(-L, -0.17f, 0.30f), B(L, -0.17f, 0.30f), B(L, 0.11f, 0.30f), B(-L, 0.11f, 0.30f)};
  panel(q4, C_WOOD);
  for (int i = 1; i < 4; i++) {
    float y = -0.17f + 0.07f * i;
    p[0] = B(-L, y, 0.30f); p[1] = B(L, y, 0.30f); line(p, 2, C_WOOD);
  }
  P3 b4[4] = {B(-L, 0.15f, 0.40f), B(L, 0.15f, 0.40f), B(L, 0.22f, 0.66f), B(-L, 0.22f, 0.66f)};
  panel(b4, C_WOOD);
  for (int i = 1; i < 3; i++) {
    float t = i / 3.0f;
    p[0] = B(-L, 0.15f + 0.07f * t, 0.40f + 0.26f * t); p[1] = B(L, 0.15f + 0.07f * t, 0.40f + 0.26f * t);
    line(p, 2, C_WOOD);
  }
  for (float sx : {-0.46f, 0.46f}) {
    p[0] = B(sx, -0.15f, 0); p[1] = B(sx, -0.15f, 0.30f); line(p, 2, C_FRAME);       // front leg
    p[0] = B(sx, 0.11f, 0); p[1] = B(sx, 0.15f, 0.30f); p[2] = B(sx, 0.22f, 0.66f); line(p, 3, C_FRAME);  // back leg
    p[0] = B(sx, -0.21f, 0.46f); p[1] = B(sx, 0.16f, 0.46f); line(p, 2, C_FRAME);    // armrest
    p[0] = B(sx, -0.17f, 0.30f); p[1] = B(sx, -0.17f, 0.46f); line(p, 2, C_FRAME);   // armrest post
  }
  p[0] = B(-0.48f, -0.12f, 0.32f); p[1] = B(0.46f, -0.12f, 0.32f); line(p, 2, C_SNOW);
  p[0] = B(-0.44f, 0.22f, 0.68f); p[1] = B(0.42f, 0.22f, 0.68f); line(p, 2, C_SNOW);

  // Fallen leaves: single bright pixels on the snow.
  for (auto &l : leaves_) {
    float x, y;
    do { x = rnd(-0.85f, 0.85f); y = rnd(-0.85f, 0.85f); } while (hypotf(x - LAMP_X, y - LAMP_Y) < 0.15f);
    l = {x, y, SNOW_TOP};
  }
}

void SnowScene::init() {
  build();
  float gx = CAM[0][0], gy = CAM[0][1], gl = hypotf(gx, gy) + 1e-6f;
  rx_ = gx / gl; ry_ = gy / gl;
  for (int j = 0; j < 3; j++)  // eye = -R^T t
    eye_[j] = -(CAM[0][j] * CAM[0][3] + CAM[1][j] * CAM[1][3] + CAM[2][j] * CAM[2][3]);
  for (auto &f : flakes_) spawn(f, true);
}

// New flakes start above the diorama, mostly over the base: a column of snow, as in the
// reference pieces, not a storm across the whole picture.
void SnowScene::spawn(Flake &f, bool anywhere) {
  float a = frand(0, 6.2832f), r = 1.3f * sqrtf(frand(0, 1));
  f.x = r * cosf(a); f.y = r * sinf(a);
  f.z = anywhere ? frand(0.05f, 2.1f) : frand(1.8f, 2.2f);
  f.size = frand(0, 1);
  f.ph = frand(0, 6.2832f);
  f.on = true;
}

bool SnowScene::project(float x, float y, float z, float &sx, float &sy, float &d) const {
  float cx = CAM[0][0] * x + CAM[0][1] * y + CAM[0][2] * z + CAM[0][3];
  float cy = CAM[1][0] * x + CAM[1][1] * y + CAM[1][2] * z + CAM[1][3];
  float cz = CAM[2][0] * x + CAM[2][1] * y + CAM[2][2] * z + CAM[2][3];
  if (cz > -0.1f) return false;
  d = -cz;
  sx = W / 2 + FOCAL_PX * cx / d;
  sy = H / 2 + OFFSET_Y - FOCAL_PX * cy / d;
  return true;
}

void SnowScene::update(const Tick &tk, bool near, float night) {
  const float k = tk.k;
  // The turntable turns smoothly, a little every frame.
  float turns = tk.t / TURN_S;
  angle_ = 6.2832f * (turns - floorf(turns));
  float ca = cosf(angle_), sa = sinf(angle_);
  for (int i = 0; i < ptN_; i++) {
    const P3 &q = pts_[i];
    float sx, sy, d;
    if (!project(q.x * ca - q.y * sa, q.x * sa + q.y * ca, q.z, sx, sy, d)) { pd_[i] = -1; continue; }
    px_[i] = (int16_t)lroundf(sx); py_[i] = (int16_t)lroundf(sy); pd_[i] = d;
  }

  gust_ *= powf(0.97f, k);
  glow_ += ((near ? 1.35f : 1.0f) * (0.85f + 0.3f * night) - glow_) * clampf(0.05f * k, 0, 1);
  flicker_ = 0.92f + 0.05f * sinf(tk.t * 7.3f) + 0.03f * sinf(tk.t * 17.1f);
  float breeze = 0.0012f * sinf(tk.t * 0.13f) + 0.0006f * sinf(tk.t * 0.41f + 1);
  float wind = breeze + 0.012f * gust_;  // along the camera's screen-right, m per frame

  for (auto &f : flakes_) {
    if (!f.on) { spawn(f, false); continue; }
    f.z -= (0.006f + 0.008f * f.size) * k;  // big (near-looking) flakes fall a little faster
    float sway = sinf(tk.t * 1.3f + f.ph) * 0.0018f;
    f.x += rx_ * (wind + sway) * k;
    f.y += ry_ * (wind + sway) * k;
    if (f.z > SNOW_TOP) continue;
    float lx = f.x * ca + f.y * sa, ly = -f.x * sa + f.y * ca;  // into turntable coordinates
    if (onBase(lx, ly)) {
      settled_[settledNext_] = {lx, ly, frand(0.6f, 1.0f)};
      cover_ = fminf(1, cover_ + 0.00035f);  // about two minutes of snowfall to cover the ground
      settledNext_ = (settledNext_ + 1) % SETTLED_N;
    }
    f.on = false;  // missed the base: gone below the edge of the diorama
  }
  for (auto &s : settled_) if (s.life > 0) s.life -= 0.003f * k;  // ~10 s to melt in
}

void SnowScene::tapFar() {
  // Snow shaken off the lantern cap: a puff of flakes from just under it.
  float ca = cosf(angle_), sa = sinf(angle_);
  float lx = LAMP_X * ca - LAMP_Y * sa, ly = LAMP_X * sa + LAMP_Y * ca;
  int n = 0;
  for (auto &f : flakes_) {
    if (n >= 28) break;
    if (f.on && f.z < 1.6f) continue;  // keep the ones already falling in view
    f.x = lx + frand(-0.1f, 0.1f); f.y = ly + frand(-0.1f, 0.1f); f.z = LANTERN_Z + frand(0, 0.12f);
    f.size = frand(0.4f, 1); f.ph = frand(0, 6.2832f); f.on = true;
    n++;
  }
}

void SnowScene::tapSide(int dir) { gust_ = -dir * 1.0f; }

void SnowScene::print() const {
  Serial.printf("[snow] points=%d segments=%d angle=%.0f\n", ptN_, segN_, angle_ * RAD_TO_DEG);
}

// Solid base: the snowy top filled in a dim cool white, then each side that faces the camera
// filled dark blue, brighter the more squarely it faces you, with its bottom edge and the
// outline where the sides turn away. Back sides are not drawn, so nothing shows through.
void SnowScene::drawBase(M5Canvas &cv, float ca, float sa) const {
  for (int i = 0; i < RING_N; i++) if (pd_[top_[i]] < 0 || pd_[bot_[i]] < 0) return;
  const uint16_t topFill = mix(SNOW_THIN, SNOW_DEEP, cover_);  // the snow surface, deeper as it settles
  for (int i = 0; i < RING_N; i++) {
    int j = (i + 1) % RING_N;
    cv.fillTriangle(px_[centre_], py_[centre_], px_[top_[i]], py_[top_[i]], px_[top_[j]], py_[top_[j]], topFill);
  }
  bool vis[RING_N];
  for (int i = 0; i < RING_N; i++) {
    int j = (i + 1) % RING_N;
    const P3 &a = pts_[top_[i]], &b = pts_[top_[j]];
    float nx = b.y - a.y, ny = -(b.x - a.x), nl = hypotf(nx, ny) + 1e-6f;  // outward (ring runs CCW)
    nx /= nl; ny /= nl;
    float wnx = nx * ca - ny * sa, wny = nx * sa + ny * ca;
    float mx = (a.x + b.x) * 0.5f, my = (a.y + b.y) * 0.5f;
    float wmx = mx * ca - my * sa, wmy = mx * sa + my * ca;
    float vx = eye_[0] - wmx, vy = eye_[1] - wmy, vz = eye_[2] + BASE_H * 0.5f;
    float facing = (wnx * vx + wny * vy) / (sqrtf(vx * vx + vy * vy + vz * vz) + 1e-6f);
    vis[i] = facing > 0;
    if (!vis[i]) continue;
    uint16_t side = rgb565((uint8_t)(14 + 22 * facing), (uint8_t)(26 + 40 * facing), (uint8_t)(60 + 80 * facing));
    cv.fillTriangle(px_[top_[i]], py_[top_[i]], px_[top_[j]], py_[top_[j]], px_[bot_[j]], py_[bot_[j]], side);
    cv.fillTriangle(px_[top_[i]], py_[top_[i]], px_[bot_[j]], py_[bot_[j]], px_[bot_[i]], py_[bot_[i]], side);
  }
  for (int i = 0; i < RING_N; i++) {
    int j = (i + 1) % RING_N;
    if (vis[i]) {
      cv.drawLine(px_[bot_[i]], py_[bot_[i]] + 1, px_[bot_[j]], py_[bot_[j]] + 1, pal::Blue.g);
      cv.drawLine(px_[bot_[i]], py_[bot_[i]], px_[bot_[j]], py_[bot_[j]], pal::Blue.c);
    }
    if (vis[i] != vis[j])  // the sides turn away at point j: outline the corner
      cv.drawLine(px_[top_[j]], py_[top_[j]], px_[bot_[j]], py_[bot_[j]], pal::Blue.c);
  }
}

void SnowScene::drawSolids(M5Canvas &cv, float ca, float sa, float inten, bool ground) const {
  // Turntable point -> screen.
  auto T = [&](float x, float y, float z, int16_t &sx, int16_t &sy) {
    float fx, fy, d;
    if (!project(x * ca - y * sa, x * sa + y * ca, z, fx, fy, d)) return false;
    sx = (int16_t)lroundf(fx); sy = (int16_t)lroundf(fy);
    return true;
  };
  // Filled flat ellipse (n points round cx, cy at height z).
  auto disc = [&](float cx, float cy, float rx, float ry, float z, uint16_t col) {
    int16_t x0, y0, xa, ya, xb, yb;
    if (!T(cx, cy, z, x0, y0)) return;
    const int n = 14;
    T(cx + rx, cy, z, xa, ya);
    for (int k = 1; k <= n; k++) {
      float a = 6.2832f * k / n;
      T(cx + rx * cosf(a), cy + ry * sinf(a), z, xb, yb);
      cv.fillTriangle(x0, y0, xa, ya, xb, yb, col);
      xa = xb; ya = yb;
    }
  };

  float k = clampf(inten, 0, 1.3f);
  if (ground) {
  // Snow mounds, a little whiter than the ground, bigger as the snow settles.
  float g = 0.6f + 0.4f * cover_;
  uint16_t mound = mix(SNOW_DEEP, MOUND, cover_);
  for (auto &m : MOUNDS) disc(m[0], m[1], m[2] * g, m[3] * g, 0.004f, mound);

  // The lamp's pool of light on the snow (kept inside the base), warm white in the middle, and a
  // drift round its foot.
  disc(LAMP_X, LAMP_Y, 0.34f, 0.34f, 0.006f, mix(SNOW_DEEP, {125, 108, 86}, 0.6f * k));
  disc(LAMP_X, LAMP_Y, 0.25f, 0.25f, 0.008f, mix(SNOW_DEEP, {170, 142, 98}, 0.7f * k));
  disc(LAMP_X, LAMP_Y, 0.18f, 0.18f, 0.01f, mix(SNOW_DEEP, {215, 190, 140}, 0.8f * k));
  disc(LAMP_X, LAMP_Y, 0.15f, 0.15f, 0.03f, mix(MOUND, {240, 228, 200}, 0.6f * k));  // drift at the foot

  // Iron plinth: a solid octagonal block standing in the drift, with snow on top.
  const float r0 = 0.11f, r1 = 0.09f, z1 = 0.14f;
  int16_t bx[9], by[9], tx[9], ty[9], cx, cy;
  for (int i = 0; i <= 8; i++) {
    float a = (22.5f + 45 * i) * DEG_TO_RAD;
    T(LAMP_X + r0 * cosf(a), LAMP_Y + r0 * sinf(a), 0.02f, bx[i], by[i]);
    T(LAMP_X + r1 * cosf(a), LAMP_Y + r1 * sinf(a), z1, tx[i], ty[i]);
  }
  for (int i = 0; i < 8; i++) {  // all eight sides, the front ones end up on top
    cv.fillTriangle(bx[i], by[i], bx[i + 1], by[i + 1], tx[i + 1], ty[i + 1], rgb565(28, 44, 72));
    cv.fillTriangle(bx[i], by[i], tx[i + 1], ty[i + 1], tx[i], ty[i], rgb565(28, 44, 72));
  }
  T(LAMP_X, LAMP_Y, z1, cx, cy);
  for (int i = 0; i < 8; i++) cv.fillTriangle(cx, cy, tx[i], ty[i], tx[i + 1], ty[i + 1], mix(CAP, {255, 236, 200}, 0.4f * k));
    return;
  }

  // Snow cap on the lantern roof.
  float zt = LANTERN_Z + 0.085f;
  int16_t apx, apy, ex[5], ey[5];
  T(LAMP_X, LAMP_Y, zt + 0.1f, apx, apy);
  for (int i = 0; i <= 4; i++) {
    float a = (45 + 90 * i) * DEG_TO_RAD;
    T(LAMP_X + 0.2f * cosf(a), LAMP_Y + 0.2f * sinf(a), zt + 0.02f, ex[i], ey[i]);
  }
  for (int i = 0; i < 4; i++) cv.fillTriangle(apx, apy, ex[i], ey[i], ex[i + 1], ey[i + 1], rgb565(185, 198, 225));

  // Snow lying on the bench seat and along the top of the backrest.
  float bc = cosf(BENCH_ROT), bs = sinf(BENCH_ROT);
  auto B = [&](float dx, float dy, float z, int16_t &sx, int16_t &sy) {
    dx *= BENCH_S; dy *= BENCH_S; z *= BENCH_S;
    return T(BENCH_X + dx * bc - dy * bs, BENCH_Y + dx * bs + dy * bc, z, sx, sy);
  };
  const float strips[2][5] = {{-0.48f, 0.46f, -0.16f, -0.02f, 0.31f}, {-0.46f, 0.44f, 0.20f, 0.24f, 0.67f}};
  for (auto &st : strips) {
    int16_t q[4][2];
    B(st[0], st[2], st[4], q[0][0], q[0][1]); B(st[1], st[2], st[4], q[1][0], q[1][1]);
    B(st[1], st[3], st[4], q[2][0], q[2][1]); B(st[0], st[3], st[4], q[3][0], q[3][1]);
    uint16_t col = rgb565(170, 182, 210);
    cv.fillTriangle(q[0][0], q[0][1], q[1][0], q[1][1], q[2][0], q[2][1], col);
    cv.fillTriangle(q[0][0], q[0][1], q[2][0], q[2][1], q[3][0], q[3][1], col);
  }
}

void SnowScene::draw(M5Canvas &cv, float) const {
  cv.fillScreen(TFT_BLACK);
  uint16_t *buf = (uint16_t *)cv.getBuffer();
  float ca = cosf(angle_), sa = sinf(angle_);
  float inten = glow_ * flicker_;
  drawBase(cv, ca, sa);
  drawSolids(cv, ca, sa, inten, true);

  // Warm halo round the lantern, added on top of the base so the snow under it glows warm.
  float lwx = LAMP_X * ca - LAMP_Y * sa, lwy = LAMP_X * sa + LAMP_Y * ca;
  float hx, hy, hd;
  if (project(lwx, lwy, LANTERN_Z, hx, hy, hd)) {
    float R = 40 * ZOOM * 5.2f / hd;
    int r = (int)R, cx = (int)hx, cy = (int)hy;
    for (int y = max(0, cy - r); y < min(H, cy + r); y++) {
      for (int x = max(0, cx - r); x < min(W, cx + r); x++) {
        float d2 = (float)((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (R * R);
        if (d2 >= 1) continue;
        float a = (1 - d2) * (1 - d2) * 0.3f * inten;
        uint16_t v = swap16(buf[y * W + x]);
        int rr = (v >> 11) + (int)(31 * a), gg = ((v >> 5) & 63) + (int)(42 * a), bb = (v & 31) + (int)(8 * a);
        buf[y * W + x] = swap16((uint16_t)((min(rr, 31) << 11) | (min(gg, 63) << 5) | min(bb, 31)));
      }
    }
  }

  // Bench panels: a dim warm fill, like coloured glass, so the seat and back read as surfaces.
  for (int i = 0; i < quadN_; i++) {
    const Quad &q = quads_[i];
    if (pd_[q.p[0]] < 0 || pd_[q.p[1]] < 0 || pd_[q.p[2]] < 0 || pd_[q.p[3]] < 0) continue;
    uint16_t f = dim565(COL[q.col].c, 0.22f);
    cv.fillTriangle(px_[q.p[0]], py_[q.p[0]], px_[q.p[1]], py_[q.p[1]], px_[q.p[2]], py_[q.p[2]], f);
    cv.fillTriangle(px_[q.p[0]], py_[q.p[0]], px_[q.p[2]], py_[q.p[2]], px_[q.p[3]], py_[q.p[3]], f);
  }
  drawSolids(cv, ca, sa, inten, false);

  // The diorama: lines further from the camera are dimmer (distance ~4.1 near .. ~6.2 far).
  for (int i = 0; i < segN_; i++) {
    const Seg &s = segs_[i];
    if (pd_[s.a] < 0 || pd_[s.b] < 0) continue;
    float d = (pd_[s.a] + pd_[s.b]) * 0.5f;
    float k = 1 - FADE[s.col] * clampf((d - 4.1f) / 2.1f, 0, 1);
    if (s.col == C_LANTERN) k *= clampf(inten, 0, 1);
    const Neon &c = COL[s.col];
    if (GLOW[s.col]) cv.drawLine(px_[s.a] + 1, py_[s.a], px_[s.b] + 1, py_[s.b], dim565(c.g, k));
    cv.drawLine(px_[s.a], py_[s.a], px_[s.b], py_[s.b], dim565(c.c, k));
    if (s.col == C_POLE) cv.drawLine(px_[s.a] - 1, py_[s.a], px_[s.b] - 1, py_[s.b], dim565(c.c, k));  // 2 px wide
  }
  for (int i = 0; i < LEAF_N; i++) {
    const P3 &l = leaves_[i];
    float sx, sy, d;
    if (project(l.x * ca - l.y * sa, l.x * sa + l.y * ca, l.z, sx, sy, d))
      cv.drawPixel((int)sx, (int)sy, i % 2 ? pal::Yellow.c : pal::Orange.c);
  }

  // Snow lying on the base, turning with it.
  for (auto &s : settled_) {
    if (s.life <= 0) continue;
    float sx, sy, d;
    if (project(s.x * ca - s.y * sa, s.x * sa + s.y * ca, SNOW_TOP, sx, sy, d))
      cv.drawPixel((int)sx, (int)sy, dim565(pal::White.c, 0.15f + 0.35f * s.life));  // faint: a dusting, not a carpet
  }

  // Falling flakes: bigger when near the camera, warm and bright in the lamp light.
  for (auto &f : flakes_) {
    if (!f.on) continue;
    float sx, sy, d;
    if (!project(f.x, f.y, f.z, sx, sy, d) || sx < 0 || sx >= W || sy < 0 || sy >= H) continue;
    float dx = f.x - lwx, dy = f.y - lwy, dz = f.z - LANTERN_Z;
    float lit = clampf(1 - (dx * dx + dy * dy + dz * dz) / 0.6f, 0, 1) * inten;
    float b = clampf(0.4f + 0.45f * f.size + 0.5f * lit, 0, 1);
    uint16_t c = rgb565((uint8_t)(255 * b), (uint8_t)((240 - 25 * lit) * b), (uint8_t)((255 - 110 * lit) * b));
    if (f.size > 0.7f && d < 5.3f) cv.fillRect((int)sx, (int)sy, 2, 2, c);
    else cv.drawPixel((int)sx, (int)sy, c);
  }
}
