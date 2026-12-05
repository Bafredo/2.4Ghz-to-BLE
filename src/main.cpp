#include <Arduino.h>
#include "ble_mouse_hid.h"
#include "ka8_sensor.h"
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

enum class RunMode { Idle, StreamSerial, BleHid };
static RunMode runMode = RunMode::BleHid;

static bool invertX = false;
static bool invertY = false;
static bool swapXY = true;
static bool invertWheel = false;
static bool bleDebug = false;
static float motionScale = 1.0f;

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

static bool initSensorForTracking(uint32_t resyncMs = 400) {
  sensor.resync(resyncMs);
  uint8_t id1 = sensor.readRegister(0x00);
  uint8_t id2 = sensor.readRegister(0x01);
  if (id1 != 0x30) {
    Serial.printf("Sensor init warning: ID=0x%02X:0x%02X (expected 0x30:0xD1)\n", id1, id2);
    return false;
  }
  sensor.writeRegister(0x05, 0xA0);  // Disable Sleep1 (bit 4) and Sleep2 (bit 3) from 0xB8
  uint8_t mode = sensor.readRegister(0x05);
  uint8_t cfg = sensor.readRegister(0x06);
  Serial.printf("KA9 ready: ID=0x%02X:0x%02X MODE=0x%02X CFG=0x%02X\n", id1, id2, mode, cfg);
  return true;
}

static void printHelp() {
  Serial.println();
  Serial.println("=== KA9 BLE Optical Mouse (ESP32) ===");
  Serial.printf("Sensor: SCLK=GPIO%d SDIO=GPIO19(cur=%d) | Buttons L=%d R=%d M=%d | Wheel A=%d B=%d\n",
                sensor.sclkPin(), sensor.sdioPin(),
                PIN_BTN_LEFT, PIN_BTN_RIGHT, PIN_BTN_MIDDLE, PIN_WHEEL_A, PIN_WHEEL_B);
  Serial.printf("BLE: %s | Mode: %s | Axes: invertX=%d invertY=%d swapXY=%d invertW=%d scale=%.2f wheeldiv=%d bledbg=%d\n",
                bleMouse.isConnected() ? "CONNECTED" : "advertising",
                runMode == RunMode::BleHid         ? "ble"
                : runMode == RunMode::StreamSerial ? "stream"
                                                   : "idle/Hi-Z",
                invertX, invertY, swapXY, invertWheel, motionScale, inputs.stepsPerDetent(), bleDebug);
  Serial.println("Commands:");
  Serial.println("  help              - Show this help");
  Serial.println("  ble on / ble off  - Enable/disable BLE HID mouse polling");
  Serial.println("  bledbg            - Toggle printing BLE deltas/buttons/wheel over Serial");
  Serial.println("  inputs            - Print raw button and scroll encoder pin states");
  Serial.println("  invert x|y|w      - Toggle X, Y, or Wheel inversion");
  Serial.println("  swap              - Toggle X/Y axis swap");
  Serial.println("  scale <f>         - Set sensitivity scale (e.g. `scale 0.5`)");
  Serial.println("  wheeldiv <1..4>   - Set encoder transitions per scroll detent (default 2)");
  Serial.println("  cpi <0..6>        - Set PAW3204 CPI index (0=400..4=1000..6=1600)");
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
  int dx = swapXY ? rawDy : rawDx;
  int dy = swapXY ? rawDx : rawDy;
  if (invertX) dx = -dx;
  if (invertY) dy = -dy;
  outDx = dx;
  outDy = dy;
}

static void flushBleReport(uint8_t buttons, bool forceSend) {
  remX += static_cast<float>(accX) * motionScale;
  remY += static_cast<float>(accY) * motionScale;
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
    invertX = !invertX;
    Serial.printf("invertX=%d\n", invertX);
  } else if (line == "invert y") {
    invertY = !invertY;
    Serial.printf("invertY=%d\n", invertY);
  } else if (line == "invert w" || line == "invert wheel") {
    invertWheel = !invertWheel;
    Serial.printf("invertWheel=%d\n", invertWheel);
  } else if (line == "swap") {
    swapXY = !swapXY;
    Serial.printf("swapXY=%d\n", swapXY);
  } else if (line.startsWith("scale ")) {
    float val = line.substring(6).toFloat();
    if (val > 0.05f && val <= 5.0f) {
      motionScale = val;
      remX = remY = 0.0f;
      Serial.printf("motionScale=%.2f\n", motionScale);
    } else {
      Serial.println("Usage: scale <0.05..5.0>");
    }
  } else if (line.startsWith("wheeldiv ")) {
    int div = line.substring(9).toInt();
    if (div >= 1 && div <= 4) {
      inputs.setStepsPerDetent(static_cast<int8_t>(div));
      Serial.printf("wheeldiv=%d\n", inputs.stepsPerDetent());
    } else {
      Serial.println("Usage: wheeldiv <1..4>");
    }
  } else if (line.startsWith("cpi ")) {
    int idx = line.substring(4).toInt();
    if (idx >= 0 && idx <= 6) {
      sensor.resync(50);
      uint8_t cfg = sensor.readRegister(0x06);
      uint8_t nextCfg = static_cast<uint8_t>((cfg & 0xF8) | (idx & 0x07));
      sensor.writeRegister(0x06, nextCfg);
      uint8_t readBack = sensor.readRegister(0x06);
      Serial.printf("CPI index=%d -> 0x06=0x%02X\n", idx, readBack);
    } else {
      Serial.println("Usage: cpi <0..6>");
    }
  } else if (line == "probe") {
    runProbe();
  } else if (line == "nosleep") {
    runMode = RunMode::Idle;
    sensor.resync(400);
    sensor.writeRegister(0x05, 0xA0);
    uint8_t mode = sensor.readRegister(0x05);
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

  bool connected = bleMouse.isConnected();
  if (connected != lastBleConnected) {
    lastBleConnected = connected;
    accX = accY = accWheel = 0;
    remX = remY = 0.0f;
    lastButtons = inputs.updateButtons();
    Serial.printf("BLE %s\n", connected ? "connected to host!" : "disconnected, advertising...");
    if (connected && runMode == RunMode::BleHid) {
      initSensorForTracking();
    }
  }

  uint8_t buttons = inputs.updateButtons();
  int8_t wheel = inputs.takeWheelDetents();
  if (invertWheel) wheel = static_cast<int8_t>(-wheel);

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
      if (consecutiveInvalid >= 5 || (now - lastHealthCheckMs >= 500)) {
        lastHealthCheckMs = now;
        uint8_t id1 = sensor.readRegister(0x00);
        uint8_t mode = sensor.readRegister(0x05);
        if (consecutiveInvalid >= 5 || id1 != 0x30 || mode != 0xA0) {
          consecutiveInvalid = 0;
          if (id1 != 0x30) {
            Serial.printf("KA9 watchdog: ID=0x%02X MODE=0x%02X, resyncing...\n", id1, mode);
            initSensorForTracking(400);
          } else {
            sensor.writeRegister(0x05, 0xA0);
          }
        }
      }

      bool btnChanged = (buttons != lastButtons);
      if (btnChanged || now - lastBleSendMs >= 12 || abs(accX) >= 100 || abs(accY) >= 100) {
        lastButtons = buttons;
        lastBleSendMs = now;
        flushBleReport(buttons, btnChanged);
      }
      delay(3);
    } else {
      lastButtons = buttons;
      delay(50);
    }
  }
}
