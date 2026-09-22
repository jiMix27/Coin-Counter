# Hardware / Bill of Materials

## BOM

| # | Component | Qty | Notes |
|---|-----------|-----|-------|
| 1 | ESP32-WROOM-32 DevKit (DevKitC/DevKitV1, 30 or 38 pin) | 1 | Main controller |
| 2 | HW-201 IR obstacle/break-beam sensor module | 4 | One per sorted lane (New ₱1, Old ₱1, New ₱5, Old ₱5) |
| 3 | Universal coin-slot pulse acceptor/validator (e.g. CH-926, GB016, or equivalent multi-coin selector set to single-pulse mode) | 1 | ₱10 lane (old+new combined) |
| 4 | 0.91" I2C OLED display, SSD1306 controller, 128×32 | 1 | Address `0x3C` (default) |
| 5 | Mechanical coin sorter / chute (size-based, 5 outlets) | 1 | Off-the-shelf or custom 3D-printed; routes coins by diameter |
| 6 | Tactile push button (reset) | 1 | Normally-open, panel-mount or PCB |
| 7 | Pull-up resistor 10 kΩ | 1–2 | For acceptor pulse line if no onboard pull-up; for reset button if using input-only GPIO |
| 8 | Optocoupler (e.g. PC817) or resistor voltage divider | 1 | Level-shift acceptor pulse output down to 3.3V logic, if acceptor output swing exceeds 3.3V (see [06-circuit-wiring.md](06-circuit-wiring.md)) |
| 9 | 5V DC power supply (wall adapter or USB), ≥1A | 1 | Powers ESP32 5V rail; also powers coin acceptor if it is a 5V type (12V acceptors need a separate 12V supply — see below) |
| 10 | Decoupling capacitors 100 nF (×5) + 100 µF (×1) | — | Local decoupling at each sensor's VCC and at ESP32 5V input |
| 11 | Hookup wire, JST-XH or Dupont connectors | — | Sensor-to-MCU wiring |
| 12 | Enclosure | 1 | Houses MCU, wiring, sensors; sorter chute mounted above coin lanes. **Must physically separate the mains (220V) section from the low-voltage section** — see [12-mains-electrical-safety.md](12-mains-electrical-safety.md) |
| 13 | 220V AC hopper motor | 1 | User-supplied; feeds coins into the sorter. Confirm actual current draw (nameplate) before sizing the relay/fuse below |
| 14 | Mains-rated relay module, opto-isolated control input, contacts rated ≥10A @ 250V AC | 1 | Switches the hopper motor. **Do not use a low-voltage signal relay rated only for DC/low-voltage loads** — verify the AC contact rating on the datasheet, not just "5V relay module" marketing copy |
| 15 | Inline fuse + fuse holder, sized to the motor's rated current (see datasheet/nameplate) | 1 | Mains-side over-current protection, wired in series with the motor's live conductor |
| 16 | MOV or RC snubber across motor terminals | 1 | Suppresses inductive switching spikes from the motor coil back onto the relay contacts (extends relay life, reduces EMI) |
| 17 | Tactile push button (Start/Stop) | 1 | Normally-open, panel-mount or PCB; separate from the reset button |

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

### 0.91" I2C OLED

- Controller: **SSD1306, 128×32**. The 0.91" form factor is SSD1306 in practice —
  SH1106 is a 132×64 controller used on the 1.3" modules, so it does not appear here.
  The U8g2 constructor is `U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C`; a mismatched
  geometry renders as stretched, vertically doubled, or half-height text.
- I2C address: `0x3C` (occasionally `0x3D` — confirm via I2C scanner sketch).
- Operates natively at 3.3V logic — no level shifting needed against the ESP32.

> **This panel is 32 px tall, which is the binding constraint on the display design.**
> Five labelled counts plus a prominent total cannot be legible at once in that space.
> The firmware therefore keeps the grand total permanently on the bottom row in a large
> font and rotates the five per-channel counts through the top row, one clearly
> labelled at a time (~1.8 s each) — see
> [07-firmware-design.md](07-firmware-design.md#display-manager). FR-6 is still met
> (every per-denomination count is displayed), and the admin panel shows all five
> simultaneously for anyone who needs them side by side.
>
> A 1.3" 128×64 module is a drop-in upgrade if you later want all five counts static
> and on screen at once: same address, same wiring, same 3.3V — only the U8g2
> constructor and `updateDisplay()`'s layout change.

#### 220V AC Hopper Motor + Relay

⚠️ **Read [12-mains-electrical-safety.md](12-mains-electrical-safety.md) in full before
sourcing or wiring this section — it covers isolation, clearances, and the specific
failure modes that make mains wiring different from every other component in this
BOM.**

- The relay module's **control side** (coil, LED, opto-isolator input) runs on the
  ESP32's 3.3V/5V logic and is driven by GPIO16 (see
  [05-pin-mapping.md](05-pin-mapping.md)).
- The relay module's **contact side** (the actual switch) carries 220V AC straight to
  the motor — this side has **zero electrical connection** to the ESP32 or its logic
  ground; that separation is the entire point of using a relay instead of a transistor.
- Confirm the motor's nameplate current draw and pick a fuse rated slightly above the
  motor's running current but below the relay's contact rating.

## Power Domains

| Rail | Used by | Source |
|------|---------|--------|
| 5V | ESP32 VIN, HW-201 (optional, see above), relay module coil (if 5V type) | Main DC supply / USB |
| 3.3V | ESP32 onboard regulator output, HW-201 (recommended), OLED | ESP32 3V3 pin (bufferered by onboard AMS1117 or similar — do not draw more than ~500 mA total from it) |
| 12V (if applicable) | Coin acceptor motor/solenoid + sensing electronics | Separate 12V supply, **isolated** from ESP32 logic via optocoupler |
| 220V AC | Hopper motor only | Mains supply, switched through the relay's contact side, **fully isolated** from every other rail in this table |

If the chosen coin acceptor is a 5V-only, low-current electronic type (no motorized
rejection), it may share the 5V rail directly with the ESP32; if it's a mechanical/
motorized 12V validator, keep it on its own 12V supply and only bring the isolated
pulse signal across to the ESP32. The 220V rail never mixes with any of the others —
it exists solely on the far side of the relay's contacts.
