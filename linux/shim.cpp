// The Linux side of the shim: main(), time, Serial on stdio, Preferences in files,
// and the framebuffer display behind M5.Display.
#include <M5Unified.h>
#include <Preferences.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <poll.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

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

int SerialPort::available() {
  if (pos_ < n_) return n_ - pos_;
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

bool LinuxDisplay::setup(const char *dev) {
  int w = 320, h = 240;
  int fd = open(dev, O_RDONLY);
  struct fb_var_screeninfo v;
  if (fd >= 0 && ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0) { w = v.xres; h = v.yres; }
  if (fd >= 0) close(fd);
  else { fprintf(stderr, "%s: %s\n", dev, strerror(errno)); return false; }
  auto cfg = panel_.config();
  cfg.memory_width = cfg.panel_width = w;
  cfg.memory_height = cfg.panel_height = h;
  panel_.config(cfg);
  panel_.setDeviceName(dev);
  setPanel(&panel_);
  ::printf("[linux] display %s %dx%d\n", dev, w, h);
  return true;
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
  if (!Display.setup(dev ? dev : "/dev/fb0") || !Display.init()) exit(1);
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
