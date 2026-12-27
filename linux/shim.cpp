// The Linux side of the shim: main(), time, Serial on stdio, Preferences in files,
// and the framebuffer display behind M5.Display.
#include <M5Unified.h>
#include <Preferences.h>
#include "config.h"
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <random>
#include <thread>

void setup();
void loop();

SerialPort Serial;
EspClass ESP;
M5Shim M5;

// ---- time ----------------------------------------------------------------------------------

static const auto t0 = std::chrono::steady_clock::now();

uint32_t micros() {
  return (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
}
uint32_t millis() {
  return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
}
void delay(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

uint32_t esp_random() {
  static std::mt19937 rng{std::random_device{}()};
  return rng();
}

// ---- Serial ----------------------------------------------------------------------------------

int SerialPort::printf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vprintf(fmt, ap);
  va_end(ap);
  fflush(stdout);
  return n;
}

// The real clock. The game trusts its clock once the phone has sent the time (ble_link.h),
// the same as the serial command "time <UTC epoch> <UTC offset in minutes>". Linux already
// has the time (NTP, the RTC at boot) and the zone (/etc/localtime), so the shim types that
// line itself: at start, and every hour after, as the game's clock runs on millis().
static bool clockLine(char *buf, size_t n, int &len) {
  static uint32_t due = 0;
  if (millis() < due) return false;
  due = millis() + 3600 * 1000u;
  time_t now = time(nullptr);
  if (now < 1735689600) return false;  // before 2025: the clock isn't set yet; try again in an hour
  struct tm tm;
  localtime_r(&now, &tm);
  len = snprintf(buf, n, "time %lld %ld\n", (long long)now, tm.tm_gmtoff / 60);
  ::printf("[linux] clock %04d-%02d-%02d %02d:%02d:%02d, UTC%+ld min\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_gmtoff / 60);
  return true;
}

int SerialPort::available() {
  if (pos_ < n_) return n_ - pos_;
  if (clockLine(buf_, sizeof(buf_), n_)) { pos_ = 0; return n_; }
  if (eof_) return 0;
  struct pollfd p = {0, POLLIN, 0};
  if (poll(&p, 1, 0) <= 0) return 0;
  ssize_t r = ::read(0, buf_, sizeof(buf_));
  if (r <= 0) { eof_ = r == 0; return 0; }  // stdin closed (e.g. /dev/null): stop asking
  n_ = (int)r; pos_ = 0;
  return n_;
}

int SerialPort::read() { return available() ? (unsigned char)buf_[pos_++] : -1; }

void EspClass::restart() {
  fflush(stdout);
  exit(0);  // "reset": the reef is cleared; start the program again
}

// ---- Preferences ----------------------------------------------------------------------------

static std::string dataDir() {
  if (const char *d = getenv("AQUA_DATA")) return d;
  const char *home = getenv("HOME");
  return std::string(home ? home : ".") + "/.local/share/m5-aquarium";
}

static void mkdirs(const std::string &path) {
  for (size_t i = 1; i <= path.size(); i++)
    if (i == path.size() || path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
}

bool Preferences::begin(const char *ns, bool) {
  dir_ = dataDir() + "/" + ns;
  mkdirs(dir_);
  return true;
}

size_t Preferences::getBytes(const char *key, void *buf, size_t len) {
  int fd = open((dir_ + "/" + key).c_str(), O_RDONLY);
  if (fd < 0) return 0;
  ssize_t r = ::read(fd, buf, len);
  close(fd);
  return r > 0 ? (size_t)r : 0;
}

size_t Preferences::putBytes(const char *key, const void *buf, size_t len) {
  // Write a new file and rename it over the old one: a power cut leaves one or the other.
  std::string path = dir_ + "/" + key, tmp = path + ".new";
  int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return 0;
  bool ok = write(fd, buf, len) == (ssize_t)len && fsync(fd) == 0;
  close(fd);
  if (!ok || rename(tmp.c_str(), path.c_str()) != 0) { unlink(tmp.c_str()); return 0; }
  return len;
}

bool Preferences::getBool(const char *key, bool def) {
  uint8_t b;
  return getBytes(key, &b, 1) == 1 ? b != 0 : def;
}

uint8_t Preferences::getUChar(const char *key, uint8_t def) {
  uint8_t b;
  return getBytes(key, &b, 1) == 1 ? b : def;
}

// ---- display and RTC ------------------------------------------------------------------------

// The text console draws on the same framebuffer (kernel messages, the cursor): put it in
// graphics mode while the tank runs, and back to text when the program ends.
static int ttyFd = -1;
static void consoleText() {
  if (ttyFd >= 0) ioctl(ttyFd, KDSETMODE, KD_TEXT);
}
static void onSignal(int) { exit(0); }  // runs atexit: the console comes back

bool LinuxDisplay::open(const char *dev) {
  int fd = ::open(dev, O_RDWR);
  if (fd < 0) { fprintf(stderr, "%s: %s\n", dev, strerror(errno)); return false; }
  struct fb_var_screeninfo v;
  struct fb_fix_screeninfo f;
  if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) {
    fprintf(stderr, "%s: not a framebuffer\n", dev);
    close(fd);
    return false;
  }
  // Without a text console on it (an SPI panel, no fbcon) nothing unblanks the screen: DRM's
  // fbdev emulation starts it blanked and draws nothing until told. Harmless when it's on.
  ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
  w_ = v.xres; h_ = v.yres; bpp_ = v.bits_per_pixel; stride_ = f.line_length;
  if (const char *fl = getenv("AQUA_FLIP")) { flipH_ = strchr(fl, 'h'); flipV_ = strchr(fl, 'v'); }
  ro_ = v.red.offset; go_ = v.green.offset; bo_ = v.blue.offset;
  if (bpp_ != 16 && bpp_ != 32) { fprintf(stderr, "%s: %d bpp not supported\n", dev, bpp_); close(fd); return false; }
  mem_ = (uint8_t *)mmap(nullptr, (size_t)stride_ * h_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (mem_ == MAP_FAILED) { mem_ = nullptr; perror("mmap"); return false; }
  memset(mem_, 0, (size_t)stride_ * h_);
  ::printf("[linux] display %s %dx%d %d bpp, rgb offsets %d/%d/%d\n", dev, w_, h_, bpp_, ro_, go_, bo_);

  ttyFd = ::open("/dev/tty0", O_RDWR);
  if (ttyFd >= 0 && ioctl(ttyFd, KDSETMODE, KD_GRAPHICS) == 0) {
    atexit(consoleText);
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
  }
  return true;
}

void LinuxDisplay::present(lgfx::LGFX_Sprite &cv, int x, int y) {
  const int sw = cv.width(), sh = cv.height();
  const uint16_t *src = (const uint16_t *)cv.getBuffer();  // RGB565, bytes swapped (LovyanGFX)
  if (!mem_ || !src) return;
  const int ox = (w_ - sw) / 2 + x, oy = (h_ - sh) / 2 + y;
  for (int row = 0; row < sh; row++) {
    int dy = oy + row;
    if (dy < 0 || dy >= h_) continue;
    // Upside down (rotation 2): the last canvas row and column come first; a mirror
    // (AQUA_FLIP) reverses one of them again.
    const bool rx = (rot_ == 2) != flipH_, ry = (rot_ == 2) != flipV_;
    const uint16_t *s = ry ? src + (sh - 1 - row) * sw : src + row * sw;
    uint8_t *d = mem_ + (size_t)dy * stride_;
    for (int col = 0; col < sw; col++) {
      int dx = ox + col;
      if (dx < 0 || dx >= w_) continue;
      uint16_t p = s[rx ? sw - 1 - col : col];
      p = (uint16_t)(p << 8 | p >> 8);
      if (bpp_ == 16) { ((uint16_t *)d)[dx] = p; continue; }
      uint32_t r = p >> 11, g = (p >> 5) & 63, b = p & 31;
      r = r << 3 | r >> 2; g = g << 2 | g >> 4; b = b << 3 | b >> 2;
      ((uint32_t *)d)[dx] = 0xFF000000u | r << ro_ | g << go_ | b << bo_;
    }
  }
}

bool M5Shim::RtcShim::getDateTime(m5::rtc_datetime_t *dt) const {
  time_t now = time(nullptr);
  struct tm tm;
  gmtime_r(&now, &tm);
  dt->date.year = tm.tm_year + 1900;
  dt->date.month = tm.tm_mon + 1;
  dt->date.date = tm.tm_mday;
  dt->date.weekDay = tm.tm_wday;
  dt->time.hours = tm.tm_hour;
  dt->time.minutes = tm.tm_min;
  dt->time.seconds = tm.tm_sec;
  return true;
}

void M5Shim::begin(const Config &) {
  const char *dev = getenv("AQUA_FB");
  if (!Display.open(dev ? dev : "/dev/fb0")) exit(1);
  Touch.begin();
}

// ---- touch ----------------------------------------------------------------------------------

static bool isTouchscreen(int fd) {
  unsigned long abs[(ABS_MAX + 1 + 8 * sizeof(long) - 1) / (8 * sizeof(long))] = {};
  if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs) < 0) return false;
  auto has = [&](int c) { return abs[c / (8 * sizeof(long))] >> (c % (8 * sizeof(long))) & 1; };
  return has(ABS_MT_POSITION_X) && has(ABS_MT_POSITION_Y);
}

void M5Shim::TouchShim::begin() {
  if (const char *dev = getenv("AQUA_TOUCH_DEV")) {
    fd = ::open(dev, O_RDONLY | O_NONBLOCK);
  } else if (DIR *d = opendir("/dev/input")) {
    while (struct dirent *e = readdir(d)) {
      if (strncmp(e->d_name, "event", 5)) continue;
      std::string path = std::string("/dev/input/") + e->d_name;
      int f = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
      if (f >= 0 && isTouchscreen(f)) { fd = f; break; }
      if (f >= 0) close(f);
    }
    closedir(d);
  }
  char name[64] = "none";
  if (fd >= 0) ioctl(fd, EVIOCGNAME(sizeof(name)), name);
  ::printf("[linux] touch: %s\n", name);
}

void M5Shim::TouchShim::update() {
  detail.clicked = detail.hold = false;
  if (fd < 0) return;
  struct input_event ev[32];
  ssize_t n;
  while ((n = ::read(fd, ev, sizeof(ev))) > 0) {
    for (int i = 0; i < (int)(n / sizeof(ev[0])); i++) {
      const input_event &e = ev[i];
      // The first finger only: ABS_X/ABS_Y follow it, BTN_TOUCH says whether it is down.
      // In each report the kernel sends BTN_TOUCH before ABS_X/ABS_Y, so a press's position
      // is only known at the report's end (SYN_REPORT); taken at BTN_TOUCH it was the last
      // touch's, and a tap anywhere else looked like a 24+ px drag and was no tap.
      if (e.type == EV_ABS && e.code == ABS_X) curX = e.value;
      else if (e.type == EV_ABS && e.code == ABS_Y) curY = e.value;
      else if (e.type == EV_SYN && e.code == SYN_REPORT && startPending) {
        startPending = false; downX = curX; downY = curY;
      } else if (e.type == EV_KEY && e.code == BTN_TOUCH) {
        if (e.value && !down) { down = true; held = false; startPending = true; downAt = millis(); }
        else if (!e.value && down) {
          down = false;
          int dx = curX - downX, dy = curY - downY;
          if (!held && millis() - downAt < 400 && dx * dx + dy * dy < 24 * 24) detail.clicked = true;
        }
      }
    }
  }
  if (down && !held && millis() - downAt >= holdMs) { held = true; detail.hold = true; }
  detail.pressed = down;
  // Touch coordinates are the screen's (tutorial ch. 13); the canvas sits centred on it.
  detail.x = (detail.clicked ? downX : curX) - (M5.Display.width() - W) / 2;
  detail.y = (detail.clicked ? downY : curY) - (M5.Display.height() - H) / 2;
  // A mirrored picture (AQUA_FLIP): a tap lands where the mirrored tank shows it.
  if (M5.Display.flipH()) detail.x = W - 1 - detail.x;
  if (M5.Display.flipV()) detail.y = H - 1 - detail.y;
}

// ---- the desk clock ---------------------------------------------------------------------------

// The time (HH:MM) in the sky above the water, top right, and the Wi-Fi signal left of it,
// in the tank's neon style: a dim glow under a bright line, dimmed at night with the rest of
// the tank (nightAt, night.h). AQUA_CLOCK=0 hides the clock, AQUA_NET=0 the Wi-Fi icon.
#include "neon.h"
#include "night.h"

static void neonText(lgfx::LGFX_Sprite &cv, const char *s, int x, int y, const Neon &n, float k) {
  cv.setTextColor(dim565(n.g, k));
  for (int d = -1; d <= 1; d += 2) { cv.drawString(s, x + d, y); cv.drawString(s, x, y + d); }
  cv.setTextColor(dim565(n.c, k));
  cv.drawString(s, x, y);
}

// The Wi-Fi signal: 0 no link, 1-4 the dot and up to three arcs. A thread asks
// `iw dev <if> link` every 5 s (no /proc/net/wireless without cfg80211's wireless
// extensions), so the fork never stalls a frame. Without iw: the link state alone.
static std::atomic<int> wifiLevel{0};  // 0 no link, 1 link with no level known, else dBm
static void wifiPoll(const char *ifname) {
  char cmd[64], path[64], line[128];
  snprintf(cmd, sizeof(cmd), "iw dev %s link 2>/dev/null", ifname);
  snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", ifname);
  for (;;) {
    int level = 0;
    char state[16] = "";
    if (FILE *f = fopen(path, "r")) { if (!fgets(state, sizeof(state), f)) state[0] = 0; fclose(f); }
    if (!strncmp(state, "up", 2)) {
      level = 1;
      if (FILE *p = popen(cmd, "r")) {
        while (fgets(line, sizeof(line), p)) {
          int dbm;
          if (sscanf(line, " signal: %d dBm", &dbm) == 1) level = dbm;
          if (strstr(line, "Not connected")) level = 0;
        }
        pclose(p);
      }
    }
    wifiLevel = level;
    sleep(5);
  }
}

static int wifiBars() {
  static bool started = false;
  if (!started) {
    started = true;
    static const char *ifname = getenv("AQUA_WIFI_IF") ? getenv("AQUA_WIFI_IF") : "wlan0";
    std::thread(wifiPoll, ifname).detach();
  }
  int level = wifiLevel;
  if (level == 0) return 0;
  if (level == 1) return 4;  // linked, level unknown
  return level >= -55 ? 4 : level >= -67 ? 3 : level >= -78 ? 2 : 1;
}

// The usual Wi-Fi fan, the dot at (x, y): lit arcs bright over their glow, the others glow
// only; no link: all dim, the dot orange.
static void wifiIcon(lgfx::LGFX_Sprite &cv, int x, int y, int bars, float k) {
  const uint16_t on = dim565(pal::Cyan.c, k), glow = dim565(pal::Cyan.g, k), off = dim565(pal::Cyan.g, 0.5f * k);
  for (int i = 1; i <= 3; i++) {
    int r = 5 * i + 2;
    bool lit = bars > i;
    cv.drawArc(x, y, r + 1, r - 2, 225, 315, lit ? glow : off);
    if (lit) cv.drawArc(x, y, r, r - 1, 225, 315, on);
  }
  cv.fillCircle(x, y, 2, bars ? on : dim565(pal::Orange.c, k));
}

float tankAgeDays();  // src/main.cpp: the reef's age, 0 on the day it is born

// AQUA_HOLD=0: a hold doesn't switch to the snowy night, and the tank always comes first
bool aquaHoldSwitches() {
  static const bool on = !getenv("AQUA_HOLD") || strcmp(getenv("AQUA_HOLD"), "0");
  return on;
}

void drawClock(lgfx::LGFX_Sprite &cv) {
  static const bool on = !getenv("AQUA_CLOCK") || strcmp(getenv("AQUA_CLOCK"), "0");
  static const bool net = !getenv("AQUA_NET") || strcmp(getenv("AQUA_NET"), "0");
  static const bool days = !getenv("AQUA_DAYS") || strcmp(getenv("AQUA_DAYS"), "0");
  time_t now = time(nullptr);
  struct tm tm;
  localtime_r(&now, &tm);
  float k = 1 - 0.55f * nightAt(tm.tm_hour + tm.tm_min / 60.0f);
  int right = cv.width() - 12, below = 7;
  if (on && now >= 1735689600) {  // no clock before the time is set
    char hm[8];
    strftime(hm, sizeof(hm), "%H:%M", &tm);
    cv.setFont(&fonts::Orbitron_Light_32);
    cv.setTextDatum(lgfx::textdatum_t::top_right);
    neonText(cv, hm, cv.width() - 12, 7, pal::Cyan, k);
    right -= cv.textWidth(hm) + 14;
    below = 46;
  }
  if (days) {  // the tank's day, under the clock: DAY 1 on the day the reef is born
    float age = tankAgeDays();
    char d[16];
    snprintf(d, sizeof(d), "DAY %d", age > 0 ? (int)age + 1 : 1);
    cv.setFont(&fonts::Orbitron_Light_24);
    cv.setTextDatum(lgfx::textdatum_t::top_right);
    neonText(cv, d, cv.width() - 12, below, pal::Cyan, 0.8f * k);
  }
  if (net) wifiIcon(cv, right - 12, 36, wifiBars(), k);  // centred on the digits (rows 16-39)
}

// ---- main -----------------------------------------------------------------------------------

int main() {
  // The game was tuned at the CoreS3's ~30 fps; it scales motion by the real frame time,
  // so the cap only keeps it from spinning the CPU.
  const char *fps = getenv("AQUA_FPS");
  const auto frame = std::chrono::microseconds(1000000 / (fps ? atoi(fps) : 30));
  setup();
  auto next = std::chrono::steady_clock::now();
  for (;;) {
    loop();
    next += frame;
    auto now = std::chrono::steady_clock::now();
    if (next > now) std::this_thread::sleep_until(next);
    else next = now;  // running late: don't try to catch up
  }
}
