#include <Arduino.h>
#include "ble_mouse_hid.h"
#include "ka8_sensor.h"
#include "mouse_config.h"
#include "mouse_inputs.h"

// Default pins for ESP32-WROOM DevKit / LOLIN32 Lite (change sensor pins via `pins <sclk> <sdio>`).
static constexpr int DEFAULT_SCLK_PIN = 18;
static constexpr int DEFAULT_SDIO_PIN = 19;

// Active-low switches & quadrature scroll wheel (common/ground leads -> GND).
static constexpr int PIN_BTN_LEFT = 25;
static constexpr int PIN_BTN_RIGHT = 26;
static constexpr int PIN_BTN_MIDDLE = 27;
static constexpr int PIN_WHEEL_A = 32;
static constexpr int PIN_WHEEL_B = 33;

static Ka8Sensor sensor(DEFAULT_SCLK_PIN, DEFAULT_SDIO_PIN);
static BleMouseHid bleMouse("KA9 BLE Mouse");
static MouseInputs inputs(PIN_BTN_LEFT, PIN_BTN_RIGHT, PIN_BTN_MIDDLE, PIN_WHEEL_A, PIN_WHEEL_B);
static MouseConfig cfg;

enum class RunMode { Idle, StreamSerial, BleHid };
static RunMode runMode = RunMode::BleHid;

static bool bleUnlocked = false;
static bool bleDebug = false;
static uint8_t cachedId1 = 0;
static uint8_t cachedId2 = 0;
static uint8_t cachedSqual = 0;

static bool lastBleConnected = false;
static uint8_t lastButtons = 0;
static long accX = 0;
static long accY = 0;
static long accWheel = 0;
static float remX = 0.0f;
static float remY = 0.0f;
static uint32_t lastBleSendMs = 0;
static uint32_t lastHealthCheckMs = 0;
static uint8_t consecutiveInvalid = 0;
static long totalX = 0;
static long totalY = 0;

static bool isSafeBidirectionalGpio(int pin) {
  if (pin < 0 || pin > 33) return false;             // 34..39 are input-only
  if (pin >= 6 && pin <= 11) return false;           // Integrated SPI flash
  if (pin == 0 || pin == 1 || pin == 2 || pin == 3)  // Boot strap / UART0
    return false;
  if (pin == 12 || pin == 15) return false;          // Boot strapping pins
  return true;
}

static void publishBleState(bool notifyClient = true) {
  char json[200];
  cfg.toJson(json, sizeof(json), bleUnlocked, cachedId1, cachedId2, cachedSqual);
  bleMouse.publishConfigState(json, notifyClient);
}

static void applyConfigToHardware(bool forceResync = false) {
  inputs.setStepsPerDetent(static_cast<int8_t>(cfg.wheelDiv));
  if (forceResync) {
    sensor.resync(400);
  }
  cachedId1 = sensor.readRegister(0x00);
  cachedId2 = sensor.readRegister(0x01);
  if (cachedId1 == 0x30) {
    uint8_t modeVal = cfg.noSleep ? 0xA0 : 0xB8;
    sensor.writeRegister(0x05, modeVal);
    uint8_t reg06 = sensor.readRegister(0x06);
    uint8_t next06 = static_cast<uint8_t>((reg06 & 0xF8) | (cfg.cpiIndex & 0x07));
    sensor.writeRegister(0x06, next06);
    cachedSqual = sensor.readRegister(0x07);
  }
  publishBleState(true);
}

static bool initSensorForTracking(uint32_t resyncMs = 400) {
  sensor.resync(resyncMs);
  cachedId1 = sensor.readRegister(0x00);
  cachedId2 = sensor.readRegister(0x01);
  if (cachedId1 != 0x30) {
    Serial.printf("Sensor init warning: ID=0x%02X:0x%02X (expected 0x30:0xD1)\n", cachedId1, cachedId2);
    publishBleState(true);
    return false;
  }
  applyConfigToHardware(false);
  uint8_t mode = sensor.readRegister(0x05);
  uint8_t reg06 = sensor.readRegister(0x06);
  Serial.printf("KA9 ready: ID=0x%02X:0x%02X MODE=0x%02X CFG=0x%02X\n",
                cachedId1, cachedId2, mode, reg06);
  return true;
}

static void printHelp() {
  Serial.println();
  Serial.println("=== KA9 BLE Optical Mouse (ESP32) ===");
  Serial.printf("Sensor: SCLK=GPIO%d SDIO=GPIO%d | Buttons L=%d R=%d M=%d | Wheel A=%d B=%d\n",
                sensor.sclkPin(), sensor.sdioPin(),
                PIN_BTN_LEFT, PIN_BTN_RIGHT, PIN_BTN_MIDDLE, PIN_WHEEL_A, PIN_WHEEL_B);
  Serial.printf("BLE: %s (cfg=%s) | Mode: %s | ix=%d iy=%d sw=%d iw=%d sc=%.2f cpi=%u wd=%u pm=%u bm=%u ns=%d\n",
                bleMouse.isConnected() ? "CONNECTED" : "advertising",
                bleUnlocked ? "UNLOCKED" : "locked",
                runMode == RunMode::BleHid         ? "ble"
                : runMode == RunMode::StreamSerial ? "stream"
                                                   : "idle/Hi-Z",
                cfg.invertX, cfg.invertY, cfg.swapXY, cfg.invertWheel,
                cfg.motionScale, cfg.cpiIndex, cfg.wheelDiv, cfg.pollMs, cfg.bleIntervalMs, cfg.noSleep);
  Serial.println("Commands:");
  Serial.println("  help              - Show this help");
  Serial.println("  ble on / ble off  - Enable/disable BLE HID mouse polling");
  Serial.println("  bledbg            - Toggle printing BLE deltas/buttons/wheel over Serial");
  Serial.println("  inputs            - Print raw button and scroll encoder pin states");
  Serial.println("  invert x|y|w      - Toggle X, Y, or Wheel inversion (saved to NVS)");
  Serial.println("  swap              - Toggle X/Y axis swap (saved to NVS)");
  Serial.println("  scale <f>         - Set sensitivity scale 0.05..5.0 (saved to NVS)");
  Serial.println("  wheeldiv <1..4>   - Set encoder transitions per detent (saved to NVS)");
  Serial.println("  cpi <0..6>        - Set PAW3204 CPI index 0..6 (saved to NVS)");
  Serial.println("  pass <newpass>    - Change mouse BLE config password (4..32 chars)");
  Serial.println("  pins <clk> <dio>  - Set SCLK and SDIO GPIOs (returns to Hi-Z)");
  Serial.println("  sniff [ms]        - Passively watch SCLK/SDIO without driving");
  Serial.println("  probe             - Resync and dump registers 0x00..0x0F");
  Serial.println("  idcheck [n]       - Read ID/status/mode/squal N times");
  Serial.println("  nosleep           - Write 0x05=0xA0 (disable Sleep1+Sleep2) and verify");
  Serial.println("  read <hex>        - Read single register (e.g. `read 0x00`)");
  Serial.println("  stream            - Poll and print deltas/buttons/wheel over Serial");
  Serial.println("  stop / hiz        - Stop polling and release bus to Hi-Z");
  Serial.println();
}

static void runSniff(uint32_t durationMs) {
  runMode = RunMode::Idle;
  sensor.release();

  int sclkPin = sensor.sclkPin();
  int sdioPin = sensor.sdioPin();
  int prevClk = digitalRead(sclkPin);
  int prevDio = digitalRead(sdioPin);
  uint32_t clkEdges = 0;
  uint32_t dioEdges = 0;

  Serial.printf("Sniffing passively for %lu ms (initial SCLK=%d, SDIO=%d)...\n",
                static_cast<unsigned long>(durationMs), prevClk, prevDio);

  uint32_t start = millis();
  while (millis() - start < durationMs) {
    int clk = digitalRead(sclkPin);
    int dio = digitalRead(sdioPin);
    if (clk != prevClk) {
      ++clkEdges;
      prevClk = clk;
    }
    if (dio != prevDio) {
      ++dioEdges;
      prevDio = dio;
    }
    delayMicroseconds(5);
  }

  Serial.printf("Sniff done: end SCLK=%d, SDIO=%d | edges SCLK=%lu, SDIO=%lu\n",
                prevClk, prevDio,
                static_cast<unsigned long>(clkEdges),
                static_cast<unsigned long>(dioEdges));
}

static void runProbe() {
  runMode = RunMode::Idle;
  Serial.printf("Resyncing and probing registers 0x00..0x0F (SCLK=GPIO%d, SDIO=GPIO%d)...\n",
                sensor.sclkPin(), sensor.sdioPin());
  sensor.resync(400);

  for (uint8_t reg = 0x00; reg <= 0x0F; ++reg) {
    uint8_t val = sensor.readRegister(reg);
    Serial.printf("  0x%02X : 0x%02X (%3u)\n", reg, val, val);
  }
}

static void runIdCheck(int count) {
  runMode = RunMode::Idle;
  sensor.resync(400);
  int ok = 0;
  for (int i = 0; i < count; ++i) {
    uint8_t id1 = sensor.readRegister(0x00);
    uint8_t id2 = sensor.readRegister(0x01);
    uint8_t mot = sensor.readRegister(0x02);
    uint8_t mode = sensor.readRegister(0x05);
    uint8_t squal = sensor.readRegister(0x07);
    if (id1 == 0x30 && id2 == 0xD1) ++ok;
    Serial.printf("  [%2d] ID=0x%02X:0x%02X MOT=0x%02X MODE=0x%02X SQUAL=0x%02X\n",
                  i + 1, id1, id2, mot, mode, squal);
    delay(5);
  }
  Serial.printf("Summary: %d/%d reads returned exact ID 0x30:0xD1\n", ok, count);
}

static void transformDeltas(int8_t rawDx, int8_t rawDy, int& outDx, int& outDy) {
  int dx = cfg.swapXY ? rawDy : rawDx;
  int dy = cfg.swapXY ? rawDx : rawDy;
  if (cfg.invertX) dx = -dx;
  if (cfg.invertY) dy = -dy;
  outDx = dx;
  outDy = dy;
}

static void flushBleReport(uint8_t buttons, bool forceSend) {
  remX += static_cast<float>(accX) * cfg.motionScale;
  remY += static_cast<float>(accY) * cfg.motionScale;
  accX = 0;
  accY = 0;

  long sendX = static_cast<long>(truncf(remX));
  long sendY = static_cast<long>(truncf(remY));
  if (!forceSend && sendX == 0 && sendY == 0 && accWheel == 0) return;

  int8_t pktX = static_cast<int8_t>(constrain(sendX, -127L, 127L));
  int8_t pktY = static_cast<int8_t>(constrain(sendY, -127L, 127L));
  int8_t pktW = static_cast<int8_t>(constrain(accWheel, -127L, 127L));
  remX -= static_cast<float>(pktX);
  remY -= static_cast<float>(pktY);
  accWheel -= pktW;

  bleMouse.sendMove(pktX, pktY, buttons, pktW);
  if (bleDebug) {
    Serial.printf("BLE tx: btn=0x%02X dx=%4d dy=%4d wheel=%4d\n", buttons, pktX, pktY, pktW);
  }
}

static bool applyKvSetting(const String& key, const String& val) {
  if (key == "ix") {
    cfg.invertX = (val.toInt() != 0);
  } else if (key == "iy") {
    cfg.invertY = (val.toInt() != 0);
  } else if (key == "sw") {
    cfg.swapXY = (val.toInt() != 0);
  } else if (key == "iw") {
    cfg.invertWheel = (val.toInt() != 0);
  } else if (key == "sc") {
    cfg.motionScale = constrain(val.toFloat(), 0.05f, 5.0f);
    remX = remY = 0.0f;
  } else if (key == "cpi") {
    cfg.cpiIndex = static_cast<uint8_t>(constrain(val.toInt(), 0, 6));
  } else if (key == "wd") {
    cfg.wheelDiv = static_cast<uint8_t>(constrain(val.toInt(), 1, 4));
  } else if (key == "pm") {
    cfg.pollMs = static_cast<uint8_t>(constrain(val.toInt(), 1, 20));
  } else if (key == "bm") {
    cfg.bleIntervalMs = static_cast<uint8_t>(constrain(val.toInt(), 5, 50));
  } else if (key == "ns") {
    cfg.noSleep = (val.toInt() != 0);
  } else {
    return false;
  }
  return true;
}

static void handleBleConfigCommand(String cmd) {
  cmd.trim();
  if (cmd.isEmpty()) return;

  if (cmd == "REFRESH") {
    if (cachedId1 == 0x30) {
      cachedSqual = sensor.readRegister(0x07);
    }
    publishBleState(true);
    bleMouse.publishConfigReply("OK:REFRESHED", true);
    return;
  }

  if (cmd == "LOCK") {
    bleUnlocked = false;
    publishBleState(true);
    bleMouse.publishConfigReply("OK:LOCKED", true);
    return;
  }

  if (cmd.startsWith("UNLOCK ")) {
    String pw = cmd.substring(7);
    if (cfg.verifyPassword(pw.c_str())) {
      bleUnlocked = true;
      publishBleState(true);
      bleMouse.publishConfigReply("OK:UNLOCKED", true);
    } else {
      bleUnlocked = false;
      publishBleState(true);
      bleMouse.publishConfigReply("ERR:BAD_PASSWORD", true);
    }
    return;
  }

  if (!bleUnlocked) {
    bleMouse.publishConfigReply("ERR:LOCKED", true);
    return;
  }

  if (cmd.startsWith("SETPASS ")) {
    String nextPw = cmd.substring(8);
    if (cfg.setPassword(nextPw.c_str())) {
      bleMouse.publishConfigReply("OK:PASS_UPDATED", true);
    } else {
      bleMouse.publishConfigReply("ERR:INVALID_PASS_LEN", true);
    }
    return;
  }

  if (cmd == "RESET") {
    cfg.resetDefaults();
    remX = remY = 0.0f;
    applyConfigToHardware(false);
    bleMouse.publishConfigReply("OK:RESET", true);
    return;
  }

  if (cmd.startsWith("SET ")) {
    String body = cmd.substring(4);
    int applied = 0;
    int start = 0;
    while (start < static_cast<int>(body.length())) {
      int sep = body.indexOf(',', start);
      if (sep < 0) sep = body.length();
      String pair = body.substring(start, sep);
      pair.trim();
      int eq = pair.indexOf('=');
      if (eq > 0) {
        String key = pair.substring(0, eq);
        String val = pair.substring(eq + 1);
        key.trim();
        val.trim();
        if (applyKvSetting(key, val)) ++applied;
      }
      start = sep + 1;
    }
    if (applied > 0) {
      cfg.save();
      applyConfigToHardware(false);
      bleMouse.publishConfigReply("OK:SAVED", true);
    } else {
      bleMouse.publishConfigReply("ERR:NO_VALID_KEYS", true);
    }
    return;
  }

  bleMouse.publishConfigReply("ERR:UNKNOWN_CMD", true);
}

static void handleCommand(String line) {
  line.trim();
  if (line.isEmpty()) return;

  if (line == "help") {
    printHelp();
  } else if (line == "inputs") {
    inputs.printRawState();
  } else if (line == "hiz" || line == "stop") {
    runMode = RunMode::Idle;
    sensor.release();
    Serial.println("Stopped; bus released to Hi-Z (INPUT).");
  } else if (line == "ble on") {
    accX = accY = accWheel = 0;
    remX = remY = 0.0f;
    initSensorForTracking();
    runMode = RunMode::BleHid;
    Serial.println("BLE HID mouse polling enabled.");
  } else if (line == "ble off") {
    runMode = RunMode::Idle;
    sensor.release();
    Serial.println("BLE HID mouse polling disabled (bus Hi-Z).");
  } else if (line == "bledbg") {
    bleDebug = !bleDebug;
    Serial.printf("bleDebug=%d\n", bleDebug);
  } else if (line == "invert x") {
    cfg.invertX = !cfg.invertX;
    cfg.save();
    publishBleState(true);
    Serial.printf("invertX=%d\n", cfg.invertX);
  } else if (line == "invert y") {
    cfg.invertY = !cfg.invertY;
    cfg.save();
    publishBleState(true);
    Serial.printf("invertY=%d\n", cfg.invertY);
  } else if (line == "invert w" || line == "invert wheel") {
    cfg.invertWheel = !cfg.invertWheel;
    cfg.save();
    publishBleState(true);
    Serial.printf("invertWheel=%d\n", cfg.invertWheel);
  } else if (line == "swap") {
    cfg.swapXY = !cfg.swapXY;
    cfg.save();
    publishBleState(true);
    Serial.printf("swapXY=%d\n", cfg.swapXY);
  } else if (line.startsWith("scale ")) {
    float val = line.substring(6).toFloat();
    if (val >= 0.05f && val <= 5.0f) {
      cfg.motionScale = val;
      remX = remY = 0.0f;
      cfg.save();
      publishBleState(true);
      Serial.printf("motionScale=%.2f\n", cfg.motionScale);
    } else {
      Serial.println("Usage: scale <0.05..5.0>");
    }
  } else if (line.startsWith("wheeldiv ")) {
    int div = line.substring(9).toInt();
    if (div >= 1 && div <= 4) {
      cfg.wheelDiv = static_cast<uint8_t>(div);
      cfg.save();
      inputs.setStepsPerDetent(static_cast<int8_t>(cfg.wheelDiv));
      publishBleState(true);
      Serial.printf("wheeldiv=%d\n", inputs.stepsPerDetent());
    } else {
      Serial.println("Usage: wheeldiv <1..4>");
    }
  } else if (line.startsWith("cpi ")) {
    int idx = line.substring(4).toInt();
    if (idx >= 0 && idx <= 6) {
      cfg.cpiIndex = static_cast<uint8_t>(idx);
      cfg.save();
      applyConfigToHardware(false);
      Serial.printf("CPI index=%d -> 0x06=0x%02X\n", idx, sensor.readRegister(0x06));
    } else {
      Serial.println("Usage: cpi <0..6>");
    }
  } else if (line.startsWith("pass ")) {
    String pw = line.substring(5);
    if (cfg.setPassword(pw.c_str())) {
      Serial.println("Password updated in NVS.");
    } else {
      Serial.println("Usage: pass <4..32 chars>");
    }
  } else if (line == "probe") {
    runProbe();
  } else if (line == "nosleep") {
    runMode = RunMode::Idle;
    cfg.noSleep = true;
    cfg.save();
    sensor.resync(400);
    sensor.writeRegister(0x05, 0xA0);
    uint8_t mode = sensor.readRegister(0x05);
    publishBleState(true);
    Serial.printf("Wrote 0x05=0xA0 -> read back 0x%02X\n", mode);
  } else if (line.startsWith("idcheck")) {
    int n = 10;
    int space = line.indexOf(' ');
    if (space > 0) {
      int parsed = line.substring(space + 1).toInt();
      if (parsed > 0 && parsed <= 100) n = parsed;
    }
    runIdCheck(n);
  } else if (line == "stream") {
    totalX = 0;
    totalY = 0;
    initSensorForTracking();
    runMode = RunMode::StreamSerial;
    Serial.println("Streaming motion/buttons/wheel over Serial (send `stop` to halt)...");
  } else if (line.startsWith("sniff")) {
    uint32_t ms = 2000;
    int space = line.indexOf(' ');
    if (space > 0) {
      long parsed = line.substring(space + 1).toInt();
      if (parsed > 0 && parsed <= 30000) ms = static_cast<uint32_t>(parsed);
    }
    runSniff(ms);
  } else if (line.startsWith("pins ")) {
    int clk = -1;
    int dio = -1;
    if (sscanf(line.c_str(), "pins %d %d", &clk, &dio) == 2 &&
        clk != dio &&
        isSafeBidirectionalGpio(clk) &&
        isSafeBidirectionalGpio(dio)) {
      runMode = RunMode::Idle;
      sensor.setPins(clk, dio);
      Serial.printf("Updated pins (Hi-Z): SCLK=GPIO%d, SDIO=GPIO%d\n", clk, dio);
    } else {
      Serial.println("Invalid GPIO pair. Avoid flash (6-11), input-only (34-39), UART0 (1,3), strap (0,2,12,15).");
    }
  } else if (line.startsWith("read ")) {
    unsigned int addr = 0;
    if (sscanf(line.c_str(), "read %x", &addr) == 1 && addr <= 0x7F) {
      runMode = RunMode::Idle;
      uint8_t val = sensor.readRegister(static_cast<uint8_t>(addr));
      Serial.printf("Reg 0x%02X -> 0x%02X (%u)\n", addr, val, val);
    } else {
      Serial.println("Usage: read <hex_addr> (0x00..0x7F)");
    }
  } else {
    Serial.printf("Unknown command: %s (type `help`)\n", line.c_str());
  }
}

void setup() {
  sensor.release();  // Keep SCLK and SDIO Hi-Z before anything else
#ifdef LED_BUILTIN
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);
#endif

  cfg.load();
  inputs.setStepsPerDetent(static_cast<int8_t>(cfg.wheelDiv));
  inputs.begin();
  lastButtons = inputs.updateButtons();

  Serial.begin(115200);
  delay(300);

  bleMouse.begin();
  initSensorForTracking();
  printHelp();
}

void loop() {
  static String cmdBuffer;
  while (Serial.available() > 0) {
    char c = static_cast<char>(Serial.read());
    if (c == '\r') continue;
    if (c == '\n') {
      handleCommand(cmdBuffer);
      cmdBuffer = "";
    } else if (cmdBuffer.length() < 64) {
      cmdBuffer += c;
    }
  }

  String bleCmd;
  if (bleMouse.takePendingCommand(bleCmd)) {
    handleBleConfigCommand(bleCmd);
  }

  bool connected = bleMouse.isConnected();
  if (connected != lastBleConnected) {
    lastBleConnected = connected;
    bleUnlocked = false;  // Always re-lock config on connect/disconnect
    accX = accY = accWheel = 0;
    remX = remY = 0.0f;
    lastButtons = inputs.updateButtons();
    Serial.printf("BLE %s\n", connected ? "connected to host!" : "disconnected, advertising...");
    if (connected && runMode == RunMode::BleHid) {
      initSensorForTracking();
    } else {
      publishBleState(false);
    }
  }

  uint8_t buttons = inputs.updateButtons();
  int8_t wheel = inputs.takeWheelDetents();
  if (cfg.invertWheel) wheel = static_cast<int8_t>(-wheel);

  if (runMode == RunMode::StreamSerial) {
    Ka8Sensor::MotionSample m = sensor.readMotion();
    bool moved = m.valid() && m.moved();
    bool btnChanged = (buttons != lastButtons);
    if (moved || btnChanged || wheel != 0) {
      int dx = 0;
      int dy = 0;
      if (moved) {
        transformDeltas(m.dx, m.dy, dx, dy);
        totalX += dx;
        totalY += dy;
      }
      lastButtons = buttons;
      Serial.printf("btn=0x%02X wheel=%3d | status=0x%02X dx=%4d dy=%4d | total=(%ld, %ld)\n",
                    buttons, wheel, m.status, dx, dy, totalX, totalY);
    }
    delay(4);
  } else if (runMode == RunMode::BleHid) {
    if (connected) {
      Ka8Sensor::MotionSample m = sensor.readMotion();
      if (!m.valid()) {
        if (consecutiveInvalid < 255) ++consecutiveInvalid;
      } else {
        consecutiveInvalid = 0;
        if (m.moved()) {
          int dx = 0;
          int dy = 0;
          transformDeltas(m.dx, m.dy, dx, dy);
          accX += dx;
          accY += dy;
        }
      }
      accWheel += wheel;

      uint32_t now = millis();
      uint8_t targetMode = cfg.noSleep ? 0xA0 : 0xB8;
      if (consecutiveInvalid >= 5 || (now - lastHealthCheckMs >= 500)) {
        lastHealthCheckMs = now;
        cachedId1 = sensor.readRegister(0x00);
        uint8_t mode = sensor.readRegister(0x05);
        if (consecutiveInvalid >= 5 || cachedId1 != 0x30 || mode != targetMode) {
          consecutiveInvalid = 0;
          if (cachedId1 != 0x30) {
            Serial.printf("KA9 watchdog: ID=0x%02X MODE=0x%02X, resyncing...\n", cachedId1, mode);
            initSensorForTracking(400);
          } else {
            sensor.writeRegister(0x05, targetMode);
          }
        }
      }

      bool btnChanged = (buttons != lastButtons);
      if (btnChanged || now - lastBleSendMs >= cfg.bleIntervalMs || abs(accX) >= 100 || abs(accY) >= 100) {
        lastButtons = buttons;
        lastBleSendMs = now;
        flushBleReport(buttons, btnChanged);
      }
      delay(cfg.pollMs);
    } else {
      lastButtons = buttons;
      delay(50);
    }
  }
}
