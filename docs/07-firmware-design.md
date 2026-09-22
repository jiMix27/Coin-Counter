# Firmware Design

## Toolchain

- Arduino framework on ESP32 (Arduino-ESP32 core), via Arduino IDE or PlatformIO
  (PlatformIO recommended for reproducible builds — pin the core version in
  `platformio.ini`).
- Libraries:
  - `Wire.h` (built-in) — I2C bus.
  - Display driver: `Adafruit_SSD1306` + `Adafruit_GFX`, **or** `U8g2lib` (U8g2 is
    recommended here — it carries the 128×32 constructor
    `U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C` and the compact fonts this small panel
    needs; see [04-hardware-bom.md](04-hardware-bom.md#091-i2c-oled)).
  - `WiFi.h` (built-in) — Access Point mode.
  - `WebServer.h` (built-in, synchronous) — admin panel HTTP + JSON API. A synchronous
    server is deliberately chosen over `ESPAsyncWebServer` here: it's simpler to reason
    about alongside the non-blocking coin-counting loop, and admin-panel traffic is low
    frequency/low volume (a handful of clients polling once a second) — the async
    library's added complexity isn't earning its keep for this workload.
  - `Preferences.h` (built-in) — NVS-backed key-value storage for persisted settings.

## Channel Configuration Table

Single source of truth — every module (pin setup, ISR attach, counting, display
labels) derives from this array:

```cpp
struct CoinChannel {
  uint8_t   gpio;
  const char* label;
  uint8_t   valuePHP;
  uint32_t  debounceMs;             // minimum time between two valid edges
  uint32_t  count;                  // main-loop only — see note below
  volatile uint32_t lastEdgeMicros; // ISR-private
  volatile bool     pending;        // ISR writes, loop reads and clears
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

**Only the fields the ISR touches are `volatile`.** The ISR raises `pending` and keeps
its own `lastEdgeMicros`; it never touches `count`. The main loop is the sole reader and
writer of `count`, and the web handlers run inside `webServer.handleClient()` on that
same loop — so there is no cross-context access to guard. Marking `count` volatile
bought nothing, blocked optimisation, and made `count++` a deprecated volatile
read-modify-write under C++20.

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
  for (uint8_t i = 0; i < 5; i++) {
    CoinChannel &ch = channels[i];
    if (!ch.pending) continue;
    ch.pending = false;
    // ₱10 train decoding goes here — see "Pulse-Train Decoding" below.
    ch.count++;
    dirty = true;
  }
}

void loop() {
  pollChannels();
  pollResetButton();
  pollStartStopButton();
  autoStopCheck();
  webServer.handleClient();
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

## Persisted Settings (NVS via Preferences)

```cpp
Preferences prefs;

struct Settings {
  uint8_t  multiplier[5];      // indexed same as channels[]; default {1,1,5,5,10}
  bool     autoStopEnabled;    // default false
  uint32_t thresholdPcs[3];    // index 0=P1 group, 1=P5 group, 2=P10 group; default {100,100,100}
} settings;

void loadSettings() {
  prefs.begin("coincounter", /*readOnly=*/false);
  for (int i = 0; i < 5; i++)
    settings.multiplier[i] = prefs.getUChar(("mult" + String(i)).c_str(), channels[i].valuePHP);
  settings.autoStopEnabled = prefs.getBool("autoStop", false);
  for (int i = 0; i < 3; i++)
    settings.thresholdPcs[i] = prefs.getUInt(("thr" + String(i)).c_str(), 100);
  // Apply loaded multipliers onto the live channel table.
  for (int i = 0; i < 5; i++) channels[i].valuePHP = settings.multiplier[i];
}

void saveSettings() {
  for (int i = 0; i < 5; i++) prefs.putUChar(("mult" + String(i)).c_str(), settings.multiplier[i]);
  prefs.putBool("autoStop", settings.autoStopEnabled);
  for (int i = 0; i < 3; i++) prefs.putUInt(("thr" + String(i)).c_str(), settings.thresholdPcs[i]);
}
```

- `loadSettings()` runs once at boot, before `setupChannels()`, so the channel table
  already reflects any previously saved multipliers.
- `saveSettings()` is called **only** from the web panel's explicit "Save" endpoint —
  never from a timer, never on every settings change in memory — per NFR-11 (flash
  wear). Editing a value in the web UI updates an in-memory draft; only "Save" commits
  it to NVS and to the live `channels[]`/`settings` state.

## Relay / Motor Controller

```cpp
const uint8_t RELAY_GPIO = 16;
const bool RELAY_ACTIVE_LOW = true; // confirm against your specific relay module
bool motorRunning = false;

void motorInit() {
  pinMode(RELAY_GPIO, OUTPUT);
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? HIGH : LOW); // start de-energized
}

void startMotor() {
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? LOW : HIGH);
  motorRunning = true;
}

void stopMotor() {
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? HIGH : LOW);
  motorRunning = false;
}
```

- Single choke point for turning the motor on/off — the physical Start/Stop button,
  the web panel's Start/Stop endpoint, and the Auto-Stop Monitor **all** call
  `startMotor()`/`stopMotor()` rather than touching `RELAY_GPIO` directly, so
  `motorRunning` stays a reliable single source of truth for the web panel's status
  display.
- Defaults to de-energized (motor off) at boot — matches the NO-contact wiring choice
  in [06-circuit-wiring.md](06-circuit-wiring.md), so a reset or brown-out never leaves
  the motor unexpectedly running.

## Start/Stop Button Handler

```cpp
const uint8_t STARTSTOP_GPIO = 4;
uint32_t lastStartStopMs = 0;
const uint32_t STARTSTOP_DEBOUNCE_MS = 200;

void pollStartStopButton() {
  if (digitalRead(STARTSTOP_GPIO) == LOW) {
    uint32_t now = millis();
    if (now - lastStartStopMs > STARTSTOP_DEBOUNCE_MS) {
      motorRunning ? stopMotor() : startMotor();
    }
    lastStartStopMs = now;
  }
}
```

- Toggle semantics, debounced the same way as the reset button. Always active —
  pressing Start after an auto-stop trip works exactly like pressing it any other
  time, per FR-15.

## Auto-Stop Monitor

```cpp
// Group indices: 0 = P1 (channels 0+1), 1 = P5 (channels 2+3), 2 = P10 (channel 4)
uint32_t groupPcs(uint8_t group) {
  switch (group) {
    case 0: return channels[0].count + channels[1].count;
    case 1: return channels[2].count + channels[3].count;
    case 2: return channels[4].count;
  }
  return 0;
}

bool autoStopTripped = false;   // distinguishes "stopped by a threshold" from
                                // "stopped by a button"; drives the OLED badge
                                // and the status LED blink. Cleared in
                                // startMotor(), so any resume clears it.

void autoStopCheck() {
  if (!settings.autoStopEnabled || !motorRunning) return;
  for (uint8_t g = 0; g < 3; g++) {
    if (groupPcs(g) >= settings.thresholdPcs[g]) {
      stopMotor();
      autoStopTripped = true;
      break; // one trip is enough; no need to check remaining groups this pass
    }
  }
}
```

- Runs every `loop()` pass, right after `pollChannels()` updates counts — so a
  threshold-crossing coin stops the motor within one loop iteration (sub-millisecond),
  not on the next ~1s web-poll cycle.
- Never modifies `count[]` — purely reads counts and calls `stopMotor()`. Resuming via
  either button is the only way to re-energize the relay; `autoStopCheck()` will
  immediately trip it again if the same group is still ≥ its threshold (expected: the
  operator is meant to also raise the threshold or empty that lane if they want to keep
  running past it).

## WiFi Access Point + Admin Web Server

```cpp
#include <WiFi.h>
#include <WebServer.h>

const char* AP_SSID = "CoinCounter";
const char* AP_PASSWORD = "changeme123"; // WPA2 requires >= 8 chars; change before deployment
WebServer webServer(80);

void setupWiFiAP() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
}
```

Full route table, JSON shapes, and the HTML/JS admin page are specified in
[11-admin-panel.md](11-admin-panel.md) — this section only covers the firmware-side
plumbing:

- All route handlers registered on `webServer` run **synchronously inside
  `webServer.handleClient()`**, which is called once per `loop()` iteration (see the
  updated `loop()` above). A route handler must never call `delay()` or block on
  anything, for the same NFR-7/NFR-12 reason ISRs and the display code avoid blocking.
- Route handlers read/write the same `channels[]`, `settings`, and `motorRunning`
  state the rest of the firmware uses — no separate "web copy" of the data, so the
  OLED and the web page can never show different numbers.

## Pulse-Train Decoding (₱10 channel)

[02-requirements.md](02-requirements.md#assumptions) assumes the acceptor is DIP-configured
for exactly one pulse per ₱10 coin. If calibration reveals it emits **N pulses per coin**
instead, set `P10_PULSES_PER_COIN` to the confirmed value — **nothing else changes.**

The train decoder is folded into `pollChannels()` and compiled **unconditionally**, not
hidden behind an `#if P10_PULSES_PER_COIN > 1`:

```cpp
const uint8_t  P10_PULSES_PER_COIN = 1;
const uint32_t PULSE_TRAIN_GAP_MS  = 100;  // max gap within one coin's train
uint8_t  pulseTrainCount = 0;
uint32_t lastPulseMs     = 0;

// ...inside pollChannels(), after clearing ch.pending:
if (i == CH_P10) {
  uint32_t now = millis();
  if (now - lastPulseMs > PULSE_TRAIN_GAP_MS) pulseTrainCount = 0;  // new train
  lastPulseMs = now;
  if (++pulseTrainCount < P10_PULSES_PER_COIN) continue;            // mid-train
  pulseTrainCount = 0;
}
ch.count++;
dirty = true;
```

With the count at 1, `++pulseTrainCount < 1` is immediately false and the logic
degenerates exactly to "one edge, one coin" — identical behaviour to a bare `count++`.
That is the point: **one code path that is always built and always exercised**, rather
than a contingency branch nobody runs until the day calibration says the acceptor is
multi-pulse — which is precisely when you do not want its first-ever execution. The
`#if` version also left `CH_P10`, `PULSE_TRAIN_GAP_MS` and `lastPulseMs` as dead symbols
in every normal build.

Still prefer configuring the acceptor's DIP switches for single-pulse mode if the
hardware supports it — it removes an entire class of edge-case bugs (missed final pulse,
torn trains under rapid coin insertion) rather than compensating for them in firmware.

## Display Manager

The panel is a 0.91" SSD1306, **128×32** ([04-hardware-bom.md](04-hardware-bom.md#091-i2c-oled)).
Thirty-two pixels is two text rows, not six — five labelled counts and a prominent total
cannot both be legible at once. The split:

- **Bottom row, always the total**, in the large font. It is the number an operator
  watches climb from across the room, so it never leaves the screen.
- **Top row rotates** through the five channels, one clearly labelled at a time.

FR-6 is still satisfied — every per-denomination count is displayed — and the admin
panel shows all five simultaneously for anyone who needs them side by side.

```cpp
uint8_t  dispChannel         = 0;
uint32_t lastChannelRotateMs = 0;
const uint32_t CHANNEL_ROTATE_MS = 1800;

void updateDisplay() {
  uint32_t total = computeTotalPHP();
  u8g2.clearBuffer();

  // Top row: one channel, spelled out. 6x10 baseline 9 occupies y 0..9.
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.setCursor(0, 9);
  u8g2.printf("%s: %lu", channels[dispChannel].label, channels[dispChannel].count);

  // Bottom row: total, large. 10x20 baseline 31 occupies y 12..31, clearing the
  // row above. "P1234567" is 80 px + a 30 px badge, inside the 128 px width.
  u8g2.setFont(u8g2_font_10x20_tf);
  u8g2.setCursor(0, 31);
  u8g2.printf("P%lu", total);

  u8g2.setFont(u8g2_font_5x7_tf);
  const char* badge = motorRunning ? "[RUN]" : (autoStopTripped ? "[AUTO]" : "[STOP]");
  u8g2.setCursor(128 - strlen(badge) * 5, 31);
  u8g2.print(badge);

  u8g2.sendBuffer();
}
```

The rotation runs on its **own timer**, not on `dirty`:

```cpp
if (now - lastChannelRotateMs >= CHANNEL_ROTATE_MS) {
  lastChannelRotateMs = now;
  dispChannel = (dispChannel + 1) % 5;
  dirty = true;
}
if (dirty) { updateDisplay(); dirty = false; }
```

This is why the display can no longer redraw on `dirty` alone. With no coins arriving,
nothing would ever set `dirty`, and the top row would freeze on whichever channel it
happened to be showing.

The badge gives an at-a-glance motor status on the OLED itself, so an operator doesn't
need to open the web panel just to see whether the hopper is feeding or an auto-stop has
tripped. Three states rather than two, because "stopped" and "stopped *because a
threshold was reached*" are different situations for the operator: `[RUN]` = motor
feeding, `[AUTO]` = auto-stop tripped, `[STOP]` = stopped by a button or the web panel.

> **Line widths.** An earlier draft of this section targeted a 128×64 panel and put the
> whole total line in `u8g2_font_10x20_tf` as `"TOTAL: P%lu %s"` — at 10 px/char that is
> ~170 px on a 128 px-wide panel and ran off the right edge. Hence the split above: the
> total keeps the large font, the badge drops to 5 px and is right-aligned.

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
2. `loadSettings()` — read persisted multipliers/auto-stop config from NVS.
3. `Wire.begin(SDA=21, SCL=22)`, `Wire.setClock(400000)`.
4. Attempt OLED init; on failure, log and continue (non-fatal).
5. `setupChannels()` — configure all 5 sensor GPIOs + attach ISRs (using the
   multipliers just loaded from NVS).
6. Configure reset button GPIO, Start/Stop button GPIO.
7. `motorInit()` — relay GPIO to OUTPUT, de-energized.
8. `setupWiFiAP()` + register web routes ([11-admin-panel.md](11-admin-panel.md)).
9. Zero all counters, force one display draw ("READY / TOTAL: P0").
10. Enter `loop()`.
