// ESP32-WROOM-32 DevKit: four HW-201 sensors, Serial Monitor at 115200 baud.
// All VCC -> 3V3, all GND -> GND; OUT -> GPIO33, GPIO25, GPIO26, GPIO27 respectively.
// 0.96-inch SSD1306 I2C OLED (128x64): SDA -> GPIO21, SCL -> GPIO22.
// Coin-slot pulse -> GPIO32 through a 3.3V-safe interface (never direct 5V/12V).
// GPIO4 button: short press toggles relay GPIO16; hold 2s resets counts.
// Button connects GPIO4 to GND; INPUT_PULLUP removes the external resistor.
// Send r over Serial to reset counts without changing the relay.
#include <Wire.h>
#include <U8g2lib.h>

const uint8_t I2C_SDA_GPIO = 21;
const uint8_t I2C_SCL_GPIO = 22;
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
bool displayReady = false;
uint8_t displayCell = 0;
uint64_t displayedValues[6] = {0, 0, 0, 0, 0, 0};
const uint32_t DEBOUNCE_MS = 5;
const uint32_t REPORT_INTERVAL_MS = 1000;

const uint8_t RESET_BTN_GPIO = 4; // Internal pull-up; button to GND.
const uint32_t RESET_HOLD_MS = 2000;
const uint32_t BUTTON_DEBOUNCE_MS = 30;
int resetRawState = HIGH;
int resetStableState = HIGH;
uint32_t resetEdgeMs = 0;
uint32_t resetPressMs = 0;
bool resetHoldTriggered = false;
bool buttonArmed = false; // A button held during boot must be released first.
const uint8_t BUTTON_NONE = 0;
const uint8_t BUTTON_TOGGLE_RELAY = 1;
const uint8_t BUTTON_RESET = 2;

const uint8_t RELAY_GPIO = 16;
const bool RELAY_ACTIVE_LOW = false; // BC547 SSR driver: LOW = OFF at startup, HIGH = ON.
bool relayOn = false;

void setRelay(bool enabled) {
  digitalWrite(RELAY_GPIO, (enabled != RELAY_ACTIVE_LOW) ? HIGH : LOW);
  relayOn = enabled;
}

void setupRelay() {
  // Preload the inactive level before enabling the output, then assert it.
  digitalWrite(RELAY_GPIO, RELAY_ACTIVE_LOW ? HIGH : LOW);
  pinMode(RELAY_GPIO, OUTPUT);
  setRelay(false);
}

struct Sensor {
  uint8_t gpio;
  const char* label;
  uint8_t multiplier;
  int lastRawState;
  int stableState;
  uint32_t lastChangeMs;
  uint32_t count;
  bool changed;
};

// Coin-slot settings: confirm these against the acceptor configuration.
const uint8_t COINSLOT_GPIO = 32;
const uint8_t COINSLOT_VALUE_PHP = 10; // One accepted pulse adds P10.
const uint8_t COINSLOT_PULSES_PER_COIN = 1;
const uint32_t COINSLOT_MIN_PULSE_GAP_US = 30000;
const uint32_t COINSLOT_TRAIN_GAP_US = 250000;
static_assert(COINSLOT_PULSES_PER_COIN > 0, "Pulse count must be positive");
static_assert(COINSLOT_TRAIN_GAP_US > COINSLOT_MIN_PULSE_GAP_US, "Invalid pulse timing");
const uint8_t IR_SENSOR_COUNT = 4;
const uint8_t COINSLOT_INDEX = 4;
portMUX_TYPE pulseMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t pendingCoins = 0;
volatile uint32_t acceptedPulses = 0;
volatile uint32_t lastPulseUs = 0;
volatile uint8_t pulsesInTrain = 0;
uint32_t reportedPulses = 0;

// Interrupt capture preserves coin-slot pulses while OLED/Serial is busy.
void IRAM_ATTR onCoinSlotPulse() {
  const uint32_t now = micros();
  portENTER_CRITICAL_ISR(&pulseMux);
  const uint32_t gap = now - lastPulseUs;
  if (gap >= COINSLOT_MIN_PULSE_GAP_US) {
    if (gap > COINSLOT_TRAIN_GAP_US) pulsesInTrain = 0;
    lastPulseUs = now;
    acceptedPulses = acceptedPulses + 1;
    pulsesInTrain = pulsesInTrain + 1;
    if (pulsesInTrain >= COINSLOT_PULSES_PER_COIN) {
      pulsesInTrain = 0;
      pendingCoins = pendingCoins + 1;
    }
  }
  portEXIT_CRITICAL_ISR(&pulseMux);
}

Sensor sensors[] = {
  {33, "P1 New", 1, HIGH, HIGH, 0, 0, false},
  {25, "P1 Old", 1, HIGH, HIGH, 0, 0, false},
  {26, "P5 New", 5, HIGH, HIGH, 0, 0, false},
  {27, "P5 Old", 5, HIGH, HIGH, 0, 0, false},
  {COINSLOT_GPIO, "Slot", COINSLOT_VALUE_PHP, HIGH, HIGH, 0, 0, false},
};
const uint8_t SENSOR_COUNT = sizeof(sensors) / sizeof(sensors[0]);
uint32_t lastReportMs = 0;

uint64_t totalPHP() {
  uint64_t total = 0;
  for (const auto &sensor : sensors) total += (uint64_t)sensor.count * sensor.multiplier;
  return total;
}

void pollCoinSlot() {
  portENTER_CRITICAL(&pulseMux);
  const uint32_t coins = pendingCoins;
  const uint32_t pulses = acceptedPulses;
  pendingCoins = 0;
  portEXIT_CRITICAL(&pulseMux);
  Sensor &slot = sensors[COINSLOT_INDEX];
  slot.changed = coins != 0 || pulses != reportedPulses;
  reportedPulses = pulses;
  slot.count += coins;
  slot.lastRawState = digitalRead(COINSLOT_GPIO);
  slot.stableState = slot.lastRawState;
}

void resetCounts() {
  portENTER_CRITICAL(&pulseMux);
  pendingCoins = 0;
  acceptedPulses = 0;
  pulsesInTrain = 0;
  // Keep lastPulseUs so a reset cannot turn contact bounce into another coin.
  portEXIT_CRITICAL(&pulseMux);
  reportedPulses = 0;
  for (auto &sensor : sensors) sensor.count = 0;
}

// A short press is acted on at release, so starting a long hold never
// toggles the relay. All timing is non-blocking and uses unsigned differences.
uint8_t pollButtonAction(uint32_t now) {
  const int raw = digitalRead(RESET_BTN_GPIO);
  if (raw != resetRawState) {
    resetRawState = raw;
    resetEdgeMs = now;
  }
  if (raw != resetStableState && now - resetEdgeMs >= BUTTON_DEBOUNCE_MS) {
    resetStableState = raw;
    if (raw == LOW) {
      resetPressMs = resetEdgeMs;
      resetHoldTriggered = false;
    } else {
      if (!buttonArmed) {
        buttonArmed = true;
        return BUTTON_NONE;
      }
      if (resetHoldTriggered) {
        resetHoldTriggered = false;
        return BUTTON_NONE;
      }
      // Use the start of the release edge, excluding release debounce time.
      return resetEdgeMs - resetPressMs >= RESET_HOLD_MS
          ? BUTTON_RESET : BUTTON_TOGGLE_RELAY;
    }
  }
  if (buttonArmed && resetStableState == LOW && raw == LOW &&
      !resetHoldTriggered && now - resetPressMs >= RESET_HOLD_MS) {
    resetHoldTriggered = true;
    return BUTTON_RESET;
  }
  return BUTTON_NONE;
}

void printReading(uint8_t index) {
  const Sensor &sensor = sensors[index];
  Serial.printf("S%u %s GPIO%u raw=%d | %s | count=%lu x%u = P%llu",
                (unsigned int)(index + 1), sensor.label, (unsigned int)sensor.gpio,
                sensor.lastRawState, sensor.stableState == LOW ? "DETECTED" : "CLEAR",
                (unsigned long)sensor.count, (unsigned int)sensor.multiplier,
                (unsigned long long)((uint64_t)sensor.count * sensor.multiplier));
  if (index == COINSLOT_INDEX) Serial.printf(" | pulses=%lu", (unsigned long)reportedPulses);
  Serial.println();
}

void printAllReadings() {
  for (uint8_t i = 0; i < SENSOR_COUNT; i++) printReading(i);
  Serial.printf("TOTAL: P%llu | RELAY: %s\n", (unsigned long long)totalPHP(), relayOn ? "ON" : "OFF");
}

// Row-major grid: P1 New / P1 Old, P5 Old / P5 New, P10 / Total.
// The second display row changes presentation order only, not sensor wiring.
const uint8_t DISPLAY_SENSOR_INDEX[5] = {0, 1, 3, 2, 4};
const char* DISPLAY_LABELS[6] = {"P1 New", "P1 Old", "P5 Old", "P5 New", "P10", "Total"};

uint64_t displayValue(uint8_t cell) {
  return cell == 5 ? totalPHP() : sensors[DISPLAY_SENSOR_INDEX[cell]].count;
}

void drawCell(uint8_t cell) {
  const uint8_t x = (cell % 2) * 64;
  const uint8_t y = (cell / 2) * 21;
  const uint8_t height = cell >= 4 ? 22 : 21;
  oled.setDrawColor(0);
  oled.drawBox(x, y, 64, height);
  oled.setDrawColor(1);
  oled.setFont(u8g2_font_5x7_tf);
  oled.setCursor(x + 2, y + 7);
  if (cell < 5) {
    oled.printf("%s x %u", DISPLAY_LABELS[cell],
                (unsigned int)sensors[DISPLAY_SENSOR_INDEX[cell]].multiplier);
  } else {
    oled.print(DISPLAY_LABELS[cell]);
  }

  char text[24];
  snprintf(text, sizeof(text), "%llu", (unsigned long long)displayValue(cell));
  oled.setFont(u8g2_font_8x13_tf);
  if (oled.getStrWidth(text) > 60) oled.setFont(u8g2_font_6x10_tf);
  if (oled.getStrWidth(text) > 60) oled.setFont(u8g2_font_5x7_tf);
  oled.setCursor(x + 2, y + 20);
  oled.print(text);
}

void setupDisplay() {
  Wire.begin(I2C_SDA_GPIO, I2C_SCL_GPIO);
  Wire.setTimeOut(20);
  // Probe the two common SSD1306 addresses before initializing the display.
  uint8_t address = 0;
  for (uint8_t candidate = 0x3C; candidate <= 0x3D; candidate++) {
    Wire.beginTransmission(candidate);
    if (Wire.endTransmission() == 0) { address = candidate; break; }
  }
  if (address == 0) {
    Serial.println("OLED not found at 0x3C/0x3D. Serial counting remains active.");
    return;
  }
  oled.setI2CAddress(address << 1); // U8g2 expects the shifted address.
  oled.setBusClock(400000);
  oled.begin();
  oled.clearBuffer();
  for (uint8_t cell = 0; cell < 6; cell++) drawCell(cell);
  oled.sendBuffer();
  displayReady = true;
  Serial.printf("SSD1306 128x64 initialized at 0x%02X.\n", (unsigned int)address);
}

void serviceDisplay() {
  if (!displayReady) return;
  const uint8_t cell = displayCell;
  displayCell = (displayCell + 1) % 6;
  const uint64_t value = displayValue(cell);
  if (displayedValues[cell] == value) return;
  displayedValues[cell] = value;
  drawCell(cell);
  // I2C writes cover whole 8-pixel tiles. Adjacent pixels come from the
  // unchanged framebuffer, so all six cells remain visible during updates.
  const uint8_t y = (cell / 2) * 21;
  const uint8_t bottom = cell >= 4 ? 64 : y + 21;
  const uint8_t firstTile = y / 8;
  const uint8_t tileRows = (bottom + 7) / 8 - firstTile;
  oled.updateDisplayArea((cell % 2) * 8, firstTile, 8, tileRows);
}

void setup() {
  setupRelay(); // Relay OFF before display initialization or other work.
  Serial.begin(115200);
  setupDisplay();
  pinMode(RESET_BTN_GPIO, INPUT_PULLUP);
  resetRawState = digitalRead(RESET_BTN_GPIO);
  resetStableState = resetRawState;
  buttonArmed = resetRawState == HIGH;
  resetEdgeMs = millis();
  for (auto &sensor : sensors) {
    pinMode(sensor.gpio, INPUT_PULLUP);
    sensor.lastRawState = digitalRead(sensor.gpio);
    sensor.stableState = sensor.lastRawState;
    sensor.lastChangeMs = millis();
  }
  lastPulseUs = micros() - COINSLOT_MIN_PULSE_GAP_US;
  attachInterrupt(digitalPinToInterrupt(COINSLOT_GPIO), onCoinSlotPulse, FALLING);
  Serial.println("\nFour HW-201 sensors + coin-slot GPIO32, with peso multipliers");
  Serial.printf("Coin slot: %u pulse(s)/coin, P%u/coin\n",
                (unsigned int)COINSLOT_PULSES_PER_COIN, (unsigned int)COINSLOT_VALUE_PHP);
  Serial.println("Button: short press = relay ON/OFF; hold 2s = reset counts. Serial r = reset.");
  Serial.println("IR: one piece per detection. Coin slot: falling-edge pulse train.");
  printAllReadings();
}

void loop() {
  const uint32_t now = millis();
  // Poll the four IR channels; GPIO32 is captured by its interrupt only.
  for (uint8_t i = 0; i < IR_SENSOR_COUNT; i++) {
    Sensor &sensor = sensors[i];
    const int rawState = digitalRead(sensor.gpio);
    sensor.changed = false;
    if (rawState != sensor.lastRawState) {
      sensor.lastRawState = rawState;
      sensor.lastChangeMs = now;
    }
    // A held object counts once. Clear the sensor before the next detection.
    if (rawState != sensor.stableState && now - sensor.lastChangeMs >= DEBOUNCE_MS) {
      sensor.stableState = rawState;
      if (sensor.stableState == LOW) sensor.count++;
      sensor.changed = true;
    }
  }

  pollCoinSlot();

  const uint8_t buttonAction = pollButtonAction(now);
  if (buttonAction == BUTTON_TOGGLE_RELAY) {
    setRelay(!relayOn);
    Serial.printf("RELAY: %s\n", relayOn ? "ON" : "OFF");
  }
  bool resetRequested = buttonAction == BUTTON_RESET;
  if (Serial.available() > 0) {
    const char command = Serial.read();
    resetRequested = resetRequested || command == 'r' || command == 'R';
  }
  if (resetRequested) {
    resetCounts();
    Serial.println("All counts reset.");
  }

  // Report all channels every second, even when another channel is busy.
  if (resetRequested || now - lastReportMs >= REPORT_INTERVAL_MS) {
    printAllReadings();
    lastReportMs = now;
  } else {
    for (uint8_t i = 0; i < SENSOR_COUNT; i++) {
      if (sensors[i].changed) printReading(i);
    }
  }
  serviceDisplay();
}
