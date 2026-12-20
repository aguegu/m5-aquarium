// Linux stand-in for the few Arduino-ESP32 pieces the aquarium uses.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <type_traits>

#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105

// Arduino's min/max take mixed argument types.
template <class A, class B>
constexpr typename std::common_type<A, B>::type min(A a, B b) { return b < a ? b : a; }
template <class A, class B>
constexpr typename std::common_type<A, B>::type max(A a, B b) { return a < b ? b : a; }

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
uint32_t esp_random();

// FreeRTOS spinlock, only declared in ble_link.h (the BLE stub never takes it).
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0

// Serial: printf to stdout, commands read from stdin.
class SerialPort {
 public:
  void begin(unsigned long) {}
  int printf(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
  int available();
  int read();

 private:
  char buf_[128];
  int n_ = 0, pos_ = 0;
  bool eof_ = false;
};
extern SerialPort Serial;

class EspClass {
 public:
  [[noreturn]] void restart();
  uint32_t getFreeHeap() { return 0; }
};
extern EspClass ESP;
