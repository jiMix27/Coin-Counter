# ⚠️ Mains (220V AC) Electrical Safety

The hopper motor in this design runs on 220V AC mains power. Every other component in
this project (ESP32, sensors, OLED, coin acceptor) is low-voltage (3.3V/5V/12V) and
will not seriously hurt you if you get the wiring wrong. **220V AC will.** This
document exists because that difference matters enough to call out on its own, not
buried inside the general wiring doc.

## Read this before you connect anything to mains

- **If you are not confident working with mains wiring, have a qualified
  electrician wire this section**, or at minimum have one review your work before
  first power-up. This document explains the *design intent* (isolation, fusing,
  suppression) so you can brief that person correctly — it is not a substitute for
  local electrical code compliance in your area, which you are responsible for
  meeting.
- **Always disconnect mains power at the source (unplug it / switch off the breaker)
  before touching any wiring in the motor/relay section.** Never wire, probe, or
  modify this section "live."
- **Never assume a relay is off just because the ESP32 looks off/reset.** If you must
  work on the mains side, physically disconnect it from the wall/breaker — don't rely
  on software state.

## Why a relay, and why isolation matters

The ESP32's GPIO pins operate at 3.3V and can safely source only a few milliamps —
they cannot switch a motor directly, and more importantly, must **never** be
electrically connected to 220V in any way (even briefly, even through a fault) or the
ESP32, and potentially anyone touching it, is at risk.

A relay solves this by using two completely separate circuits sharing only a magnetic
(or optical, in solid-state relay modules) link:

- **Control side:** a low-voltage coil or LED, driven by the ESP32's GPIO16 at 3.3V/5V.
  This is the only side the ESP32 ever touches.
- **Load side:** a mechanical switch contact (or an optically-triggered semiconductor
  switch, in a solid-state relay) that carries the 220V AC to the motor. This side has
  **no wire, trace, or component in common** with the control side.

This is what makes it safe for a hobbyist-level board to control mains equipment at
all — the isolation, not the GPIO, is what's protecting you and the ESP32.

## Required components and why

| Component | Why it's required |
|-----------|---------------------|
| Relay module rated ≥250V AC at the contact side, opto-isolated control input | The actual isolation barrier described above. Confirm the **AC contact rating** on the datasheet — many cheap "5V relay modules" sold for hobbyist projects are only rated for small resistive DC loads on the contact side; a motor is an inductive AC load and needs a contact rating with real margin above the motor's running current. |
| Inline fuse, sized to the motor's nameplate current | Protects against a locked rotor, winding short, or wiring fault drawing runaway current — without it, a fault could overheat the wiring or the relay contacts before anything else reacts. |
| MOV or RC snubber across the motor terminals | Motors are inductive loads — when the relay opens, the collapsing magnetic field in the motor winding generates a voltage spike that can exceed the relay contacts' rating and cause arcing/pitting (shortens relay life, and over time increases fire risk from a degraded contact). |
| Mains-rated wire and connectors on the 220V side | Low-voltage hookup wire (the thin Dupont/JST wire used elsewhere in this project) is not rated for mains current or insulation voltage — use appropriately rated cable for the motor's current draw. |
| Physical separation in the enclosure | Keep the 220V wiring/terminals physically separated from the ESP32/low-voltage section — enough clearance/creepage distance that a loose wire, moisture, or a dropped tool can't bridge the two domains. Many jurisdictions have specific minimum clearance requirements for mixed mains/low-voltage enclosures — check yours. |
| Earth/ground bonding (if motor has a metal chassis) | Bond the motor's chassis to mains earth per local code. This ground is a **separate domain** from the ESP32's logic ground — see [06-circuit-wiring.md](06-circuit-wiring.md#7-power--ground-topology) — never tie them together. |

## What NOT to do

- Do **not** wire the relay's load-side contacts anywhere near the ESP32's GND or
  3.3V rail, even "just to test."
- Do **not** substitute a transistor/MOSFET for the relay to switch mains directly —
  those have no built-in isolation and are not appropriate for switching AC mains from
  a 3.3V logic pin.
- Do **not** use the relay's NC (normally-closed) contact for this application — see
  [06-circuit-wiring.md](06-circuit-wiring.md#4-relay--hopper-motor-wiring) for why
  NO is required (fail-safe: motor off if the ESP32 loses power or resets).
- Do **not** skip the fuse "because the relay has its own rating" — the fuse protects
  the motor wiring and the relay itself from a fault condition the relay's normal
  switching rating doesn't cover.
- Do **not** leave the mains section of the enclosure accessible to casual
  touch — treat any panel covering 220V wiring the same way you'd treat the panel on a
  real appliance.

## Before first power-up checklist

1. Mains power disconnected at the source while you complete all wiring.
2. Visually verify: relay contact side wiring is completely separate from ESP32/logic
   wiring (no shared wire runs, no shared terminal blocks).
3. Fuse installed and correctly rated.
4. Snubber/MOV installed at the motor terminals.
5. All mains connections are in properly rated, fully insulated terminals/connectors —
   no exposed conductor.
6. Enclosure closed/covered over the mains section before applying power.
7. With the motor **disconnected**, apply mains power to the relay's load side only
   long enough to confirm the relay clicks on/off in sync with the Start/Stop button
   (per [09-calibration-testing.md](09-calibration-testing.md#8-relay--motor-test)),
   then de-power again before connecting the actual motor.
8. Only after all of the above, connect the motor and proceed with the full test in
   [09-calibration-testing.md](09-calibration-testing.md#8-relay--motor-test).
