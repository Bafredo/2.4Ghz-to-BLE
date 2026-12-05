#pragma once

#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>

/**
 * BLE HID Mouse + KA9-specific GATT Configuration Service.
 *
 * HID Report ID 1 payload (4 bytes):
 *   [0] buttons (bit0=Left, bit1=Right, bit2=Middle)
 *   [1] delta X (-127..127)
 *   [2] delta Y (-127..127)
 *   [3] wheel   (-127..127)
 */
class BleMouseHid : public BLEServerCallbacks, public BLECharacteristicCallbacks {
public:
  static constexpr const char* CFG_SERVICE_UUID = "7b3e0001-8c4a-4b1e-9d2f-4b9a8e1c0001";
  static constexpr const char* CFG_STATE_UUID   = "7b3e0002-8c4a-4b1e-9d2f-4b9a8e1c0001";
  static constexpr const char* CFG_CMD_UUID     = "7b3e0003-8c4a-4b1e-9d2f-4b9a8e1c0001";
  static constexpr const char* CFG_REPLY_UUID   = "7b3e0004-8c4a-4b1e-9d2f-4b9a8e1c0001";

  explicit BleMouseHid(const char* defaultName = "KA9 BLE Mouse")
      : deviceName_(defaultName) {}

  void begin(const char* overrideName = nullptr) {
    if (started_) return;
    started_ = true;
    if (overrideName != nullptr && overrideName[0] != '\0') {
      deviceName_ = overrideName;
    }

    BLEDevice::init(deviceName_);
    BLEServer* server = BLEDevice::createServer();
    server->setCallbacks(this);

    hid_ = new BLEHIDDevice(server);
    inputReport_ = hid_->inputReport(1);

    hid_->manufacturer()->setValue("KA9 DIY");
    hid_->pnp(0x02, 0xE502, 0xA111, 0x0210);
    hid_->hidInfo(0x00, 0x01);

    auto* security = new BLESecurity();
    security->setAuthenticationMode(ESP_LE_AUTH_BOND);
    security->setCapability(ESP_IO_CAP_NONE);

    static uint8_t reportMap[] = {
        0x05, 0x01,  // Usage Page (Generic Desktop)
        0x09, 0x02,  // Usage (Mouse)
        0xA1, 0x01,  // Collection (Application)
        0x85, 0x01,  //   Report ID (1)
        0x09, 0x01,  //   Usage (Pointer)
        0xA1, 0x00,  //   Collection (Physical)
        0x05, 0x09,  //     Usage Page (Buttons)
        0x19, 0x01,  //     Usage Minimum (1)
        0x29, 0x03,  //     Usage Maximum (3)
        0x15, 0x00,  //     Logical Minimum (0)
        0x25, 0x01,  //     Logical Maximum (1)
        0x95, 0x03,  //     Report Count (3)
        0x75, 0x01,  //     Report Size (1)
        0x81, 0x02,  //     Input (Data, Var, Abs)
        0x95, 0x01,  //     Report Count (1)
        0x75, 0x05,  //     Report Size (5)
        0x81, 0x03,  //     Input (Const, Var, Abs) padding
        0x05, 0x01,  //     Usage Page (Generic Desktop)
        0x09, 0x30,  //     Usage (X)
        0x09, 0x31,  //     Usage (Y)
        0x09, 0x38,  //     Usage (Wheel)
        0x15, 0x81,  //     Logical Minimum (-127)
        0x25, 0x7F,  //     Logical Maximum (127)
        0x75, 0x08,  //     Report Size (8)
        0x95, 0x03,  //     Report Count (3)
        0x81, 0x06,  //     Input (Data, Var, Rel)
        0xC0,        //   End Collection (Physical)
        0xC0         // End Collection (Application)
    };

    hid_->reportMap(reportMap, sizeof(reportMap));
    hid_->startServices();
    hid_->setBatteryLevel(100);

    // Custom KA9 configuration GATT service.
    BLEService* cfgService = server->createService(BLEUUID(CFG_SERVICE_UUID), 12);
    cfgStateChar_ = cfgService->createCharacteristic(
        CFG_STATE_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
    cfgStateChar_->addDescriptor(new BLE2902());
    cfgStateChar_->setValue("{}");

    cfgCmdChar_ = cfgService->createCharacteristic(
        CFG_CMD_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
    cfgCmdChar_->setCallbacks(this);

    cfgReplyChar_ = cfgService->createCharacteristic(
        CFG_REPLY_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
    cfgReplyChar_->addDescriptor(new BLE2902());
    cfgReplyChar_->setValue("OK:READY");
    cfgService->start();

    BLEAdvertising* advertising = BLEDevice::getAdvertising();
    advertising->setAppearance(HID_MOUSE);
    advertising->addServiceUUID(hid_->hidService()->getUUID());
    advertising->setScanResponse(true);
    advertising->start();
  }

  bool isConnected() const { return connected_; }

  void sendMove(int8_t dx, int8_t dy, uint8_t buttons = 0, int8_t wheel = 0) {
    if (!connected_ || inputReport_ == nullptr) return;
    auto clampHid = [](int8_t v) -> uint8_t {
      return static_cast<uint8_t>(v == -128 ? -127 : v);
    };
    uint8_t report[4] = {
        static_cast<uint8_t>(buttons & 0x07),
        clampHid(dx),
        clampHid(dy),
        clampHid(wheel),
    };
    inputReport_->setValue(report, sizeof(report));
    inputReport_->notify();
  }

  void publishConfigState(const char* json, bool notifyClient = true) {
    if (cfgStateChar_ == nullptr) return;
    cfgStateChar_->setValue(reinterpret_cast<uint8_t*>(const_cast<char*>(json)), strlen(json));
    if (notifyClient && connected_) {
      cfgStateChar_->notify();
    }
  }

  void publishConfigReply(const char* reply, bool notifyClient = true) {
    if (cfgReplyChar_ == nullptr) return;
    cfgReplyChar_->setValue(reinterpret_cast<uint8_t*>(const_cast<char*>(reply)), strlen(reply));
    if (notifyClient && connected_) {
      cfgReplyChar_->notify();
    }
  }

  bool takePendingCommand(String& outCmd) {
    bool has = false;
    portENTER_CRITICAL(&cmdMux_);
    if (hasPendingCmd_) {
      outCmd = pendingCmd_;
      pendingCmd_ = "";
      hasPendingCmd_ = false;
      has = true;
    }
    portEXIT_CRITICAL(&cmdMux_);
    return has;
  }

  void onConnect(BLEServer* /*server*/) override {
    connected_ = true;
  }

  void onConnect(BLEServer* server, esp_ble_gatts_cb_param_t* param) override {
    connected_ = true;
    // Request low-latency 7.5-15 ms BLE connection interval (units of 1.25 ms).
    server->updateConnParams(param->connect.remote_bda, 6, 12, 0, 400);
  }

  void onDisconnect(BLEServer* /*server*/) override {
    connected_ = false;
    BLEDevice::startAdvertising();
  }

  void onWrite(BLECharacteristic* pCharacteristic) override {
    if (pCharacteristic != cfgCmdChar_) return;
    std::string val = pCharacteristic->getValue();
    if (val.empty() || val.size() > 160) return;
    portENTER_CRITICAL(&cmdMux_);
    pendingCmd_ = String(val.c_str());
    hasPendingCmd_ = true;
    portEXIT_CRITICAL(&cmdMux_);
  }

private:
  const char* deviceName_;
  BLEHIDDevice* hid_ = nullptr;
  BLECharacteristic* inputReport_ = nullptr;
  BLECharacteristic* cfgStateChar_ = nullptr;
  BLECharacteristic* cfgCmdChar_ = nullptr;
  BLECharacteristic* cfgReplyChar_ = nullptr;
  bool started_ = false;
  volatile bool connected_ = false;

  portMUX_TYPE cmdMux_ = portMUX_INITIALIZER_UNLOCKED;
  String pendingCmd_;
  bool hasPendingCmd_ = false;
};
