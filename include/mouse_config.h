#pragma once

#include <Arduino.h>
#include <Preferences.h>

/**
 * Persistent NVS configuration for the KA9 BLE Mouse.
 * All parameters are specific to this mouse and survive reboots/power loss.
 */
struct MouseConfig {
  bool invertX = false;
  bool invertY = false;
  bool swapXY = true;
  bool invertWheel = false;
  float motionScale = 1.0f;
  uint8_t cpiIndex = 2;       // 0..6 (PAW3204 CPI[2:0])
  uint8_t wheelDiv = 2;       // 1..4 quadrature steps per detent
  uint8_t pollMs = 3;         // 1..20 ms sensor poll period
  uint8_t bleIntervalMs = 12; // 5..50 ms BLE HID flush interval
  bool noSleep = true;        // true => 0x05=0xA0, false => 0x05=0xB8
  char deviceName[25] = "KA9 BLE Mouse";

  static constexpr const char* DEFAULT_NAME = "KA9 BLE Mouse";

  void load() {
    Preferences prefs;
    prefs.begin("ka9cfg", true);
    invertX = prefs.getBool("ix", false);
    invertY = prefs.getBool("iy", false);
    swapXY = prefs.getBool("sw", true);
    invertWheel = prefs.getBool("iw", false);
    motionScale = constrain(prefs.getFloat("sc", 1.0f), 0.05f, 5.0f);
    cpiIndex = constrain(prefs.getUChar("cpi", 2), 0, 6);
    wheelDiv = constrain(prefs.getUChar("wd", 2), 1, 4);
    pollMs = constrain(prefs.getUChar("pm", 3), 1, 20);
    bleIntervalMs = constrain(prefs.getUChar("bm", 12), 5, 50);
    noSleep = prefs.getBool("ns", true);

    String name = prefs.getString("name", DEFAULT_NAME);
    prefs.end();

    if (!isValidName(name.c_str())) {
      name = DEFAULT_NAME;
    }
    strlcpy(deviceName, name.c_str(), sizeof(deviceName));
  }

  void save() const {
    Preferences prefs;
    prefs.begin("ka9cfg", false);
    prefs.putBool("ix", invertX);
    prefs.putBool("iy", invertY);
    prefs.putBool("sw", swapXY);
    prefs.putBool("iw", invertWheel);
    prefs.putFloat("sc", motionScale);
    prefs.putUChar("cpi", cpiIndex);
    prefs.putUChar("wd", wheelDiv);
    prefs.putUChar("pm", pollMs);
    prefs.putUChar("bm", bleIntervalMs);
    prefs.putBool("ns", noSleep);
    prefs.putString("name", deviceName);
    prefs.end();
  }

  void resetDefaults() {
    invertX = false;
    invertY = false;
    swapXY = true;
    invertWheel = false;
    motionScale = 1.0f;
    cpiIndex = 2;
    wheelDiv = 2;
    pollMs = 3;
    bleIntervalMs = 12;
    noSleep = true;
    strlcpy(deviceName, DEFAULT_NAME, sizeof(deviceName));
    save();
  }

  static bool isValidName(const char* name) {
    if (name == nullptr) return false;
    size_t len = strlen(name);
    if (len < 1 || len > 24) return false;
    for (size_t i = 0; i < len; ++i) {
      char c = name[i];
      if (c < 0x20 || c > 0x7E || c == '"' || c == '\\' || c == ',') {
        return false;
      }
    }
    return true;
  }

  bool setDeviceName(const char* nextName) {
    if (!isValidName(nextName)) return false;
    strlcpy(deviceName, nextName, sizeof(deviceName));
    save();
    return true;
  }

  void toJson(char* buf, size_t len, uint8_t id1, uint8_t id2, uint8_t squal) const {
    snprintf(buf, len,
             "{\"name\":\"%s\",\"id\":\"%02X:%02X\",\"squal\":%u,"
             "\"ix\":%d,\"iy\":%d,\"sw\":%d,\"iw\":%d,\"sc\":%.2f,"
             "\"cpi\":%u,\"wd\":%u,\"pm\":%u,\"bm\":%u,\"ns\":%d}",
             deviceName, id1, id2, squal,
             invertX ? 1 : 0, invertY ? 1 : 0, swapXY ? 1 : 0, invertWheel ? 1 : 0,
             motionScale, cpiIndex, wheelDiv, pollMs, bleIntervalMs, noSleep ? 1 : 0);
  }
};
