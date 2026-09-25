/* ============================================================================
 * coin-counter.ino — ESP32-WROOM-32 DevKit
 * ----------------------------------------------------------------------------
 * Philippine peso coin counting machine. A mechanical sorter routes coins by
 * diameter into 5 lanes; 4 HW-201 break-beam sensors and 1 universal coin-slot
 * pulse acceptor report them. Counts and the PHP total show on a 0.91" 128x32
 * I2C OLED. A relay switches a
 * 220V AC hopper motor, with an auto-stop that pauses feeding once a
 * denomination group reaches a configurable piece count.
 *
 * This file implements docs/07-firmware-design.md against the pin assignments
 * in docs/05-pin-mapping.md (the single source of truth — if this file and 05
 * ever disagree, 05 is right). Run the consistency check after editing:
 *
 *     node .claude/hooks/check-pin-consistency.mjs --all
 *
 * ⚠  220V AC: GPIO16 drives the OPTO-ISOLATED CONTROL INPUT of a mains-rated
 *    relay module. It never touches the mains side. Read
 *    docs/12-mains-electrical-safety.md before wiring the motor circuit.
 *
 * Libraries: U8g2 and built-in Wire. U8g2 provides the 128x32
 * SSD1306 constructor and the compact fonts this small panel needs.
 * ==========================================================================*/

#include <Wire.h>
#include <U8g2lib.h>

// ─── Display controller ──────────────────────────────────────────────────────
// 0.91" panel = SSD1306, 128x32. There is no SH1106 option here: SH1106 is a
// 132x64 controller used on the 1.3" modules, so it cannot appear on a 0.91"
// panel. (The 1.3"/128x64 variant this project originally speced is where that
// choice mattered — see docs/04-hardware-bom.md.)
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

#define OLED_ADDR   0x3C
#define I2C_SDA_GPIO  21
#define I2C_SCL_GPIO  22

// ─── Pin assignments — mirror of docs/05-pin-mapping.md ──────────────────────
#define RESET_BTN_GPIO      34   // input-only, NO internal pull — 10k external
                                 // pull-up to 3V3 is required, see 05/06
#define STARTSTOP_GPIO       4
#define RELAY_GPIO          16
#define STATUS_LED_GPIO      2
// GPIO17 is reserved for a future buzzer in docs/05-pin-mapping.md. No #define
// here until something actually drives it — the reservation belongs in 05.

const bool RELAY_ACTIVE_LOW = true;   // confirm against your relay module

// ─── Channel configuration table ─────────────────────────────────────────────
// Single source of truth for pins, labels and values (NFR-6): adding, removing
// or re-pinning a channel is an edit to this array, nothing else.
struct CoinChannel {
  uint8_t           gpio;
  const char*       label;
  uint8_t           valuePHP;
  uint32_t          debounceMs;
  // Only the main loop reads and writes count; the ISR sets pending.
  uint32_t          count;
  volatile uint32_t lastEdgeMicros;   // ISR-private
  volatile bool     pending;          // ISR writes, loop reads and clears
};

CoinChannel channels[5] = {
  { 27, "New P1",  1,  25, 0, 0, false },
  { 26, "Old P1",  1,  25, 0, 0, false },
  { 25, "New P5",  5,  25, 0, 0, false },
  { 33, "Old P5",  5,  25, 0, 0, false },
  { 32, "P10",    10,  30, 0, 0, false },  // longer debounce: acceptor pulse
                                           // width differs from HW-201
};
const uint8_t NUM_CHANNELS = 5;
const uint8_t CH_P10       = 4;

// ─── ₱10 pulse-train decoding ────────────────────────────────────────────────
// docs/02-requirements.md assumes the acceptor is DIP-configured for exactly one
// pulse per ₱10 coin, which is the preferred setup. If calibration proves
// otherwise, set this to the confirmed pulse count — nothing else changes.
const uint8_t  P10_PULSES_PER_COIN = 1;
const uint32_t PULSE_TRAIN_GAP_MS  = 100;   // max gap within one coin's train
uint8_t  pulseTrainCount = 0;
uint32_t lastPulseMs     = 0;

// Auto-stop configuration: edit here and upload to change.
const bool AUTO_STOP_ENABLED = false;
const uint32_t AUTO_STOP_THRESHOLD_PCS[3] = {100, 100, 100}; // P1, P5, P10

// ─── Runtime state ───────────────────────────────────────────────────────────
bool     motorRunning    = false;
bool     autoStopTripped = false;   // drives the status LED blink
bool     dirty           = true;
bool     displayOk       = false;
uint32_t lastDisplayRetryMs = 0;
uint32_t lastLedToggleMs    = 0;
bool     ledState        = false;

// Top display row cycles through the channels — see updateDisplay().
uint8_t  dispChannel         = 0;
uint32_t lastChannelRotateMs = 0;
const uint32_t CHANNEL_ROTATE_MS = 1800;

uint32_t lastResetMs      = 0;
uint32_t lastStartStopMs  = 0;
const uint32_t RESET_DEBOUNCE_MS     = 200;
const uint32_t STARTSTOP_DEBOUNCE_MS = 200;

// ============================================================================
// Coin channels — ISR + polling
// ============================================================================

// IRAM_ATTR is mandatory: an ISR left in flash can be called while the flash
// cache is disabled by a competing SPI operation and will crash the chip.
// Nothing here may print, touch I2C, or delay (NFR-7).
void IRAM_ATTR onChannelEdge(void* arg) {
  CoinChannel* ch = static_cast<CoinChannel*>(arg);
  uint32_t now = micros();
  // Edges arriving faster than a coin can physically transit are electrical
  // bounce — rejected here so they never even reach the main loop. Note the
  // timestamp updates unconditionally: a continuing chatter burst keeps pushing
  // the deadline out, so a quiet gap is required before the next valid edge.
  if (now - ch->lastEdgeMicros >= (ch->debounceMs * 1000UL)) ch->pending = true;
  ch->lastEdgeMicros = now;
}

void setupChannels() {
  for (auto &ch : channels) {
    pinMode(ch.gpio, INPUT_PULLUP);
    attachInterruptArg(digitalPinToInterrupt(ch.gpio), onChannelEdge, &ch, FALLING);
  }
}

void pollChannels() {
  for (uint8_t i = 0; i < NUM_CHANNELS; i++) {
    CoinChannel &ch = channels[i];
    if (!ch.pending) continue;
    ch.pending = false;

    // The ₱10 acceptor is the one channel that may emit several pulses per
    // coin. This is compiled unconditionally rather than hidden behind an
    // `#if P10_PULSES_PER_COIN > 1`: with the count at 1 the logic degenerates
    // exactly to "one edge, one coin", so there is a single path that is always
    // built and always exercised — instead of a contingency branch that nobody
    // runs until the day calibration says the acceptor is multi-pulse, which is
    // precisely when you do not want its first-ever execution.
    if (i == CH_P10) {
      uint32_t now = millis();
      if (now - lastPulseMs > PULSE_TRAIN_GAP_MS) pulseTrainCount = 0;  // new train
      lastPulseMs = now;
      if (++pulseTrainCount < P10_PULSES_PER_COIN) continue;            // mid-train
      pulseTrainCount = 0;
    }

    ch.count++;
    dirty = true;
  }
}

uint32_t computeTotalPHP() {
  uint32_t total = 0;
  for (auto &ch : channels) total += ch.count * ch.valuePHP;
  return total;
}

void resetCounts() {
  for (auto &ch : channels) ch.count = 0;
  pulseTrainCount = 0;
  dirty = true;
}

// ============================================================================
// Motor / relay
// ============================================================================

// Single choke point: the physical button and the auto-stop
// monitor all go through these, never digitalWrite(RELAY_GPIO) directly, so
// motorRunning stays a reliable single source of truth.
void motorInit() {
  pinMode(RELAY_GPIO, OUTPUT);
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? HIGH : LOW);   // de-energized
  motorRunning = false;
}

void startMotor() {
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? LOW : HIGH);
  motorRunning = true;
  autoStopTripped = false;   // FR-15: resuming never touches counts, but it
                             // does clear the tripped indication
  dirty = true;
}

void stopMotor() {
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? HIGH : LOW);
  motorRunning = false;
  dirty = true;
}

// ============================================================================
// Auto-stop monitor (FR-13)
// ============================================================================
// Groups are by denomination VALUE, not by sensor channel: new and old coins of
// the same value share one threshold.
//   0 = P1  (channels 0 + 1)
//   1 = P5  (channels 2 + 3)
//   2 = P10 (channel 4)
uint32_t groupPcs(uint8_t group) {
  switch (group) {
    case 0: return channels[0].count + channels[1].count;
    case 1: return channels[2].count + channels[3].count;
    case 2: return channels[4].count;
  }
  return 0;
}

void autoStopCheck() {
  if (!AUTO_STOP_ENABLED || !motorRunning) return;
  for (uint8_t g = 0; g < 3; g++) {
    if (groupPcs(g) >= AUTO_STOP_THRESHOLD_PCS[g]) {
      stopMotor();
      autoStopTripped = true;
      break;   // one trip is enough
    }
  }
}

// ============================================================================
// Buttons — polled, not interrupt-driven (a human press has no real-time need)
// ============================================================================
void pollResetButton() {
  if (digitalRead(RESET_BTN_GPIO) == LOW) {
    uint32_t now = millis();
    if (now - lastResetMs > RESET_DEBOUNCE_MS) resetCounts();
    lastResetMs = now;   // refreshed while held, so one press = one action
  }
}

void pollStartStopButton() {
  if (digitalRead(STARTSTOP_GPIO) == LOW) {
    uint32_t now = millis();
    if (now - lastStartStopMs > STARTSTOP_DEBOUNCE_MS) {
      motorRunning ? stopMotor() : startMotor();
    }
    lastStartStopMs = now;
  }
}

// ============================================================================
// Status LED — solid while the motor runs, blinking after an auto-stop trip
// ============================================================================
void serviceStatusLed() {
  if (autoStopTripped) {
    uint32_t now = millis();
    if (now - lastLedToggleMs >= 250) {
      lastLedToggleMs = now;
      ledState = !ledState;
      digitalWrite(STATUS_LED_GPIO, ledState);
    }
    return;
  }
  // Only write when it actually changes — the previous version re-asserted the
  // same level on every loop pass, thousands of times a second, for nothing.
  if (ledState != motorRunning) {
    ledState = motorRunning;
    digitalWrite(STATUS_LED_GPIO, ledState);
  }
}

// ============================================================================
// Display
// ============================================================================
bool oledPresent() {
  Wire.beginTransmission(OLED_ADDR);
  return Wire.endTransmission() == 0;
}

void initDisplay() {
  if (!oledPresent()) { displayOk = false; return; }
  u8g2.begin();
  u8g2.setBusClock(400000);
  displayOk = true;
  dirty = true;
}

// 128x32 leaves room for two text rows, not six. Five labelled counts AND a
// prominent total cannot be legible at once on this panel, so the split is:
// the total is ALWAYS on screen in the large font (it is the number an operator
// watches climb from across the room), and the narrow top row rotates through
// the five channels, one clearly labelled at a time. FR-6 is still satisfied —
// every per-denomination count is displayed during the rotation.
void updateDisplay() {
  if (!displayOk) return;
  uint32_t total = computeTotalPHP();
  u8g2.clearBuffer();

  // Top row: one channel, spelled out. 6x10 baseline 9 occupies y 0..9.
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.setCursor(0, 9);
  u8g2.printf("%s: %lu", channels[dispChannel].label,
              (unsigned long)channels[dispChannel].count);

  // Bottom row: the running total, large. 10x20 baseline 31 occupies y 12..31,
  // so it clears the row above. "P1234567" is 80 px and the badge 30 px, which
  // still fits the 128 px width with room to spare.
  u8g2.setFont(u8g2_font_10x20_tf);
  u8g2.setCursor(0, 31);
  u8g2.printf("P%lu", (unsigned long)total);

  u8g2.setFont(u8g2_font_5x7_tf);
  const char* badge = motorRunning ? "[RUN]" : (autoStopTripped ? "[AUTO]" : "[STOP]");
  u8g2.setCursor(128 - (int)strlen(badge) * 5, 31);
  u8g2.print(badge);

  u8g2.sendBuffer();   // the only I2C-heavy call in the program, and it is
                       // confined to the main loop (NFR-7)
}

void serviceDisplay() {
  uint32_t now = millis();
  if (!displayOk) {
    // Retry every ~2 s without ever blocking coin counting — a dead OLED must
    // not stop the machine from counting money.
    if (now - lastDisplayRetryMs >= 2000) { lastDisplayRetryMs = now; initDisplay(); }
    return;
  }
  // Rotate the labelled channel row on its own timer. This is why the display
  // cannot redraw on `dirty` alone any more — with no coins arriving, nothing
  // would ever set dirty and the top row would freeze on one channel.
  if (now - lastChannelRotateMs >= CHANNEL_ROTATE_MS) {
    lastChannelRotateMs = now;
    dispChannel = (dispChannel + 1) % NUM_CHANNELS;
    dirty = true;
  }
  if (dirty) { updateDisplay(); dirty = false; }
}

// ============================================================================
// setup / loop — boot order per docs/07-firmware-design.md
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println(F("\n=== Coin Counter (ESP32) ==="));

  Wire.begin(I2C_SDA_GPIO, I2C_SCL_GPIO);
  Wire.setClock(400000);
  initDisplay();                        // non-fatal on failure; retried in loop()
  if (!displayOk) Serial.println(F("[OLED] not found at 0x3C — will retry, counting continues"));

  setupChannels();

  pinMode(RESET_BTN_GPIO, INPUT);       // GPIO34 is input-only and has NO
                                        // internal pull-up — the 10k external
                                        // pull-up from docs/06 is what holds
                                        // this line idle-HIGH. INPUT_PULLUP
                                        // here would be silently ignored.
  pinMode(STARTSTOP_GPIO, INPUT_PULLUP);
  pinMode(STATUS_LED_GPIO, OUTPUT);
  digitalWrite(STATUS_LED_GPIO, LOW);

  motorInit();                          // relay de-energized before anything
                                        // else can touch it

  resetCounts();
  updateDisplay();
  Serial.println(F("Ready."));
}

void loop() {
  pollChannels();
  pollResetButton();
  pollStartStopButton();
  autoStopCheck();
  serviceStatusLed();
  serviceDisplay();
  // No delay() — the loop must spin fast enough to service ISR-set flags
  // promptly (NFR-3).
}
