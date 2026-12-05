# 2.4 GHz Mouse to BLE (`KA9_mouse`)

Convert a 2.4 GHz wireless optical mouse built around a **KA9** optical sensor into a **Bluetooth Low Energy (BLE) HID Mouse** using an **ESP32** (`ESP32-WROOM` DevKit or `Wemos LOLIN32 Lite`).

---

## Table of Contents
1. [Project Overview](#1-project-overview)
2. [KA9 Hardware Reverse-Engineering Findings](#2-ka9-hardware-reverse-engineering-findings)
3. [Wiring & Electrical Safety](#3-wiring--electrical-safety)
4. [Serial Protocol & Bring-Up Findings](#4-serial-protocol--bring-up-findings)
5. [BLE HID Architecture & Motion Pipeline](#5-ble-hid-architecture--motion-pipeline)
6. [Firmware Structure](#6-firmware-structure)
7. [Build, Flash & Monitor](#7-build-flash--monitor)
8. [Serial CLI Reference](#8-serial-cli-reference)
9. [Troubleshooting Notes](#9-troubleshooting-notes)

---

## 1. Project Overview

Many budget 2.4 GHz wireless mice pair a proprietary 2.4 GHz microcontroller/radio IC with an 8-pin optical navigation sensor such as the **KA8** or **KA9**. Once the original wireless dongle is lost (or if you want native Bluetooth connectivity), the original 2.4 GHz controller can be removed and replaced with an ESP32 wired directly to the sensor's 2-wire synchronous serial bus (`SDIO` and `SCLK`).

Through hardware probing and register verification, the **KA9** on this mouse board was confirmed to be protocol- and register-compatible with the **KA8 / PixArt PAW3204** family (`Product_ID1 = 0x30`, `Product_ID2 = 0xD1`).

---

## 2. KA9 Hardware Reverse-Engineering Findings

### Measured KA9 8-Pin Layout (Relative to Pin 6 `GND`)

| KA9 Pin | Verified Function | Measured Idle Voltage | Circuit Notes |
| :-: | :--- | :---: | :--- |
| **1** | `RST / QB / PD` (board-dependent) | — | Leave untouched on PCB |
| **2** | `MOTSWK` (motion wake output / GND) | — | Leave untouched on PCB |
| **3** | `SDIO` (bidirectional serial data) | `0.01 V` | Isolated from removed 2.4 GHz IC → wire to ESP32 `GPIO 19` |
| **4** | `SCLK` (serial clock input) | `0.00 V` | Isolated from removed 2.4 GHz IC → wire to ESP32 `GPIO 18` |
| **5** | `LED` (optical LED drive) | — | Keep original mouse LED circuit intact |
| **6** | `VSS` / `GND` | `0.00 V` | Common ground → wire to ESP32 `GND` |
| **7** | `VDD` (digital supply) | `2.90 V` | Supplied by original mouse batteries |
| **8** | `VDDA` (internal analog regulator) | `2.08 V` | Connected to a `10 µF` filter capacitor to `GND`; **do not connect to 3.3 V or ESP32** |

### Confirmed Register Identity & Defaults
Probing the KA9 over `SCLK`/`SDIO` yielded:
- `0x00` (`Product_ID1`): **`0x30`** (PAW3204/KA8 signature)
- `0x01` (`Product_ID2`): **`0xD1`**
- `0x02` (`Motion_Status`): `0x02` idle / `0x82` with motion (`bit 7 = 1`, bits `[2:0]` resolution indicator)
- `0x03` (`Delta_X`): Signed 8-bit two's complement X delta
- `0x04` (`Delta_Y`): Signed 8-bit two's complement Y delta
- `0x05` (`Operation_Mode`): **`0xB8`** power-on default (sleep modes enabled; written to **`0xA8`** to disable sleep during active tracking)
- `0x06` (`Configuration`): **`0x02`** default (`CPI[2:0]`)
- `0x07` (`Image_Quality` / `SQUAL`): `0x00` when lifted/no surface, `0x3F`–`0x4C` / `0xE0` over textured desk/paper surfaces

---

## 3. Wiring & Electrical Safety

### ESP32 Connections (`esp32dev` / `lolin32_lite`)

| ESP32 Pin | KA9 / Mouse Hardware Pin | Signal |
| :--- | :--- | :--- |
| **GPIO 18** | KA9 **Pin 4** | `SCLK` (ESP32 output → sensor input) |
| **GPIO 19** | KA9 **Pin 3** | `SDIO` (bidirectional open/tri-state I/O) |
| **GPIO 25** | Left click switch | Active-low (`INPUT_PULLUP`, other lead → `GND`) |
| **GPIO 26** | Right click switch | Active-low (`INPUT_PULLUP`, other lead → `GND`) |
| **GPIO 27** | Scroll wheel click (Middle) | Active-low (`INPUT_PULLUP`, other lead → `GND`) |
| **GPIO 32** | Scroll encoder **Lead A** | Quadrature A (`INPUT_PULLUP`, common pin → `GND`) |
| **GPIO 33** | Scroll encoder **Lead B** | Quadrature B (`INPUT_PULLUP`, common pin → `GND`) |
| **GND** | KA9 **Pin 6** + switch/encoder commons | Common ground reference |

> **Why `GPIO 25, 26, 27, 32, 33`?** On ESP32, `GPIO 34–39` are input-only and **lack internal pull-up resistors**. `GPIO 25, 26, 27, 32, 33` all have internal `INPUT_PULLUP` and no boot-strapping conflicts.

### Safety Rules
1. **Isolate the original 2.4 GHz controller IC first:** In this build, the original controller IC was completely desoldered/removed from the mouse PCB so it cannot contend with the ESP32 on `SCLK`/`SDIO`.
2. **Do not bridge power rails:** Keep the mouse board powered by its original batteries (`~2.90 V` on `VDD`), and leave the ESP32 `3V3` / `5V` / `VIN` pins disconnected from the mouse PCB.
3. **Never drive `Pin 8` (`VDDA`):** It is an internal `~2.08 V` analog supply filtered by an onboard `10 µF` capacitor. Loading or driving it with `3.3 V` can damage or destabilize the sensor.
4. **Do not drive `SCLK`/`SDIO` into an unpowered sensor:** Firmware initializes both pins as Hi-Z (`INPUT`) at boot (`sensor.release()`), preventing back-powering through ESD diodes if the mouse is off.
5. **Optional level-protection resistors:** Because ESP32 GPIOs are `3.3 V` while the battery-powered KA9 runs at `2.90 V`, `330 Ω – 1 kΩ` series resistors on `SCLK` and `SDIO` are recommended for long-term builds.

---

## 4. Serial Protocol & Bring-Up Findings

The KA9 implements the PAW3204/KA8 2-wire synchronous serial interface (`include/ka8_sensor.h`):
- **Idle state:** `SCLK` idles **HIGH**.
- **Clocking:** Data on `SDIO` changes on the **falling edge** of `SCLK` and is sampled on the **rising edge** (MSB first, 8-bit address + 8-bit data).
- **Read frame:** `addr & 0x7F` (bit 7 = `0`) → switch `SDIO` to `INPUT` → `4 µs` turnaround → clock 8 data bits in.
- **Write frame:** `addr | 0x80` (bit 7 = `1`) → clock 8 data bits out → `120 µs` post-write delay (`> tSWR` `100 µs`).

### Key Reliability Fixes Found During Testing
1. **Proper `tRESYNC` (`LOW -> HIGH`) pulse:** Holding `SCLK` HIGH alone did not reliably resync the sensor after sleep/desync (`0x00` occasionally shifted left by 1 bit to `0x60`). Pulling `SCLK` `LOW` for `10 µs` (`>= tRESYNC` `1 µs`) before holding `HIGH` for `400 ms` (`> tSIWTT` max `320 ms`) restored deterministic `0x30:0xD1` reads.
2. **Disabling sleep mode (`0x05 = 0xA8`):** Default `Operation_Mode` (`0xB8` = `1011 1000`) enables Sleep1/Sleep2, which caused periodic `0x8F` / `0xFF` timeouts during continuous polling. Clearing bit 4 (`0xA8`) eliminated idle glitches (`20/20` consecutive `0x30:0xD1` reads).
3. **Interrupt-safe critical sections (`portENTER_CRITICAL`):** While BLE radio notifications were active, BT/FreeRTOS interrupts could preempt bit-banging mid-byte and stretch `SCLK` pulses. Wrapping `readRegister()` and `writeRegister()` transactions with `portENTER_CRITICAL(&mux_)` / `portEXIT_CRITICAL(&mux_)` keeps bit timing exact.
4. **Gating deltas strictly on `Motion_Status`:** `Delta_X` (`0x03`) and `Delta_Y` (`0x04`) are only read and accumulated when `MotionSample::valid()` (`(status & 0x60) == 0 && status != 0xFF`) and `MotionSample::moved()` (`(status & 0x80) != 0`) are both true.

---

## 5. BLE HID Architecture & Motion Pipeline

Implemented in `include/ble_mouse_hid.h` and `src/main.cpp`:
- **Device Name:** `KA9 BLE Mouse`
- **GATT Services:** HID (`0x1812`), Device Information (`0x180A`), Battery (`0x180F`, `100%`)
- **Appearance:** `HID_MOUSE` (`0x03C2`)
- **Security:** `ESP_LE_AUTH_BOND` with `ESP_IO_CAP_NONE` ("Just Works" bonding for Linux BlueZ, Windows, and macOS)
- **HID Report (ID `1`, 4 bytes):** `[buttons (3 bits + 5 pad), dx (-127..127), dy (-127..127), wheel (-127..127)]`
- **Low-Latency Connection Interval:** `onConnect()` calls `server->updateConnParams(param->connect.remote_bda, 6, 12, 0, 400)` to request a `7.5–15 ms` BLE connection interval.
- **Polling & Accumulation:**
  - Sensor polled every `3 ms` into `accX` / `accY`.
  - Combined packet flushed every `12 ms` (~`83 Hz`, or earlier if `|accX| >= 100 || |accY| >= 100`) with fractional `motionScale` remainder carry (`remX`, `remY`).
- **Axis Calibration:** For this mouse's PCB orientation, `swapXY = true` (`invertX = false`, `invertY = false`) maps physical Right/Left/Up/Down directly to cursor `+X`/`-X`/`-Y`/`+Y`.

---

## 6. Firmware Structure

```text
KA9_mouse/
├── platformio.ini           # PlatformIO environments (esp32dev default, lolin32_lite)
├── docs/
│   └── KA8_reference.md     # KA8 / PAW3204 datasheet & KA9 register notes
├── include/
│   ├── ka8_sensor.h         # Interrupt-safe 2-wire serial driver (Ka8Sensor)
│   ├── mouse_config.h       # NVS persistent settings & password lock (MouseConfig)
│   ├── mouse_inputs.h       # Debounced clicks + ISR quadrature scroll wheel (MouseInputs)
│   └── ble_mouse_hid.h      # ESP32 Bluedroid BLE HID + Config GATT service (BleMouseHid)
├── pc-configurator/         # Wails (Go + BlueZ D-Bus) desktop configurator app
└── src/
    └── main.cpp             # BLE HID loop, axis mapping, and interactive serial CLI
```

---

## 7. Build, Flash & Monitor

Requires [PlatformIO Core](https://platformio.org/).

```bash
# Build default environment (ESP32-WROOM DevKit)
pio run -e esp32dev

# Upload at 115200 baud (specify port if needed)
pio run -e esp32dev -t upload --upload-port /dev/ttyUSB0

# Open serial monitor (115200 baud, RTS/DTR held low)
pio device monitor
```

To build for a **Wemos LOLIN32 Lite** instead:
```bash
pio run -e lolin32_lite -t upload
```

### Pairing on Linux / Desktop
1. Power the mouse board (original batteries) and power the ESP32 via USB (or external 5 V/3.3 V supply).
2. Open Bluetooth settings on your PC (or `bluetoothctl`), scan, and pair/connect to **`KA9 BLE Mouse`**.
3. Place the mouse over a textured surface (desk/mousepad/paper) and move it.

---

## 8. Serial CLI Reference

Connect at `115200` baud (`LF` line endings):

| Command | Description |
| :--- | :--- |
| `help` | Print current pins, BLE state, axis flags, and command list |
| `ble on` / `ble off` | Re-initialize sensor and enable BLE HID mode, or halt in Hi-Z |
| `bledbg` | Toggle printing transmitted `BLE tx: btn=... dx=... dy=... wheel=...` packets |
| `inputs` | Print raw GPIO levels for Left/Right/Middle buttons and Wheel A/B |
| `invert x` / `invert y` / `invert w` | Toggle X, Y, or Scroll Wheel direction inversion |
| `swap` | Toggle swapping X and Y axes |
| `scale <f>` | Set fractional sensitivity multiplier (`0.05..5.0`, default `1.00`) |
| `wheeldiv <1..4>` | Set quadrature transitions per scroll detent (default `2`) |
| `cpi <0..6>` | Write PAW3204 `CPI[2:0]` to register `0x06` (`0`=400, `1`=500, `2`=600, `3`=800, `4`=1000, `5`=1200, `6`=1600) |
| `pins <clk> <dio>` | Reassign `SCLK` and `SDIO` GPIOs at runtime (returns bus to Hi-Z) |
| `sniff [ms]` | Passively monitor `SCLK`/`SDIO` edges without driving either pin |
| `probe` | Resync bus and dump registers `0x00..0x0F` |
| `idcheck [n]` | Read `0x00`, `0x01`, `0x02`, `0x05`, `0x07` `n` times to verify bus stability |
| `nosleep` | Write `0x05 = 0xA8` (disable sleep) and read back to verify |
| `read <hex>` | Read a single 7-bit register address (e.g. `read 0x00`) |
| `stream` | Print live `(dx, dy)` deltas and accumulated totals over Serial |
| `stop` / `hiz` | Stop polling and release `SCLK` & `SDIO` to Hi-Z (`INPUT`) |

---

## 9. Troubleshooting Notes

- **ESP32 upload drops mid-flash or fails after switching baud (`460800`):** `platformio.ini` sets `upload_speed = 115200` for `esp32dev` to prevent serial sync failures on noisy USB-UART links/cables.
- **USB enumeration fails (`error -71` in `dmesg` / `journalctl -k`):** Try another USB port or Micro-USB data cable; also verify the ESP32 `3V3` rail isn't shorted/loaded by external wiring.
- **Serial port busy (`Resource temporarily unavailable`):** Close `pio device monitor` (`Ctrl+C` or `Ctrl+]`) before running `pio run -t upload`.
- **`monitor_rts = 0` / `monitor_dtr = 0`:** Configured in `platformio.ini` so opening `pio device monitor` on CP2102 DevKits does not hold `EN`/`GPIO0` in reset.
- **`0xF8`/`0xFF`/`0x80` on odd register addresses and `0x00` on even ones:** Indicates `SDIO` is floating (mouse battery off, sleep mode active, or loose `SDIO`/`SCLK`/`GND` jumper wire).
- **`SQUAL=0x00` during `idcheck`:** Sensor is lifted or over a featureless/reflective surface; place it on textured paper or a desk to track.

---

## 10. Wails PC Configurator (`pc-configurator/`)

A desktop app built with **Wails v2** (`Go` + `BlueZ D-Bus` + HTML/JS) lets you configure all mouse parameters over Bluetooth without USB:
- **GATT Service:** `7b3e0001-8c4a-4b1e-9d2f-4b9a8e1c0001` (State `...0002`, Command `...0003`, Reply `...0004`)
- **Password Lock:** Changes require unlocking with the mouse password (default: `ka9mouse`; auto-locks on BLE disconnect; changeable once unlocked).
- **Persistent Storage:** All settings (`swapXY`, `invertX`, `invertY`, `invertWheel`, `motionScale`, `cpiIndex`, `wheelDiv`, `pollMs`, `bleIntervalMs`, `noSleep`, and password) are saved in ESP32 NVS (`Preferences`).

Run the prebuilt binary or rebuild from `pc-configurator/`:
```bash
cd pc-configurator
./build/bin/pc-configurator
# or rebuild:
wails build -tags webkit2_41
```
