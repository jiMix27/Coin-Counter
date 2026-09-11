# Coin-Counter

ESP32-based embedded coin counting machine for Philippine peso coins, with a
1.3" I2C OLED display for real-time count/total feedback.

- 5 coins are 5 sensor channels: New ₱1, Old ₱1, New ₱5, Old ₱5 detected via 4×
  HW-201 IR break-beam sensors (one dedicated lane each), and ₱10 (old+new,
  undistinguished) detected via a universal coin-slot pulse acceptor.
- Board: ESP32-WROOM-32 DevKit.
- Scope: count + display only (no dispensing, no persistence, no connectivity —
  see [docs/01-project-overview.md](docs/01-project-overview.md) for rationale and
  future extension points).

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

Start with the [project overview](docs/01-project-overview.md) if this is your first
time reading this repo.
