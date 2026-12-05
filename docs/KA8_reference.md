# KA8 / PAW3204 Optical Mouse Sensor Reference (Verified Against KA9)

> **Background:** The **KA8** (Shenzhen Fuman Electronics) is functionally compatible with the **PixArt PAW3204 / PAW3204DB** 2-wire optical mouse sensor architecture. Hardware probing of the **KA9** in this project confirmed identical `Product_ID1` (`0x30`), `Product_ID2` (`0xD1`), `Operation_Mode` (`0xB8`), and motion registers.

---

## 1. Electrical & Pinout Summary (8-Pin Optical DIP)

| Pin | KA8 / PAW3204 Name | Direction | Observed KA9 Node | Notes |
| :-: | :--- | :--- | :--- | :--- |
| **1** | `RST / QB / PD` | Input | — | Config/reset/power-down (board-dependent) |
| **2** | `MOTSWK` | Output | — | Active-low motion wake-up output (or GND) |
| **3** | `SDIO` | Bi-dir I/O | `0.01 V` (idle) | Bidirectional serial data (`GPIO 19`) |
| **4** | `SCLK` | Input | `0.00 V` (idle) | Serial clock input (`GPIO 18`) |
| **5** | `LED` | Output | — | IR/visible LED drive (keep original circuit) |
| **6** | `VSS` / `GND` | Power | `0.00 V` | Common ground |
| **7** | `VDD` | Power | `2.90 V` (battery) | Main supply (`1.73–1.87 V` low-V mode, or `2.5–2.9 V` internal reg mode, up to `~3.2 V` max) |
| **8** | `VDDA` | Power / Cap | `2.08 V` (10 µF to GND) | Internal analog regulator output (`~1.8–2.1 V`); **keep capacitor, do NOT tie to 3.3 V** |

### Voltage & Bus Isolation Notes
- Mouse battery rail measured **2.90 V** (`VDD`) with an internal analog rail at **2.08 V** (`VDDA`).
- ESP32 GPIOs operate at **3.3 V**:
  - Do **not** drive `SDIO`/`SCLK` when the sensor is unpowered (`VDD = 0 V`), to avoid back-powering through ESD diodes.
  - Remove or isolate the original mouse controller IC on Pins 3 & 4 before driving `SCLK`/`SDIO` from the ESP32.
  - Optional `330 Ω – 1 kΩ` series resistors on `SCLK`/`SDIO` limit clamp current between `3.3 V` ESP32 logic and `2.9 V` sensor logic.

---

## 2. 2-Wire Synchronous Serial Protocol (KA8 / PAW3204)

- **Clock polarity (`SCLK`):** Idles **HIGH** (max 10 MHz; firmware uses `4 µs` half-period ≈ `125 kHz`).
- **Edges:**
  - Data is **shifted/changed** on the **falling** edge of `SCLK`.
  - Data is **sampled** on the **rising** edge of `SCLK`.
- **Bit order:** MSB first (8 bits per byte).
- **Resync timing:**
  - `tRESYNC`: minimum `1 µs` `LOW` → `HIGH` transition on `SCLK` (firmware uses `10 µs` LOW).
  - `tSIWTT` (Serial Interface Watchdog Timer Timeout): `1.7 ms – 320 ms` depending on power/sleep mode (firmware holds `SCLK` HIGH for `400 ms` on init/resync).
  - `tHOLD`: `3 µs` minimum data hold time during read.

### Read Transaction (16 SCLK cycles)
1. **Address phase (8 bits, Master -> Sensor):**
   - `MSB = 0` (Read), followed by 7-bit register address `[A6:A0]`.
   - Master drives `SDIO` as `OUTPUT`, changes bit on `SCLK` falling edge, sensor samples on `SCLK` rising edge.
2. **Turnaround & Data phase (8 bits, Sensor -> Master):**
   - Master switches `SDIO` to `INPUT` (Hi-Z) and waits `4 µs`.
   - For each of the next 8 `SCLK` cycles: pull `SCLK` LOW (sensor drives bit), wait `4 µs`, raise `SCLK` HIGH and sample `SDIO`.
   - Wait `>= 250 ns` (`tSRR`, firmware waits `4 µs`) before the next read.

### Write Transaction (16 SCLK cycles)
1. **Address phase (8 bits, Master -> Sensor):**
   - `MSB = 1` (Write), followed by 7-bit register address `[A6:A0]` (`0x80 | addr`).
2. **Data phase (8 bits, Master -> Sensor):**
   - Master keeps `SDIO` as `OUTPUT` and clocks out 8 data bits MSB first.
3. **Write-to-Read turnaround (`tSWR`):** Wait `>= 100 µs` (firmware waits `120 µs`) after a write before issuing a read.

---

## 3. PAW3204 / KA8 Register Map (Verified Subset on KA9)

| Addr | Name | R/W | PAW3204 Default | Observed on KA9 | Description / Bit Fields |
| :-: | :--- | :-: | :---: | :---: | :--- |
| `0x00` | `Product_ID1` | R | `0x30` | `0x30` | Product identifier upper byte |
| `0x01` | `Product_ID2` | R | `0xDx` | `0xD1` | Product version / lower ID byte |
| `0x02` | `Motion_Status` | R | — | `0x02` / `0x82` | Bit 7 (`0x80`): Motion flag (`MOT`); Bit 4: `DYOVF`; Bit 3: `DXOVF`; Bits `[2:0]`: active `CPI[2:0]` |
| `0x03` | `Delta_X` | R | — | signed `int8` | X displacement (8-bit 2's complement); read `0x02` first to latch |
| `0x04` | `Delta_Y` | R | — | signed `int8` | Y displacement (8-bit 2's complement) |
| `0x05` | `Operation_Mode` | R/W | `0xB8` | `0xB8` → `0xA8` | Sleep/power control (`Operation_Mode[4:0]`: `0xxxx` disables sleep, `10xxx` Sleep1, `11xxx` Sleep1+Sleep2) |
| `0x06` | `Configuration` | R/W | `0x02` | `0x02` | Bit 7: Reset; Bit 6: `MotSwk`; Bit 3: `PD_enh`; Bits `[2:0]`: `CPI[2:0]` (`0`=400, `1`=500, `2`=600, `3`=800, `4`=1000, `5`=1200, `6`=1600) |
| `0x07` | `Image_Quality` | R | — | `0x00` / `0x40`–`0xE0` | Surface quality (`SQUAL`) metric |
| `0x08` | `Operation_State` | R | — | `0x00` / `0x01` | Internal DSP/power state |
| `0x09` | `Write_Protect` | R/W | `0x00` | `0x00` | Write `0x5A` to unlock extended registers `0x0A..0x7F` |
| `0x0A` | `Sleep1_Setting` | R/W | `0x70` | `0xA0` / `0xE0` | Sleep1 timing/frame-rate setting |
| `0x0B` | `Enter_Time` | R/W | `0x10` | `0x08` | Idle timeout before entering sleep |
