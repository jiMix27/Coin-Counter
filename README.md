# Coin-Counter

ESP32-based embedded coin counting machine for Philippine peso coins, with a
0.91" I2C OLED display (SSD1306, 128×32) for real-time count/total feedback.

- 5 coins are 5 sensor channels: New ₱1, Old ₱1, New ₱5, Old ₱5 detected via 4×
  HW-201 IR break-beam sensors (one dedicated lane each), and ₱10 (old+new,
  undistinguished) detected via a universal coin-slot pulse acceptor.
- Board: ESP32-WROOM-32 DevKit.
- Also includes: a WiFi Access Point admin panel (view live counts, edit multipliers,
  configure auto-stop), and a relay-controlled 220V AC hopper motor with an
  auto-stop safety that pauses feeding once a denomination group hits a configurable
  piece-count threshold. See [docs/01-project-overview.md](docs/01-project-overview.md)
  for full scope and rationale.
- ⚠️ This build involves 220V AC mains wiring for the hopper motor — read
  [docs/12-mains-electrical-safety.md](docs/12-mains-electrical-safety.md) before
  wiring that section.

## Documentation

| Doc | Contents |
|-----|----------|
| [docs/01-project-overview.md](docs/01-project-overview.md) | What this is, coin/sensor mapping, scope |
| [docs/02-requirements.md](docs/02-requirements.md) | Functional & non-functional requirements |
| [docs/03-system-architecture.md](docs/03-system-architecture.md) | Block diagram, module responsibilities, data flow |
| [docs/04-hardware-bom.md](docs/04-hardware-bom.md) | Bill of materials, component specs, power domains |
| [docs/05-pin-mapping.md](docs/05-pin-mapping.md) | Full ESP32 GPIO pinout table |
| [docs/06-circuit-wiring.md](docs/06-circuit-wiring.md) | Wiring diagrams, level shifting, isolation |
| [docs/07-firmware-design.md](docs/07-firmware-design.md) | Software architecture, ISR design, code structure |
| [docs/08-flow-diagrams.md](docs/08-flow-diagrams.md) | Boot, detection, and display update flowcharts |
| [docs/09-calibration-testing.md](docs/09-calibration-testing.md) | Sensor calibration and test plan |
| [docs/10-mechanical-sorter.md](docs/10-mechanical-sorter.md) | Coin sorter/chute mechanical notes |
| [docs/11-admin-panel.md](docs/11-admin-panel.md) | WiFi AP web admin panel: pages, API, persisted settings |
| [docs/12-mains-electrical-safety.md](docs/12-mains-electrical-safety.md) | ⚠️ 220V hopper motor relay wiring — read before touching mains wiring |

Start with the [project overview](docs/01-project-overview.md) if this is your first
time reading this repo.

## Firmware

`firmware/coin-counter/coin-counter.ino` — a single Arduino sketch implementing
[docs/07-firmware-design.md](docs/07-firmware-design.md) against the pin assignments in
[docs/05-pin-mapping.md](docs/05-pin-mapping.md).

```bash
arduino-cli lib install U8g2 ArduinoJson
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/coin-counter
arduino-cli upload  --fqbn esp32:esp32:esp32 -p COM3 firmware/coin-counter
```

After any edit to the sketch or to a doc, re-run the consistency check:

```bash
node .claude/hooks/check-pin-consistency.mjs --all
```

One thing to set before deployment: **`AP_PASSWORD`** — it is the only access control on
a panel that can start a 220V motor (NFR-10).
