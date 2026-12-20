// Linux stand-in for ESP32 Preferences (NVS): one small file per key, in
// $AQUA_DATA/<namespace>/ (default ~/.local/share/m5-aquarium).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

class Preferences {
 public:
  bool begin(const char *ns, bool readOnly = false);
  size_t getBytes(const char *key, void *buf, size_t len);
  size_t putBytes(const char *key, const void *buf, size_t len);
  bool getBool(const char *key, bool def = false);
  size_t putBool(const char *key, bool v) { uint8_t b = v; return putBytes(key, &b, 1); }
  uint8_t getUChar(const char *key, uint8_t def = 0);
  size_t putUChar(const char *key, uint8_t v) { return putBytes(key, &v, 1); }

 private:
  std::string dir_;
};
