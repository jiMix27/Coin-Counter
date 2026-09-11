# Hardware / Bill of Materials

## BOM

| # | Component | Qty | Notes |
|---|-----------|-----|-------|
| 1 | ESP32-WROOM-32 DevKit (DevKitC/DevKitV1, 30 or 38 pin) | 1 | Main controller |
| 2 | HW-201 IR obstacle/break-beam sensor module | 4 | One per sorted lane (New ₱1, Old ₱1, New ₱5, Old ₱5) |
| 3 | Universal coin-slot pulse acceptor/validator (e.g. CH-926, GB016, or equivalent multi-coin selector set to single-pulse mode) | 1 | ₱10 lane (old+new combined) |
| 4 | 1.3" I2C OLED display, SH1106 or SSD1306 controller, 128×64 | 1 | Address `0x3C` (default) |
| 5 | Mechanical coin sorter / chute (size-based, 5 outlets) | 1 | Off-the-shelf or custom 3D-printed; routes coins by diameter |
| 6 | Tactile push button (reset) | 1 | Normally-open, panel-mount or PCB |
| 7 | Pull-up resistor 10 kΩ | 1–2 | For acceptor pulse line if no onboard pull-up; for reset button if using input-only GPIO |
| 8 | Optocoupler (e.g. PC817) or resistor voltage divider | 1 | Level-shift acceptor pulse output down to 3.3V logic, if acceptor output swing exceeds 3.3V (see [06-circuit-wiring.md](06-circuit-wiring.md)) |
| 9 | 5V DC power supply (wall adapter or USB), ≥1A | 1 | Powers ESP32 5V rail; also powers coin acceptor if it is a 5V type (12V acceptors need a separate 12V supply — see below) |
| 10 | Decoupling capacitors 100 nF (×5) + 100 µF (×1) | — | Local decoupling at each sensor's VCC and at ESP32 5V input |
| 11 | Hookup wire, JST-XH or Dupont connectors | — | Sensor-to-MCU wiring |
| 12 | Enclosure | 1 | Houses MCU, wiring, sensors; sorter chute mounted above coin lanes |

## Component Notes

### HW-201 IR Sensor Module

- Typical operating voltage: **3.3V–5V** (module has an onboard LM393 comparator and
  IR LED/phototransistor pair; most HW-201 boards work fine at 3.3V, at the cost of
  slightly reduced detection range — acceptable here since the coin passes within a
  few mm of the beam).
- Output: **digital, push-pull**, active states vary by board — verify with a meter,
  but most break-beam wiring outputs **LOW when the beam is broken** (object present)
  and HIGH (idle) otherwise. This document assumes **active-LOW**; confirm and flip
  the `FALLING`/`RISING` interrupt edge in firmware if your specific boards differ.
- 3-pin header: VCC, GND, OUT (D0). Some variants also break out `A0` (analog) — unused
  here.
- **Recommendation:** power all 4 HW-201 modules from the ESP32's 3.3V rail to keep
  the OUT signal natively within ESP32-safe logic levels and avoid needing level
  shifters on 4 channels.

### Universal Coin-Slot Pulse Acceptor

- Many off-the-shelf multi-coin acceptors (vending-machine class) run their coin-sensing
  electronics at **12V DC** and the pulse OUTPUT is an **open-collector transistor**
  pulled to the acceptor's own logic supply (often 5V or 12V) when idle, pulsing LOW per
  accepted coin.
- **Do not** wire this output directly to an ESP32 GPIO if its idle-high level exceeds
  3.3V — use either:
  - a 2-resistor voltage divider sized for the acceptor's actual output swing, or
  - an optocoupler (PC817) stage for full galvanic isolation (recommended, since coin
    acceptors are electrically noisy — motor-driven coin-rejection mechanisms and
    solenoids share this supply).
- See [06-circuit-wiring.md](06-circuit-wiring.md) for the exact wiring.
- Configure the acceptor's DIP switches (if present) for **₱10, single-pulse-per-coin**
  output. Confirm with a scope/logic analyzer during
  [calibration](09-calibration-testing.md) — do not assume the datasheet default.

### 1.3" I2C OLED

- Controller: SH1106 (128×64, note: SH1106 has a 132×64 internal buffer with the
  visible 128×64 window offset by 2px — the display library/driver must be told which
  controller it is, SSD1306 and SH1106 are **not** drop-in identical despite the same
  visible resolution) or SSD1306. **Read the label on the back of your specific
  module** or test with an I2C scanner + both driver options before finalizing
  firmware — this is the single most common "the picture is garbled/shifted" bug in
  these display modules.
- I2C address: `0x3C` (occasionally `0x3D` — confirm via I2C scanner sketch).
- Operates natively at 3.3V logic — no level shifting needed against the ESP32.

### Power Domains

| Rail | Used by | Source |
|------|---------|--------|
| 5V | ESP32 VIN, HW-201 (optional, see above) | Main DC supply / USB |
| 3.3V | ESP32 onboard regulator output, HW-201 (recommended), OLED | ESP32 3V3 pin (bufferered by onboard AMS1117 or similar — do not draw more than ~500 mA total from it) |
| 12V (if applicable) | Coin acceptor motor/solenoid + sensing electronics | Separate 12V supply, **isolated** from ESP32 logic via optocoupler |

If the chosen coin acceptor is a 5V-only, low-current electronic type (no motorized
rejection), it may share the 5V rail directly with the ESP32; if it's a mechanical/
motorized 12V validator, keep it on its own 12V supply and only bring the isolated
pulse signal across to the ESP32.
