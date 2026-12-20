#include "ble_link.h"
#include <NimBLEDevice.h>
#include "food.h"

static const char *BLE_NAME = "Aquarium-S3";
static const char *SVC_UUID = "a9a10001-7c3e-4f1a-9b8e-6d2f0c0a5e11";
static const char *CHR_UUID = "a9a10002-7c3e-4f1a-9b8e-6d2f0c0a5e11";
static const char *ARCHIVE_UUID = "a9a10003-7c3e-4f1a-9b8e-6d2f0c0a5e11";

// NimBLE callbacks. They run on the BLE host task, so they only touch the
// volatile / mutex-guarded fields of BleLink.
class BleCallbacks : public NimBLEServerCallbacks, public NimBLECharacteristicCallbacks {
 public:
  explicit BleCallbacks(BleLink &link) : link_(link) {}

  void onConnect(NimBLEServer *) override { link_.connected_ = true; link_.connects_++; }
  void onDisconnect(NimBLEServer *) override {
    link_.connected_ = false;
    link_.disconnects_++;
    NimBLEDevice::startAdvertising();
  }
  void onWrite(NimBLECharacteristic *c) override {
    std::string v = c->getValue();
    if (v.size() >= 3 && (uint8_t)v[0] == 1) {
      portENTER_CRITICAL(&link_.mux_);
      link_.pending_ += (uint8_t)v[1];
      link_.angle_ = (int8_t)v[2];
      link_.msgs_++;
      portEXIT_CRITICAL(&link_.mux_);
    } else if (v.size() >= 7 && (uint8_t)v[0] == 2) {
      const uint8_t *b = (const uint8_t *)v.data();
      uint32_t e = b[1] | (b[2] << 8) | (b[3] << 16) | ((uint32_t)b[4] << 24);
      int16_t tz = (int16_t)(b[5] | (b[6] << 8));
      portENTER_CRITICAL(&link_.mux_);
      link_.timeEpoch_ = e;
      link_.timeTz_ = tz;
      portEXIT_CRITICAL(&link_.mux_);
    }
  }

 private:
  BleLink &link_;
};

// The phone reads the archive: hand it the latest copy from the main loop. Called once per read
// (not again for the follow-up pieces of a long read), so the pieces always fit together.
class ArchiveCallbacks : public NimBLECharacteristicCallbacks {
 public:
  explicit ArchiveCallbacks(BleLink &link) : link_(link) {}
  void onRead(NimBLECharacteristic *c) override {
    uint8_t buf[sizeof(link_.archive_)];
    portENTER_CRITICAL(&link_.mux_);
    int n = link_.archiveN_;
    memcpy(buf, link_.archive_, n);
    portEXIT_CRITICAL(&link_.mux_);
    c->setValue(buf, n);
  }

 private:
  BleLink &link_;
};

void BleLink::setArchive(const uint8_t *data, int n) {
  if (n <= 0 || n > (int)sizeof(archive_)) return;
  portENTER_CRITICAL(&mux_);
  memcpy(archive_, data, n);
  archiveN_ = n;
  portEXIT_CRITICAL(&mux_);
}

void BleLink::begin() {
  static BleCallbacks callbacks(*this);  // lives as long as the BLE stack
  static ArchiveCallbacks archiveCallbacks(*this);
  NimBLEDevice::init(BLE_NAME);
  NimBLEServer *srv = NimBLEDevice::createServer();
  srv->setCallbacks(&callbacks, false);
  NimBLEService *svc = srv->createService(SVC_UUID);
  NimBLECharacteristic *chr = svc->createCharacteristic(CHR_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  chr->setCallbacks(&callbacks);
  NimBLECharacteristic *arc = svc->createCharacteristic(ARCHIVE_UUID, NIMBLE_PROPERTY::READ, sizeof(archive_));
  arc->setCallbacks(&archiveCallbacks);
  svc->start();
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(SVC_UUID);
  adv->setScanResponse(true);  // name goes in the scan response: 128-bit UUID + name don't fit one packet
  adv->start();
}

bool BleLink::takeTime(uint32_t &epoch, int &tzMin) {
  portENTER_CRITICAL(&mux_);
  epoch = timeEpoch_; tzMin = timeTz_; timeEpoch_ = 0;
  portEXIT_CRITICAL(&mux_);
  return epoch != 0;
}

void BleLink::update(const Tick &tk, FoodPool &food) {
  int n, ang;
  portENTER_CRITICAL(&mux_);
  n = pending_; pending_ = 0; ang = angle_;
  portEXIT_CRITICAL(&mux_);
  smoothAngle_ += (ang - smoothAngle_) * 0.3f;
  float a = smoothAngle_ * DEG_TO_RAD;
  for (int i = 0; i < n; i++)
    food.spawn(W / 2 + sinf(a) * 110 * SX + frand(-12, 12), frand(-6, 4), sinf(a) * 0.8f + frand(-0.3f, 0.3f), frand(0.5f, 1.5f), tk.t);
}
