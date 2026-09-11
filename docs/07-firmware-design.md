# Firmware Design

## Toolchain

- Arduino framework on ESP32 (Arduino-ESP32 core), via Arduino IDE or PlatformIO
  (PlatformIO recommended for reproducible builds — pin the core version in
  `platformio.ini`).
- Libraries:
  - `Wire.h` (built-in) — I2C bus.
  - Display driver: `Adafruit_SSD1306` + `Adafruit_GFX`, **or** `U8g2lib` (U8g2 is
    recommended here because it natively supports both SH1106 and SSD1306 controllers
    under one API — pick the constructor matching your confirmed controller from
    [04-hardware-bom.md](04-hardware-bom.md)).

## Channel Configuration Table

Single source of truth — every module (pin setup, ISR attach, counting, display
labels) derives from this array:

```cpp
struct CoinChannel {
  uint8_t   gpio;
  const char* label;
  uint8_t   valuePHP;
  uint32_t  debounceMs;      // minimum time between two valid edges on this channel
  volatile uint32_t count;
  volatile uint32_t lastEdgeMicros;
  volatile bool     pending;
};

CoinChannel channels[5] = {
  { 27, "New P1",  1,  25, 0, 0, false },
  { 26, "Old P1",  1,  25, 0, 0, false },
  { 25, "New P5",  5,  25, 0, 0, false },
  { 33, "Old P5",  5,  25, 0, 0, false },
  { 32, "P10",    10,  30, 0, 0, false },  // slightly longer debounce: acceptor pulse width differs from HW-201
};
```

Debounce values above are starting points — see
[09-calibration-testing.md](09-calibration-testing.md) for how to tune them per your
actual sensors/coin speed.

## Interrupt Service Routines

One ISR per channel (ESP32 `attachInterrupt` requires a distinct function per pin when
not using `attachInterruptArg`; using `attachInterruptArg` with a channel index is
cleaner and avoids 5 near-duplicate functions):

```cpp
void IRAM_ATTR onChannelEdge(void* arg) {
  CoinChannel* ch = static_cast<CoinChannel*>(arg);
  uint32_t now = micros();
  // Reject edges that arrive faster than physically possible for a coin transit —
  // cheap first-pass filter directly in the ISR (still O(1), safe for IRAM).
  if (now - ch->lastEdgeMicros >= (ch->debounceMs * 1000UL)) {
    ch->pending = true;
  }
  ch->lastEdgeMicros = now;
}

void setupChannels() {
  for (auto &ch : channels) {
    pinMode(ch.gpio, INPUT_PULLUP);
    attachInterruptArg(digitalPinToInterrupt(ch.gpio), onChannelEdge, &ch, FALLING);
  }
}
```

**Rules enforced here:**
- `IRAM_ATTR` required — ESP32 ISRs must live in IRAM if flash cache could be disabled
  during a competing SPI flash operation; omitting it risks a crash under load.
- No `Serial.print`, no `Wire`/I2C calls, no `delay()` inside the ISR — see
  [03-system-architecture.md](03-system-architecture.md#design-principles).
- The debounce check happens **twice**: a cheap timestamp check in the ISR (rejects
  electrical bounce fast enough that it wouldn't even be worth waking the main loop for
  it), and a confirmation pass in the main loop below (handles the case where a
  single coin partially re-triggers the beam on the way through).

## Main Loop — Debounce Confirmation & Counting

```cpp
bool dirty = false;

void pollChannels() {
  for (auto &ch : channels) {
    if (ch.pending) {
      ch.pending = false;
      ch.count++;
      dirty = true;
    }
  }
}

void loop() {
  pollChannels();
  pollResetButton();
  if (dirty) {
    updateDisplay();
    dirty = false;
  }
  // no delay() here — loop must spin fast enough to service ISR-set flags promptly
}
```

## Multiplier / Total Calculation

```cpp
uint32_t computeTotalPHP() {
  uint32_t total = 0;
  for (auto &ch : channels) total += ch.count * ch.valuePHP;
  return total;
}
```

Recomputed only when `dirty == true`, immediately before a display redraw — no need to
maintain a running total incrementally, since 5 channels × small counts is trivial to
sum every time and this avoids a second place where a bug could desync total vs. counts.

## Pulse-Train Decoding (₱10 channel, if acceptor is NOT single-pulse-per-coin)

If calibration reveals the acceptor emits **N pulses per coin** instead of 1 (see
assumption in [02-requirements.md](02-requirements.md#assumptions)), replace the
simple counter increment for channel 4 with a short accumulation window:

```cpp
// Only needed if the P10 acceptor is confirmed to emit multiple pulses/coin.
const uint32_t PULSE_TRAIN_GAP_MS = 100; // max gap between pulses of the same coin
const uint8_t  PULSES_PER_COIN    = 5;   // set to your acceptor's confirmed value

uint8_t  pulseTrainCount = 0;
uint32_t lastPulseMs     = 0;

void onP10Pulse() {
  uint32_t now = millis();
  if (now - lastPulseMs > PULSE_TRAIN_GAP_MS) pulseTrainCount = 0; // new train
  pulseTrainCount++;
  lastPulseMs = now;
  if (pulseTrainCount == PULSES_PER_COIN) {
    channels[4].count++;
    pulseTrainCount = 0;
    dirty = true;
  }
}
```

Prefer configuring the acceptor's DIP switches for single-pulse mode instead of this
path, if the hardware supports it — it removes an entire class of edge-case bugs
(missed final pulse, torn trains under rapid coin insertion).

## Display Manager

```cpp
void updateDisplay() {
  uint32_t total = computeTotalPHP();
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  for (uint8_t i = 0; i < 5; i++) {
    u8g2.setCursor(0, 10 + i * 10);
    u8g2.printf("%-8s x%lu", channels[i].label, channels[i].count);
  }
  u8g2.setFont(u8g2_font_10x20_tf);
  u8g2.setCursor(0, 62);
  u8g2.printf("TOTAL: P%lu", total);
  u8g2.sendBuffer();
}
```

- `sendBuffer()` is the only I2C-heavy call in the whole program — confined to the
  main loop, never the ISR, per NFR-7.
- On `Wire`/I2C init failure at boot, retry display init every ~2 s in `loop()` without
  blocking coin counting (see [03-system-architecture.md](03-system-architecture.md)
  fail-safe display principle).

## Reset Button Handling

```cpp
uint32_t lastResetMs = 0;
const uint32_t RESET_DEBOUNCE_MS = 200;

void pollResetButton() {
  if (digitalRead(RESET_BTN_GPIO) == LOW) {
    uint32_t now = millis();
    if (now - lastResetMs > RESET_DEBOUNCE_MS) {
      for (auto &ch : channels) ch.count = 0;
      dirty = true;
    }
    lastResetMs = now;
  }
}
```

Polled (not interrupt-driven) — a human button press has no real-time requirement, so
polling in the main loop is simpler and sufficient.

## Boot Sequence

See [08-flow-diagrams.md](08-flow-diagrams.md#boot-sequence) for the flowchart. Summary:

1. `Serial.begin()` (debug only).
2. `Wire.begin(SDA=21, SCL=22)`, `Wire.setClock(400000)`.
3. Attempt OLED init; on failure, log and continue (non-fatal).
4. `setupChannels()` — configure all 5 sensor GPIOs + attach ISRs.
5. Configure reset button GPIO.
6. Zero all counters, force one display draw ("READY / TOTAL: P0").
7. Enter `loop()`.
