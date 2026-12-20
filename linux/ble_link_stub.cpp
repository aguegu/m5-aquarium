// No Bluetooth link yet on Linux (the phone food jar): never connected, no food, no time.
// Replaces ../src/ble_link.cpp, which is NimBLE on the ESP32.
#include "ble_link.h"

void BleLink::begin() { Serial.printf("[ble] not on linux yet\n"); }
void BleLink::update(const Tick &, FoodPool &) {}
bool BleLink::takeTime(uint32_t &, int &) { return false; }
void BleLink::setArchive(const uint8_t *, int) {}
