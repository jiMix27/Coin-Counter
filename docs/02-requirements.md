# Requirements

## Functional Requirements

| ID | Requirement |
|----|-------------|
| FR-1 | The system SHALL detect a coin passing through each of the 5 lanes independently. |
| FR-2 | The system SHALL distinguish 5 channels: New ₱1, Old ₱1, New ₱5, Old ₱5, ₱10 (combined). |
| FR-3 | The system SHALL apply a fixed value multiplier per channel: ₱1, ₱1, ₱5, ₱5, ₱10 respectively. |
| FR-4 | The system SHALL maintain a running coin count per channel and a grand total value in PHP. |
| FR-5 | The system SHALL update the OLED display within 250 ms of a valid coin detection. |
| FR-6 | The system SHALL display, at minimum: per-denomination counts and the grand total. |
| FR-7 | The system SHALL reject/ignore spurious sensor noise (e.g. vibration, ambient light flicker, contact bounce) via debouncing, and SHALL NOT double-count a single coin. |
| FR-8 | The system SHALL support a manual reset (counts back to zero) via a physical button. |
| FR-9 | The system SHALL host an always-on WiFi Access Point with a WPA2 password, serving a web admin page reachable by any device that connects to it. |
| FR-10 | The admin page SHALL display live per-channel counts and grand total, refreshed at least once per second. |
| FR-11 | The admin page SHALL allow editing each channel's PHP multiplier value, and changes SHALL persist across power loss (stored in flash/NVS). |
| FR-12 | The system SHALL control a relay that switches a 220V AC hopper motor on/off, triggerable by both a physical Start/Stop button and the admin page. |
| FR-13 | The system SHALL support an "auto-stop" feature, toggleable on/off, that tracks combined piece counts per denomination group (₱1 = New+Old ₱1, ₱5 = New+Old ₱5, ₱10) against a configurable per-group piece-count threshold (default 100 pcs), and automatically stops the hopper motor (opens the relay) the instant any group reaches its threshold. |
| FR-14 | Auto-stop enable/disable state and each group's threshold SHALL persist across power loss (stored in flash/NVS). |
| FR-15 | Pressing Start after an auto-stop trip SHALL resume the motor without altering any coin counts. |

## Non-Functional Requirements

| ID | Requirement |
|----|-------------|
| NFR-1 | **Accuracy:** ≥99% correct single-coin counting under normal drop cadence (see NFR-2). |
| NFR-2 | **Throughput:** Correctly count coins dropped at up to ~3 coins/second per lane (HW-201 minimum beam-break duration ≈ 10–20 ms for a coin in free-fall through the sensor gap; debounce window must not exceed this). |
| NFR-3 | **Latency:** Display refresh latency ≤ 250 ms from physical detection. |
| NFR-4 | **Power:** Operate from a single 5V/1A USB or DC supply; no negative or >5V rails other than what the coin acceptor itself requires internally. |
| NFR-5 | **Isolation:** 3.3V logic domain (ESP32) must never see more than 3.3V, even if the coin acceptor's pulse output is a higher-voltage open-collector signal. |
| NFR-6 | **Maintainability:** Firmware structured so a channel (sensor + multiplier + label) can be added/removed/re-pinned by editing one config table, not scattered code. |
| NFR-7 | **Determinism:** Coin-counting logic (ISR + debounce) must not be blocked by display I2C transactions (I2C writes are comparatively slow, ~10–20 ms per full-frame update). |
| NFR-8 | **Resettability:** A brief power interruption or manual reset must bring the system back to a known-good zero state within 2 seconds (boot + display init time). |
| NFR-9 | **Electrical safety:** The 220V AC motor circuit SHALL be fully galvanically isolated from the ESP32's 3.3V logic domain (relay module's opto-isolated control side only) and SHALL be fused. See [12-mains-electrical-safety.md](12-mains-electrical-safety.md). |
| NFR-10 | **Wireless security:** The admin AP SHALL require a WPA2 password; it SHALL NOT be bridged to the internet or any other network (closed AP only). |
| NFR-11 | **Settings durability:** Multiplier values and auto-stop settings SHALL survive at least 100,000 write cycles at expected edit frequency — achieved by only writing to NVS on an explicit "Save" action, never on every keystroke/poll, to respect flash wear limits. |
| NFR-12 | **Web responsiveness:** Admin page polling SHALL NOT interfere with coin-counting timing — HTTP request handling runs in the main loop alongside `pollChannels()`, never inside an ISR, and a slow/stalled HTTP client must not block coin detection (NFR-7 applies here too). |

## Assumptions

- Coin sorter mechanism (mechanical) correctly and reliably routes coins to the correct
  lane based on physical dimensions before any sensor sees them — misrouting is a
  mechanical/BOM concern, not a firmware concern, and is out of scope for correction in
  software.
- The universal coin-slot acceptor is configured (via its onboard DIP switches, if
  present) to emit **exactly 1 pulse per accepted ₱10 coin**. If configured for
  multi-pulse output (common on multi-denomination acceptors, e.g. "5 pulses = ₱5"),
  the firmware pulse-counting window in
  [07-firmware-design.md](07-firmware-design.md#pulse-train-decoding) must be adjusted
  accordingly.
- Old and new ₱10 coins are not required to be distinguished (per user requirement);
  they are physically and electrically identical to this system.
- Auto-stop thresholds are evaluated on **combined** piece counts per denomination
  value (New ₱1 + Old ₱1 together vs. the ₱1 threshold; New ₱5 + Old ₱5 together vs.
  the ₱5 threshold; ₱10 vs. its own threshold) — not per individual sensor channel.
- Auto-stop is a feed-pause safety only. It never clears or alters counts; resuming via
  Start simply re-energizes the motor relay.
- The hopper motor is 220V AC — confirmed by the user. All wiring guidance in
  [12-mains-electrical-safety.md](12-mains-electrical-safety.md) assumes this; if the
  actual motor turns out to be a different voltage/AC vs DC, the relay module rating in
  [04-hardware-bom.md](04-hardware-bom.md) must be re-checked before wiring.
