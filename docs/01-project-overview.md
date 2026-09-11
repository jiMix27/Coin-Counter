# Project Overview — ESP32 Coin Counter

## Purpose

A standalone embedded coin-counting machine that physically sorts Philippine peso coins
into dedicated lanes, detects and counts each denomination/variant electronically, and
displays a running count and total value on a 1.3" I2C OLED display.

## Supported Coins

| # | Coin | Denomination | Detection Method |
|---|------|---------------|-------------------|
| 1 | New ₱1 (BSP 2018 "New Generation Currency" series) | ₱1 | HW-201 IR break-beam, dedicated lane |
| 2 | Old ₱1 (pre-2018 series) | ₱1 | HW-201 IR break-beam, dedicated lane |
| 3 | New ₱5 | ₱5 | HW-201 IR break-beam, dedicated lane |
| 4 | Old ₱5 | ₱5 | HW-201 IR break-beam, dedicated lane |
| 5 | ₱10 (Old + New, undistinguished) | ₱10 | Universal coin-slot pulse acceptor, shared lane |

Coins 1–4 are physically pre-sorted by a mechanical coin sorter (size/diameter-based
chute) into four separate lanes, each lane monitored by one HW-201 infrared
obstacle/break-beam sensor. The ₱10 coin (old and new mint share the same diameter/
thickness closely enough that they are not separated) passes through a fifth,
independent lane fitted with a universal pulse-output coin acceptor/validator, which
outputs one electrical pulse per accepted coin.

## Core Behavior

1. A coin drops into the mechanical sorter and is routed to one of 5 physical lanes.
2. The lane's sensor fires an event (IR beam break, or acceptor pulse).
3. Firmware debounces the event, identifies which channel triggered, increments that
   channel's coin count, and multiplies by the channel's fixed denomination value.
4. The running per-denomination counts and grand total (in PHP) are re-rendered on the
   OLED display.

## Explicit Non-Goals (current scope)

- No coin dispensing / change-making / hopper actuation.
- No network connectivity (WiFi/BLE) or remote logging.
- No persistence across power loss — totals reset to zero on boot/reset.
  (See [09-calibration-testing.md](09-calibration-testing.md) for how to verify this
  is acceptable for the intended use case; persistence can be added later via NVS,
  see "Future Extensions" in [03-system-architecture.md](03-system-architecture.md).)

## Target Hardware Platform

- **MCU:** ESP32-WROOM-32 DevKit (DevKitC/DevKitV1 30- or 38-pin form factor)
- **Display:** 1.3" I2C OLED (SH1106 or SSD1306 controller, 128×64, address `0x3C`)
- **Coin sensors:** 4× HW-201 IR obstacle/break-beam module + 1× universal coin-slot
  pulse acceptor (e.g. CH-926/GB016-class validator)
- **Power:** 5V USB or DC barrel jack → onboard ESP32 5V regulator (3.3V logic rail)

## Document Map

| Doc | Contents |
|-----|----------|
| [02-requirements.md](02-requirements.md) | Functional & non-functional requirements |
| [03-system-architecture.md](03-system-architecture.md) | Block diagram, module responsibilities, data flow |
| [04-hardware-bom.md](04-hardware-bom.md) | Bill of materials, component specs |
| [05-pin-mapping.md](05-pin-mapping.md) | Full ESP32 GPIO pinout table |
| [06-circuit-wiring.md](06-circuit-wiring.md) | Wiring diagrams, power domains, level shifting |
| [07-firmware-design.md](07-firmware-design.md) | Software architecture, ISR design, state machine |
| [08-flow-diagrams.md](08-flow-diagrams.md) | Boot, detection, and display update flowcharts |
| [09-calibration-testing.md](09-calibration-testing.md) | Debounce tuning, sensor calibration, test plan |
| [10-mechanical-sorter.md](10-mechanical-sorter.md) | Coin sorter lane/chute mechanical notes |
