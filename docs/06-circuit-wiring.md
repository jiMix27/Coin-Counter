# Circuit Wiring & Level Shifting

## 1. HW-201 Sensor Wiring (×4, identical pattern)

```
                 3.3V ─────────────┬───────────────┐
                                    │               │
                                  [HW-201]        100nF
                                  VCC  OUT ────────┼──── GPIO2x (input, internal pull-up)
                                  GND               │
                                    │               │
                 GND ───────────────┴───────────────┘
```

- VCC → ESP32 **3.3V** rail (see rationale in [04-hardware-bom.md](04-hardware-bom.md)).
- GND → common ground with ESP32.
- OUT → directly to the assigned GPIO (GPIO27 / 26 / 25 / 33). No level shifting
  needed since the sensor is powered from 3.3V.
- Add a 100 nF ceramic decoupling capacitor across VCC/GND at each sensor if wiring
  runs are longer than ~15 cm, to suppress IR-LED switching noise coupling onto the
  digital output.
- Enable the ESP32's internal pull-up on each GPIO in firmware
  (`pinMode(pin, INPUT_PULLUP)`); harmless with a push-pull driver, and protects
  against a momentarily disconnected sensor being read as a false LOW.

## 2. Universal Coin-Slot Pulse Acceptor Wiring (×1)

This is the wiring stage that needs the most care, because acceptor pulse outputs are
commonly open-collector against a supply that may exceed 3.3V.

### Option A — Optocoupler isolation (recommended)

```
 Acceptor PULSE OUT ──[1kΩ]──┤ PC817 anode
                              │ PC817 cathode ── Acceptor GND
                                       │
                       (opto emitter side, on acceptor's own supply domain)
                       ─ ─ ─ ─ ─ ─ ─ ─ ─ (isolation barrier) ─ ─ ─ ─ ─ ─ ─ ─ ─
                       (opto collector side, on ESP32 3.3V domain)
        ESP32 3.3V ──[10kΩ pull-up]── PC817 collector ── GPIO32
                                       PC817 emitter ── ESP32 GND
```

- The acceptor's coin-sense pulse (whatever its native voltage — 5V or 12V) drives
  current through a series resistor into the optocoupler LED side.
- The **phototransistor side lives entirely in the ESP32's 3.3V/GND domain** — no
  direct electrical connection between the acceptor's supply and the ESP32.
- Resulting GPIO32 signal: idle HIGH (pulled up to 3.3V), pulses LOW while the
  acceptor's internal transistor conducts (i.e., **active-LOW**, same convention as
  the HW-201 channels — keeps ISR edge polarity consistent across all 5 channels).
- Size the series resistor into the opto LED for ~10–15 mA at the acceptor's pulse
  voltage (e.g. for a 12V pulse: `(12V - 1.2V) / 15mA ≈ 720Ω`; use 1 kΩ if unsure, then
  verify pulse amplitude at GPIO32 during calibration).

### Option B — Resistor voltage divider (only if acceptor output is confirmed ≤ 5V and low-current)

```
 Acceptor PULSE OUT ──[R1]──┬── GPIO32 (with internal pull-up also enabled)
                             │
                           [R2]
                             │
                            GND
```

- For a 5V idle-high open-collector output down to ~3.3V: R1 = 3.3kΩ, R2 = 10kΩ gives
  ≈3.6V at the divider — safely within ESP32's 3.3V-tolerant-to-~3.6V absolute max, but
  **prefer Option A** for any acceptor whose output isn't confirmed in writing to be
  5V/low-current, since misjudging this risks damaging the GPIO.

### DIP Switch Configuration

Before wiring the signal into logic, configure the acceptor for:
- Coin type: ₱10 only (via its coin-diameter/thickness gauge or DIP-selectable
  denomination table, per acceptor datasheet).
- Pulse mode: **1 pulse per accepted coin** (not "N pulses = value", which some
  vending-style acceptors default to). Verify on an oscilloscope/logic analyzer during
  [calibration](09-calibration-testing.md) — don't trust the silkscreen/DIP legend
  alone.

## 3. OLED Wiring

```
        ESP32 3.3V ── VCC   (0.91" I2C OLED)
        ESP32 GND  ── GND
        ESP32 GPIO21 (SDA) ── SDA
        ESP32 GPIO22 (SCL) ── SCL
```

- Most 0.91" I2C OLED breakout boards already include I2C pull-up resistors (typically
  2.2 kΩ–4.7 kΩ) on SDA/SCL — **do not add a second set** of external pull-ups unless
  you've confirmed the board has none; stacking pull-ups from multiple boards on the
  same bus over-strengthens the pull-up and can distort rise times at higher I2C
  clock speeds.
- Bus speed: 400 kHz (`Wire.setClock(400000)`) is safe for short (<20 cm) wiring runs
  to a single OLED; drop to 100 kHz if you see garbled frames.

## 4. Relay / Hopper Motor Wiring

⚠️ **This is mains voltage (220V AC). Read
[12-mains-electrical-safety.md](12-mains-electrical-safety.md) in full before doing
any of this wiring.** The summary below is not a substitute for that document.

```
   LOW-VOLTAGE SIDE (ESP32 domain)          ┃  MAINS SIDE (220V AC domain)
                                             ┃
   ESP32 3.3V/5V ── Relay module VCC         ┃
   ESP32 GND     ── Relay module GND         ┃
   ESP32 GPIO16  ── Relay module IN (signal) ┃
                                             ┃
                     Relay module            ┃   220V Line ──┬── Relay COM
                     (opto-isolated          ┃                │
                      control input)         ┃          Relay NO ── Motor (Line in)
                                             ┃                │
                                             ┃          [Fuse, sized to motor rating]
                                             ┃                │
                                             ┃   220V Neutral ──── Motor (Neutral in)
                                             ┃                │
                                             ┃   [MOV/snubber across Motor terminals]
```

- GPIO16 drives the relay module's control input. Most common relay modules are
  **active-LOW** (module conducts when the input is pulled to GND) — verify against
  your specific module's datasheet/silkscreen and set the firmware's `startMotor()` /
  `stopMotor()` polarity to match (see [07-firmware-design.md](07-firmware-design.md)).
- The relay's **NO (normally-open) contact** is used so the motor is off by default if
  the ESP32 loses power or resets — the motor only runs while the relay is actively
  commanded on. Do **not** wire to the NC (normally-closed) contact for this
  application; that would leave the motor running by default on any ESP32 fault.
- The fuse goes in series with the motor's **live/line** conductor, between the relay's
  NO contact and the motor — this protects against a motor winding fault or locked
  rotor drawing excess current.
- The MOV/snubber goes directly across the motor's own terminals (as close to the
  motor as practical), not across the relay contacts — it suppresses the inductive
  voltage spike generated by the motor winding itself at the moment the relay opens.

## 5. Start/Stop Button Wiring

```
        3.3V ──[internal pull-up]──┬── GPIO4
                                    │
                                 [Button]
                                    │
                                   GND
```

- Same pattern as the reset button, but on GPIO4 (which has an internal pull-up, so no
  external resistor is required here — enable it in firmware with
  `INPUT_PULLUP`).
- Firmware treats this as a **toggle**: while stopped, a press starts the motor; while
  running, a press stops it. This button always works, independent of auto-stop state
  — it's the same relay command path the web panel's Start/Stop button uses.

## 6. Reset Button Wiring

```
        3.3V ──[10kΩ]──┬── GPIO34
                        │
                     [Button]
                        │
                       GND
```

- GPIO34 is input-only with no internal pull resistor — the external 10 kΩ pull-up is
  mandatory, not optional.
- Button pulls the line LOW when pressed → firmware treats a debounced FALLING edge
  as "reset requested."

## 7. Power / Ground Topology

- Single-point ground: all sensor GNDs, the OLED GND, the optocoupler's ESP32-side
  GND, and the ESP32 GND should tie back to one common ground point/plane, not
  daisy-chained through long wires, to avoid ground-loop noise affecting the
  comparator-based HW-201 outputs.
- If the coin acceptor requires its own 12V supply, that supply's ground is
  **isolated** from the ESP32 ground by the optocoupler in section 2 — do NOT also tie
  the two ground domains together elsewhere (e.g. through a shared enclosure chassis
  ground), or the isolation is defeated.
- The 220V mains ground/earth (motor chassis, if metal) is a **third, separate**
  domain from both the ESP32 logic ground and any low-voltage acceptor ground — it
  should bond to building/mains earth per your local electrical code, never to the
  ESP32's GND plane. See [12-mains-electrical-safety.md](12-mains-electrical-safety.md).
