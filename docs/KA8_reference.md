# KA8 / PAW3204 Optical Mouse Sensor Reference (Starting Point for KA9)

> **Note:** The **KA8** (Shenzhen Fuman Electronics) is widely documented as functionally compatible with the **PixArt PAW3204 / PAW3204DB** 2-wire optical mouse sensor architecture. Use this as a starting point for probing the **KA9**, then verify the actual register IDs and behavior on hardware.

---

## 1. Electrical & Pinout Summary (8-Pin Optical DIP)

| Pin | KA8 / PAW3204 Name | Direction | Observed KA9 Node | Notes |
| :-: | :--- | :--- | :--- | :--- |
| **1** | `RST / QB / PD` | Input | — | Config/reset/power-down (board-dependent) |
| **2** | `MOTSWK` | Output | — | Active-low motion wake-up output (or GND) |
| **3** | `SDIO` | Bi-dir I/O | `0.01 V` (idle) | Bidirectional serial data |
| **4** | `SCLK` | Input | `0.00 V` (idle) | Serial clock input (driven by controller) |
| **5** | `LED` | Output | — | IR/visible LED drive (keep original circuit) |
| **6** | `VSS` / `GND` | Power | `0.00 V` | Common ground |
| **7** | `VDD` | Power | `2.90 V` (battery) | Main supply (`1.73–1.87 V` low-V mode, or `2.5–2.9 V` internal reg mode, up to `~3.2 V` max) |
| **8** | `VDDA` | Power / Cap | `2.08 V` (10 µF to GND) | Internal analog regulator output (`~1.8–2.1 V`); **keep capacitor, do NOT tie to 3.3 V** |

### Voltage Level Warning (ESP32 3.3 V vs Mouse 2.9 V)
- The LOLIN32 Lite uses **3.3 V** GPIO logic, while the mouse battery rail was measured at **2.90 V**.
- **Important:** Do **not** drive `SDIO` / `SCLK` directly if the mouse sensor is unpowered (`VDD = 0 V`) — driving 3.3 V into an unpowered chip back-powers it through ESD protection diodes.
- If the original mouse controller IC is still connected to Pins 3 & 4 and powered, both the ESP32 and the old controller could drive `SCLK`/`SDIO` simultaneously (**bus contention**). Keep the ESP32 pins in **Hi-Z (`INPUT`)** until you confirm whether the traces to the old controller are isolated or passive.
- For safer level matching with a 2.9 V `VDD` sensor, `330 Ω – 1 kΩ` series resistors on `SCLK` and `SDIO` (or a level shifter / powering `VDD` at a matched voltage if within spec) help limit current.

---

## 2. 2-Wire Synchronous Serial Protocol (KA8 / PAW3204)

- **Clock polarity (`SCLK`):** Idles **HIGH**.
- **Edges:**
  - Data is **shifted/changed** on the **falling** edge of `SCLK`.
  - Data is **sampled** on the **rising** edge of `SCLK`.
- **Bit order:** MSB first (8 bits per byte).
- **Resync (`tSIWTT`):** Leaving `SCLK` idle HIGH for longer than the serial watchdog timeout (typically `~1.7 ms – 320 ms`; `50 ms` or `350 ms` pause is safe during probing) resets the sensor's serial state machine.

### Read Transaction (16 SCLK cycles)
1. **Address phase (8 bits, Master -> Sensor):**
   - `MSB = 0` (Read), followed by 7-bit register address `[A6:A0]`.
   - Master drives `SDIO` as `OUTPUT`, changes bit on `SCLK` falling edge, sensor samples on `SCLK` rising edge.
2. **Turnaround & Data phase (8 bits, Sensor -> Master):**
   - After the 8th `SCLK` rising edge (or on the 8th falling edge before data clocks), master switches `SDIO` to `INPUT` (Hi-Z).
   - For each of the next 8 `SCLK` cycles: pull `SCLK` LOW (sensor drives bit), delay, raise `SCLK` HIGH and sample `SDIO`.

### Write Transaction (16 SCLK cycles)
1. **Address phase (8 bits, Master -> Sensor):**
   - `MSB = 1` (Write), followed by 7-bit register address `[A6:A0]` (`0x80 | addr`).
2. **Data phase (8 bits, Master -> Sensor):**
   - Master keeps `SDIO` as `OUTPUT` and clocks out 8 data bits MSB first.
3. **Write-to-Read turnaround (`tSWR`):** Wait `>= 100 µs` after a write before issuing a read.

---

## 3. Core PAW3204 / KA8 Register Map

| Addr | Name | R/W | Default | Description |
| :--- | :--- | :-: | :--- | :--- |
| `0x00` | `Product_ID1` | R | `0x30` | Product identifier upper bits |
| `0x01` | `Product_ID2` | R | `0xDx` | Product version / lower ID bits |
| `0x02` | `Motion_Status` | R | — | Bit 7 (`0x80`): `1` if motion occurred since last read; reading freezes `Delta_X`/`Delta_Y` |
| `0x03` | `Delta_X` | R | — | Signed 8-bit X displacement (two's complement) |
| `0x04` | `Delta_Y` | R | — | Signed 8-bit Y displacement (two's complement) |
| `0x05` | `Operation_Mode` | R/W | `0xB8` | Sleep / power-down / operation mode control |
| `0x06` | `Configuration` | R/W | `0x02` | Resolution (CPI) & sensor configuration |
