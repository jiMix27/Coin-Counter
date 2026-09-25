# Flow Diagrams

## Boot Sequence

```mermaid
flowchart TD
    A[Power On / Reset] --> B[Serial.begin - debug]
    B --> C[Wire.begin SDA=21 SCL=22, 400kHz]
    C --> D{OLED init OK?}
    D -- Yes --> E[Draw READY / TOTAL: P0]
    D -- No --> F[Log error, continue\nretry OLED init every 2s in loop]
    E --> G[setupChannels:\npinMode INPUT_PULLUP x5\nattachInterruptArg x5]
    F --> G
    G --> H[Configure reset button GPIO34\nand Start/Stop button GPIO4]
    H --> H2[motorInit: relay GPIO16 OUTPUT, de-energized]
    H2 --> I[Zero all 5 counters]
    I --> J[Enter loop]
```

## Coin Detection & Counting (steady-state loop)

```mermaid
flowchart TD
    START[loop iteration] --> POLL[pollChannels]
    POLL --> CHK{Any channel\npending == true?}
    CHK -- No --> BTN
    CHK -- Yes --> CONF[Clear pending flag\ncount++ for that channel\nset dirty = true]
    CONF --> BTN[pollResetButton]
    BTN --> RBTN{Button pressed\n+ debounce OK?}
    RBTN -- Yes --> ZERO[Zero all counters\ndirty = true]
    RBTN -- No --> SSB
    ZERO --> SSB[pollStartStopButton]
    SSB --> AUTO[autoStopCheck]
    AUTO --> DIRTY{dirty == true?}
    DIRTY -- Yes --> CALC[computeTotalPHP]
    CALC --> DRAW[updateDisplay via I2C]
    DRAW --> CLR[dirty = false]
    CLR --> START
    DIRTY -- No --> START
```

## Interrupt Path (per sensor edge, runs asynchronously to the loop above)

```mermaid
flowchart TD
    E1[GPIO FALLING edge\ncoin breaks beam / acceptor pulses] --> ISR[onChannelEdge ISR fires]
    ISR --> T[now = micros]
    T --> GAP{now - lastEdgeMicros\n>= debounceMs * 1000?}
    GAP -- Yes --> SET[pending = true]
    GAP -- No --> DROP[Ignore - bounce/noise]
    SET --> UPD[lastEdgeMicros = now]
    DROP --> UPD
    UPD --> RET[Return from ISR\n(<5us total)]
```

## Single Coin, End-to-End Timeline

```mermaid
sequenceDiagram
    participant Coin
    participant Sensor as HW-201 / Acceptor
    participant ISR as ESP32 ISR
    participant Loop as Main Loop
    participant OLED

    Coin->>Sensor: passes through lane
    Sensor->>ISR: GPIO FALLING edge
    ISR->>ISR: debounce timestamp check (<5us)
    ISR->>Loop: pending flag set
    Note over Loop: next loop iteration (sub-ms)
    Loop->>Loop: count++, dirty=true
    Loop->>OLED: I2C sendBuffer()
    OLED-->>Loop: ack
    Note over Loop,OLED: total elapsed target: <250ms (NFR-3)
```

## Auto-Stop Flow

```mermaid
flowchart TD
    A[loop: autoStopCheck] --> B{AUTO_STOP_ENABLED\nAND motorRunning?}
    B -- No --> Z[Return, no action]
    B -- Yes --> C[Compute P1 group pcs\n= count New-P1 + count Old-P1]
    C --> D{P1 pcs >= P1 threshold?}
    D -- Yes --> STOP[stopMotor - relay opens]
    D -- No --> E[Compute P5 group pcs\n= count New-P5 + count Old-P5]
    E --> F{P5 pcs >= P5 threshold?}
    F -- Yes --> STOP
    F -- No --> G[Compute P10 group pcs\n= count P10]
    G --> H{P10 pcs >= P10 threshold?}
    H -- Yes --> STOP
    H -- No --> Z2[Return, no action]
    STOP --> NOTE[Counts untouched\nmotorRunning = false]
```

## Start/Stop Control Paths

```mermaid
flowchart LR
    PB[Physical Start/Stop button] -->|debounced press| TOGGLE[Toggle motor state]
    AUTO[Auto-Stop Monitor] -->|threshold hit| FORCESTOP[stopMotor - one-way, no toggle]
    TOGGLE --> RELAY[Relay GPIO16]
    FORCESTOP --> RELAY
    RELAY --> MOTOR[220V Hopper Motor]
```

Note the asymmetry: the physical button *toggles* (start↔stop), while
auto-stop can only ever *force stop* — it never starts the motor on its own.

## Reset Flow

```mermaid
flowchart LR
    P[User presses reset button] --> D{Held/debounced\n>200ms?}
    D -- No --> I[Ignore]
    D -- Yes --> Z[All 5 counters = 0]
    Z --> R[dirty = true]
    R --> DR[Display redraws\nTOTAL: P0]
```
