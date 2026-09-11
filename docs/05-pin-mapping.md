# Pin Mapping — ESP32-WROOM-32 DevKit

## GPIO Selection Rules Applied

The following ESP32 pin classes were deliberately avoided for sensor/button inputs:

- **Strapping pins** (GPIO0, GPIO2, GPIO5, GPIO12, GPIO15) — affect boot mode; a
  sensor holding one of these LOW/HIGH at power-up can prevent boot or flashing.
- **Input-only pins** (GPIO34, 35, 36, 39) have **no internal pull-up/pull-down** —
  usable, but only for signals that already have a defined idle state (push-pull
  outputs, or externally pulled lines).
- **UART0 pins** (GPIO1 TX0, GPIO3 RX0) reserved for USB/serial programming & debug
  logging — not used for I/O.
- **I2C pins** (GPIO21 SDA, GPIO22 SCL) reserved for the OLED — standard ESP32 DevKit
  default I2C pins, avoids needing `Wire.setPins()`.

## Pin Assignment Table

| Signal | GPIO | Direction | Pull | Interrupt Edge | Notes |
|--------|------|-----------|------|-----------------|-------|
| OLED SDA | GPIO21 | I2C data | — | — | Default ESP32 I2C SDA |
| OLED SCL | GPIO22 | I2C clock | — | — | Default ESP32 I2C SCL |
| Sensor 1 — New ₱1 (HW-201) | GPIO27 | Digital in | Internal pull-up enabled | FALLING | Push-pull output; internal pull-up harmless, guards against a disconnected wire floating |
| Sensor 2 — Old ₱1 (HW-201) | GPIO26 | Digital in | Internal pull-up enabled | FALLING | Same as above |
| Sensor 3 — New ₱5 (HW-201) | GPIO25 | Digital in | Internal pull-up enabled | FALLING | Same as above |
| Sensor 4 — Old ₱5 (HW-201) | GPIO33 | Digital in | Internal pull-up enabled | FALLING | Same as above |
| Sensor 5 — ₱10 pulse acceptor | GPIO32 | Digital in | Internal pull-up enabled (in addition to any external pull-up/optocoupler stage) | FALLING | Open-collector; see [06-circuit-wiring.md](06-circuit-wiring.md) for level-shift stage before this pin |
| Reset button | GPIO34 | Digital in | **External** pull-up required (input-only pin, no internal pull) | FALLING | Button to GND, 10 kΩ external pull-up to 3.3V |
| Status LED (optional, onboard) | GPIO2 | Digital out | — | — | Reused onboard DevKit LED; strapping pin is fine as an *output* used only after boot |
| *Reserved — future buzzer* | GPIO4 | Digital out | — | — | Not wired in current scope; reserved per [03-system-architecture.md](03-system-architecture.md#future-extensions) |
| *Reserved — future NVS save button* | GPIO35 | Digital in | External pull-up required | — | Not wired in current scope |

## Channel → Denomination Map

This table is the firmware's single source of truth (see
[07-firmware-design.md](07-firmware-design.md#channel-configuration-table)):

| Channel Index | Label | GPIO | Value (PHP) |
|---------------|-------|------|-------------|
| 0 | New ₱1 | 27 | 1 |
| 1 | Old ₱1 | 26 | 1 |
| 2 | New ₱5 | 25 | 5 |
| 3 | Old ₱5 | 33 | 5 |
| 4 | ₱10 (Old+New) | 32 | 10 |

## Full ESP32 DevKit Pinout Reference (for wiring context)

```
                         ESP32-WROOM-32 DevKit (38-pin)
                         ┌──────────────────────────┐
                   EN ───┤1                       38├─── GPIO23
                  VP36 ──┤2                       37├─── GPIO22 (SCL → OLED)
                  VN39 ──┤3                       36├─── GPIO1 (TX0, reserved)
                GPIO34 ──┤4  (Reset button)       35├─── GPIO3 (RX0, reserved)
                GPIO35 ──┤5  (reserved: save)     34├─── GPIO21 (SDA → OLED)
                GPIO32 ──┤6  (Sensor5: P10)       33├─── GND
                GPIO33 ──┤7  (Sensor4: Old P5)    32├─── GPIO19
                GPIO25 ──┤8  (Sensor3: New P5)    31├─── GPIO18
                GPIO26 ──┤9  (Sensor2: Old P1)    30├─── GPIO5  (strap - unused)
                GPIO27 ──┤10 (Sensor1: New P1)    29├─── GPIO17
                GPIO14 ──┤11                      28├─── GPIO16
                GPIO12 ──┤12 (strap - unused)     27├─── GPIO4  (reserved: buzzer)
                  GND ───┤13                      26├─── GPIO0  (strap - unused)
                GPIO13 ──┤14                      25├─── GPIO2  (Status LED)
                  SHD  ──┤...                     ...
                  5V  ───┤                        ├─── 3V3
                  GND  ──┤                        ├─── GND
                         └──────────────────────────┘
```
*(Simplified — physical pin ordering varies slightly between DevKitC/DevKitV1 board
silkscreens; always confirm against your specific board's printed labels rather than
this ASCII diagram, which exists only to show relative grouping.)*

## Wire Color Convention (recommended, not required)

| Wire Color | Use |
|------------|-----|
| Red | +5V / +3.3V power |
| Black | GND |
| Yellow | Sensor 1 (New ₱1) signal |
| Green | Sensor 2 (Old ₱1) signal |
| Blue | Sensor 3 (New ₱5) signal |
| White | Sensor 4 (Old ₱5) signal |
| Orange | Sensor 5 (₱10 acceptor) signal |
| Purple | I2C SDA |
| Grey | I2C SCL |
