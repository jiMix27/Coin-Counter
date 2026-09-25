# System Architecture

## Block Diagram

```mermaid
flowchart LR
    subgraph Mechanical
        HOP[Coin Hopper / Inlet] --> SORT[Mechanical Sorter\n5 lanes by coin size]
    end

    subgraph Sensors
        S1[HW-201 #1\nNew P1]
        S2[HW-201 #2\nOld P1]
        S3[HW-201 #3\nNew P5]
        S4[HW-201 #4\nOld P5]
        S5[Universal Pulse\nAcceptor - P10]
    end

    SORT --> S1
    SORT --> S2
    SORT --> S3
    SORT --> S4
    SORT --> S5

    subgraph MCU[ESP32-WROOM-32]
        ISR[GPIO Interrupt Handlers]
        DEB[Debounce / Event Filter]
        CNT[Per-Channel Counters]
        CALC[Multiplier + Total Calculator]
        DISP[Display Manager]
        BTN[Reset Button Handler]
        AUTO[Auto-Stop Monitor]
        RELAY[Relay/Motor Controller]
        SSBTN[Start/Stop Button Handler]
    end

    S1 -- GPIO27 --> ISR
    S2 -- GPIO26 --> ISR
    S3 -- GPIO25 --> ISR
    S4 -- GPIO33 --> ISR
    S5 -- GPIO32 --> ISR

    ISR --> DEB --> CNT --> CALC --> DISP
    BTN --> CNT
    CNT --> AUTO
    AUTO -- threshold hit --> RELAY
    SSBTN --> RELAY
    CONFIG[Sketch configuration] --> AUTO
    CONFIG --> CALC

    DISP -- I2C SDA/SCL --> OLED[0.91in I2C OLED\n128x32]
    RELAY -- GPIO16, opto-isolated --> RM[Mains Relay Module]
    RM -- 220V AC switched --> MOTOR[Hopper Motor 220V AC]
```

## Module Responsibilities

| Module | Responsibility |
|--------|-----------------|
| **Sensor Layer** | 4× HW-201 (digital, push-pull output) + 1× universal coin-slot pulse acceptor (open-collector, pulled up). Purely electrical/mechanical — no logic. |
| **ISR Layer** | One lightweight interrupt handler per GPIO. Only records a timestamp and sets a "pending" flag per channel — no heavy work in ISR context. |
| **Debounce / Event Filter** | Runs in the main loop. Confirms a pending edge is a real coin (minimum/maximum pulse width check) and rejects bounce/noise. |
| **Per-Channel Counters** | 5 independent `volatile` counters, one per channel, incremented only after debounce confirms validity. |
| **Multiplier + Total Calculator** | Static lookup table `{channel → PHP value}`; computes `total = Σ(count[i] × value[i])` whenever counts change. |
| **Display Manager** | Owns the I2C bus and OLED framebuffer; redraws only when counters have changed (dirty-flag pattern) to avoid unnecessary I2C traffic. |
| **Reset Button Handler** | Debounced GPIO input; on press, zeroes all counters and forces a display redraw. |
| **Auto-Stop Monitor** | Runs in the main loop after `pollChannels()`. Sums combined pcs per denomination group (₱1, ₱5, ₱10) and compares against each group's threshold (from sketch constants). If enabled and a threshold is met/exceeded, commands the Relay/Motor Controller to stop. Purely reactive — never touches counters. |
| **Relay/Motor Controller** | Owns GPIO16 (relay coil control). Exposes `startMotor()` / `stopMotor()`; tracks current running state for the physical button and OLED. |
| **Start/Stop Button Handler** | Debounced GPIO input (toggle semantics: press while stopped → start; press while running → stop). Manual override — always available regardless of auto-stop state. |

## Data Flow (per coin event)

1. Coin breaks IR beam (or triggers acceptor pulse) → GPIO edge.
2. ISR fires: records `micros()` timestamp into that channel's ring buffer entry, sets
   `pendingFlag[channel] = true`. ISR duration target: **< 5 µs**.
3. Main loop's `pollChannels()` (called every iteration, no `delay()` in loop) sees the
   pending flag, checks elapsed time since last confirmed count on that channel against
   the debounce window (see [09-calibration-testing.md](09-calibration-testing.md)).
4. If valid: `count[channel]++`, `dirty = true`.
5. `AutoStop::check()` recomputes the 3 group totals and, if enabled, stops the relay
   if any group's threshold is met.
6. If `dirty`, recompute `total`, and call `Display::update()`.
7. `Display::update()` writes only the changed region/lines to the OLED over I2C, then
   clears `dirty`.

## Design Principles

- **No blocking calls in the coin-detection path.** `delay()` is banned in `loop()`;
  timing uses `millis()`/`micros()` comparisons only, so a slow I2C OLED write never
  causes a missed coin.
- **ISRs do the absolute minimum.** No I2C/Serial/Wire calls from an ISR — the ESP32
  I2C driver is not interrupt-safe and can deadlock or corrupt the bus if called from
  an ISR context.
- **Single source of truth for channel config.** A single array of structs
  (`{gpio, label, valuePHP, debounceMs}`) drives pin setup, ISR attachment, counting,
  and display labels — see [07-firmware-design.md](07-firmware-design.md).
- **Fail-safe display.** If the OLED fails to initialize (`Wire` NACK), the firmware
  continues counting silently and retries display init periodically, rather than
  halting.

## Auto-Stop Semantics (confirmed)

- Grouping is **combined per denomination value**, not per physical channel: New ₱1 +
  Old ₱1 count toward one ₱1 group total; New ₱5 + Old ₱5 toward one ₱5 group total;
  ₱10 is its own group (single channel already).
- Default threshold: 100 pcs per group (matches the user's own example: 100pcs of ₱1 =
  ₱100 shown, 100pcs of ₱5 = ₱500 shown, 100pcs of ₱10 = ₱1000 shown — the "total" in
  the example is just pcs × value, not a separate setting).
- Trip action: open the relay (stop the motor) immediately. Coin counts are **not**
  reset, cleared, or otherwise touched.
- Resume action: Start/Stop button re-energizes the relay. No count
  reset is required or performed.
- Auto-stop is disabled by default. Set `AUTO_STOP_ENABLED` and
  `AUTO_STOP_THRESHOLD_PCS` in the sketch, then upload to change configuration.

## Future Extensions (out of current scope, noted for design headroom)

- **History/logging:** timestamped session logs (would need a filesystem/SD card or
  external server).
- **Audible feedback:** piezo buzzer chirp per accepted coin (add as a 6th "virtual"
  output channel, no new sensor needed).
- **Coin-type resolution for ₱10:** if old/new ₱10 discrimination is later required, an
  HW-201 (or a coin-thickness/weight sensor) could be added in that lane, converting it
  from a pulse-only channel to a dual-signal channel.
- **Per-channel auto-stop:** if combined-per-value grouping later proves insufficient,
  the Auto-Stop Monitor's grouping logic is isolated enough to switch to per-channel
  thresholds without touching the relay/motor layer.
