# Project Overview — ESP32 Coin Counter

## Purpose

A standalone embedded coin-counting machine that physically sorts Philippine peso coins
into dedicated lanes, detects and counts each denomination/variant electronically, and
displays a running count and total value on a 0.91" I2C OLED display.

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
   OLED display **and** on the WiFi admin web page.
5. A **hopper motor** (220V AC, feeding coins into the sorter) is switched on/off by a
   relay, controlled either by a physical Start/Stop button or the web panel.
6. If **auto-stop** is enabled, the firmware watches combined per-denomination totals
   (₱1 group = New+Old ₱1 combined, ₱5 group = New+Old ₱5 combined, ₱10 group) against
   configurable piece-count thresholds (default 100 pcs each) and automatically opens
   the relay (stops the motor) the moment any group hits its threshold. Pressing
   Start again simply resumes feeding — counts are never touched by auto-stop.

## Admin Panel (WiFi Access Point)

The ESP32 runs an **always-on WiFi Access Point** (its own network, no router needed)
hosting a small web page. Connecting to it (WPA2-protected) lets a phone/laptop:

- View the same live counts/total as the OLED (refreshes ~1×/second).
- Edit each channel's PHP multiplier value (persisted to flash, survives reboot).
- Enable/disable auto-stop and edit its per-value-group piece-count thresholds
  (persisted to flash).
- Start/Stop the hopper motor remotely (mirrors the physical button).

Full spec: [11-admin-panel.md](11-admin-panel.md).

## Explicit Non-Goals (current scope)

- No coin **dispensing** / change-making — the hopper motor only *feeds* coins into
  the sorter for counting; it does not pay anything out.
- No history/logging of past sessions — only the current live counts are ever tracked;
  nothing is written to a database or timestamped log.
- No internet connectivity — the AP is a closed local network the ESP32 hosts itself;
  it is not bridged to the internet or any external server.

## Target Hardware Platform

- **MCU:** ESP32-WROOM-32 DevKit (DevKitC/DevKitV1 30- or 38-pin form factor)
- **Display:** 0.91" I2C OLED (SSD1306 controller, 128×32, address `0x3C`)
- **Coin sensors:** 4× HW-201 IR obstacle/break-beam module + 1× universal coin-slot
  pulse acceptor (e.g. CH-926/GB016-class validator)
- **Hopper motor:** 220V AC motor, switched via a mains-rated relay module —
  ⚠️ see [12-mains-electrical-safety.md](12-mains-electrical-safety.md) before wiring
  any of this, it is a genuine shock/fire hazard if done wrong.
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
| [11-admin-panel.md](11-admin-panel.md) | WiFi AP web admin panel: pages, API, persisted settings |
| [12-mains-electrical-safety.md](12-mains-electrical-safety.md) | ⚠️ 220V hopper motor relay wiring — read before touching mains wiring |
