/* ============================================================================
 * coin-counter.ino — ESP32-WROOM-32 DevKit
 * ----------------------------------------------------------------------------
 * Philippine peso coin counting machine. A mechanical sorter routes coins by
 * diameter into 5 lanes; 4 HW-201 break-beam sensors and 1 universal coin-slot
 * pulse acceptor report them. Counts and the PHP total show on a 0.91" 128x32
 * I2C OLED, and an always-on WiFi AP serves a live admin panel. A relay switches a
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
 * Libraries: U8g2, ArduinoJson, plus built-in Wire / WiFi / WebServer /
 * Preferences. U8g2 is used per 07's recommendation — it carries the 128x32
 * SSD1306 constructor and the compact fonts this small panel needs.
 * ==========================================================================*/

#include <Wire.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>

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
  // `count` is NOT volatile: the ISR never touches it. The ISR only raises
  // `pending`; the main loop is the sole reader and writer of `count`, and the
  // web handlers run inside webServer.handleClient() on that same loop. Marking
  // it volatile bought nothing, blocked optimisation, and made `count++` a
  // deprecated volatile read-modify-write under C++20.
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

// ─── Persisted settings (NVS) ────────────────────────────────────────────────
Preferences prefs;

struct Settings {
  uint8_t  multiplier[NUM_CHANNELS];   // default {1,1,5,5,10}
  bool     autoStopEnabled;            // default false
  uint32_t thresholdPcs[3];            // 0 = P1 group, 1 = P5, 2 = P10
} settings;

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

// ─── WiFi AP + web server ────────────────────────────────────────────────────
const char* AP_SSID     = "CoinCounter";
const char* AP_PASSWORD = "changeme123";   // WPA2 needs >= 8 chars.
                                           // CHANGE THIS BEFORE DEPLOYMENT —
                                           // it is the only access control on
                                           // a panel that can start a 220V
                                           // motor (NFR-10, see 11's security
                                           // notes).
WebServer webServer(80);

// ============================================================================
// Settings — load / save
// ============================================================================
void loadSettings() {
  prefs.begin("coincounter", /*readOnly=*/false);
  char key[8];
  for (uint8_t i = 0; i < NUM_CHANNELS; i++) {
    snprintf(key, sizeof(key), "mult%u", i);
    settings.multiplier[i] = prefs.getUChar(key, channels[i].valuePHP);
  }
  settings.autoStopEnabled = prefs.getBool("autoStop", false);
  for (uint8_t i = 0; i < 3; i++) {
    snprintf(key, sizeof(key), "thr%u", i);
    settings.thresholdPcs[i] = prefs.getUInt(key, 100);
  }
  // Apply loaded multipliers onto the live channel table so the rest of the
  // firmware only ever reads channels[].valuePHP.
  for (uint8_t i = 0; i < NUM_CHANNELS; i++) channels[i].valuePHP = settings.multiplier[i];
}

// Only ever called from POST /api/settings/save — never on a timer, never on
// each in-memory edit (NFR-11, flash wear).
void saveSettings() {
  char key[8];
  for (uint8_t i = 0; i < NUM_CHANNELS; i++) {
    snprintf(key, sizeof(key), "mult%u", i);
    prefs.putUChar(key, settings.multiplier[i]);
  }
  prefs.putBool("autoStop", settings.autoStopEnabled);
  for (uint8_t i = 0; i < 3; i++) {
    snprintf(key, sizeof(key), "thr%u", i);
    prefs.putUInt(key, settings.thresholdPcs[i]);
  }
}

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

// Single choke point: the physical button, the web panel and the auto-stop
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
  if (!settings.autoStopEnabled || !motorRunning) return;
  for (uint8_t g = 0; g < 3; g++) {
    if (groupPcs(g) >= settings.thresholdPcs[g]) {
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
// every per-denomination count is displayed — and the web panel shows all five
// simultaneously for anyone who needs them side by side.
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
// Admin panel — see docs/11-admin-panel.md
// ============================================================================
static const char ADMIN_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Coin Counter - Admin</title><style>
body{font-family:system-ui,sans-serif;margin:0;padding:12px;background:#111;color:#eee}
h1{font-size:18px;margin:0 0 12px}
.card{background:#1c1c1c;border:1px solid #333;border-radius:8px;padding:12px;margin-bottom:12px}
.row{display:flex;align-items:center;gap:8px;margin:6px 0}
.row span.lbl{width:70px}.row span.cnt{width:56px;text-align:right;font-variant-numeric:tabular-nums}
input[type=number]{width:70px;background:#000;color:#eee;border:1px solid #444;border-radius:4px;padding:4px}
button{background:#2d6cdf;color:#fff;border:0;border-radius:6px;padding:8px 14px;font-size:14px}
button.stop{background:#c0392b}
.badge{padding:3px 9px;border-radius:99px;font-size:12px;font-weight:600}
.run{background:#1e7d34}.halt{background:#555}.auto{background:#b8860b}
.bar{height:8px;background:#333;border-radius:4px;overflow:hidden;flex:1}
.bar>i{display:block;height:100%;background:#2d6cdf}
.total{font-size:30px;font-weight:700;text-align:center;padding:6px 0}
</style></head><body>
<h1>Coin Counter &mdash; Admin</h1>

<div class="card">
  <div class="row">Motor: <span id="mb" class="badge halt">&hellip;</span>
    <button id="mt" onclick="toggleMotor()">Start</button></div>
  <div class="row"><label><input type="checkbox" id="as" onchange="draft()"> Auto-Stop enabled</label></div>
</div>

<div class="card" id="chs"></div>

<div class="card" id="grps"></div>

<div class="card"><div class="total" id="tot">&#8369;0</div></div>

<div class="card" style="text-align:center">
  <button onclick="save()">SAVE SETTINGS</button>
  <button class="stop" onclick="zero()">RESET COUNTS</button>
  <div id="msg" style="font-size:12px;color:#888;margin-top:8px"></div>
</div>

<script>
const KEYS=['newP1','oldP1','newP5','oldP5','p10'], GK=['p1','p5','p10'];
let running=false, built=false;

function build(d){
  document.getElementById('chs').innerHTML = d.channels.map((c,i)=>
    `<div class="row"><span class="lbl">${c.label}</span>
     <span class="cnt" id="c${i}">0</span> &times; &#8369;
     <input type="number" id="m${i}" min="1" max="255" value="${c.value}" onchange="draft()"></div>`).join('');
  document.getElementById('grps').innerHTML = GK.map(g=>
    `<div class="row"><span class="lbl">&#8369;${g.slice(1)} grp</span>
     <span class="cnt" id="g${g}">0</span> /
     <input type="number" id="t${g}" min="1" value="100" onchange="draft()"> pcs
     <span class="bar"><i id="b${g}" style="width:0%"></i></span></div>`).join('');
  built=true;
}

async function poll(){
  try{
    const d = await (await fetch('/api/status')).json();
    if(!built) build(d);
    d.channels.forEach((c,i)=>{
      document.getElementById('c'+i).textContent = c.count;
      const m=document.getElementById('m'+i); if(document.activeElement!==m) m.value=c.value;
    });
    running = d.motorRunning;
    const mb=document.getElementById('mb');
    mb.textContent = running?'RUNNING':'STOPPED';
    mb.className = 'badge '+(running?'run':'halt');
    document.getElementById('mt').textContent = running?'Stop':'Start';
    document.getElementById('mt').className = running?'stop':'';
    const a=document.getElementById('as'); if(document.activeElement!==a) a.checked=d.autoStop.enabled;
    GK.forEach(g=>{
      const pcs=d.autoStop.groupPcs[g], thr=d.autoStop.thresholds[g];
      document.getElementById('g'+g).textContent=pcs;
      const t=document.getElementById('t'+g); if(document.activeElement!==t) t.value=thr;
      document.getElementById('b'+g).style.width=Math.min(100,thr?pcs/thr*100:0)+'%';
    });
    document.getElementById('tot').innerHTML='&#8369;'+d.totalPHP;
  }catch(e){}
}

function body(){
  const m={},t={};
  KEYS.forEach((k,i)=>m[k]=+document.getElementById('m'+i).value);
  GK.forEach(g=>t[g]=+document.getElementById('t'+g).value);
  return {multipliers:m, autoStop:{enabled:document.getElementById('as').checked, thresholds:t}};
}
const post=(u,b)=>fetch(u,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b||{})});
function note(s){const m=document.getElementById('msg');m.textContent=s;setTimeout(()=>m.textContent='',2500);}

async function draft(){ await post('/api/settings', body()); note('Applied (not yet saved to flash)'); }
async function save(){ await post('/api/settings', body()); await post('/api/settings/save'); note('Saved to flash'); }
async function toggleMotor(){ await post('/api/motor',{action: running?'stop':'start'}); poll(); }
async function zero(){ await post('/api/reset'); poll(); note('Counts zeroed'); }

poll(); setInterval(poll, 1000);
</script></body></html>)HTML";

void handleRoot() {
  webServer.send_P(200, "text/html", ADMIN_HTML);
}

void handleStatus() {
  JsonDocument doc;
  JsonArray arr = doc["channels"].to<JsonArray>();
  for (uint8_t i = 0; i < NUM_CHANNELS; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["label"] = channels[i].label;
    o["count"] = channels[i].count;
    o["value"] = channels[i].valuePHP;
  }
  doc["totalPHP"]     = computeTotalPHP();
  doc["motorRunning"] = motorRunning;
  JsonObject as = doc["autoStop"].to<JsonObject>();
  as["enabled"] = settings.autoStopEnabled;
  as["tripped"] = autoStopTripped;
  JsonObject th = as["thresholds"].to<JsonObject>();
  th["p1"]  = settings.thresholdPcs[0];
  th["p5"]  = settings.thresholdPcs[1];
  th["p10"] = settings.thresholdPcs[2];
  JsonObject gp = as["groupPcs"].to<JsonObject>();
  gp["p1"]  = groupPcs(0);
  gp["p5"]  = groupPcs(1);
  gp["p10"] = groupPcs(2);

  String out;
  serializeJson(doc, out);
  webServer.send(200, "application/json", out);
}

// Partial bodies are allowed — omitted fields keep their current in-memory
// value. In-memory draft only; nothing reaches flash until /api/settings/save.
void handleSettings() {
  JsonDocument doc;
  if (deserializeJson(doc, webServer.arg("plain"))) {
    webServer.send(400, "application/json", "{\"error\":\"bad json\"}");
    return;
  }
  const char* keys[NUM_CHANNELS] = {"newP1", "oldP1", "newP5", "oldP5", "p10"};
  JsonObject m = doc["multipliers"];
  if (!m.isNull()) {
    for (uint8_t i = 0; i < NUM_CHANNELS; i++) {
      if (m[keys[i]].isNull()) continue;
      uint32_t v = m[keys[i]].as<uint32_t>();
      if (v < 1 || v > 255) continue;          // reject out-of-range silently
      settings.multiplier[i]  = (uint8_t)v;
      channels[i].valuePHP    = (uint8_t)v;    // live immediately (FR-11 draft)
    }
  }
  JsonObject as = doc["autoStop"];
  if (!as.isNull()) {
    if (!as["enabled"].isNull()) settings.autoStopEnabled = as["enabled"].as<bool>();
    JsonObject th = as["thresholds"];
    if (!th.isNull()) {
      const char* gk[3] = {"p1", "p5", "p10"};
      for (uint8_t g = 0; g < 3; g++) {
        if (th[gk[g]].isNull()) continue;
        uint32_t v = th[gk[g]].as<uint32_t>();
        if (v >= 1) settings.thresholdPcs[g] = v;
      }
    }
  }
  dirty = true;
  webServer.send(200, "application/json", "{\"ok\":true}");
}

void handleSettingsSave() {
  saveSettings();
  webServer.send(200, "application/json", "{\"ok\":true,\"saved\":true}");
}

void handleMotor() {
  JsonDocument doc;
  if (deserializeJson(doc, webServer.arg("plain"))) {
    webServer.send(400, "application/json", "{\"error\":\"bad json\"}");
    return;
  }
  const char* action = doc["action"] | "";
  if      (!strcmp(action, "start")) startMotor();
  else if (!strcmp(action, "stop"))  stopMotor();
  else { webServer.send(400, "application/json", "{\"error\":\"action must be start or stop\"}"); return; }
  webServer.send(200, "application/json", "{\"ok\":true}");
}

void handleReset() {
  resetCounts();
  webServer.send(200, "application/json", "{\"ok\":true}");
}

void setupWiFiAP() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  Serial.printf("[AP] SSID '%s'  ->  http://%s/\n", AP_SSID, WiFi.softAPIP().toString().c_str());

  webServer.on("/",                   HTTP_GET,  handleRoot);
  webServer.on("/api/status",         HTTP_GET,  handleStatus);
  webServer.on("/api/settings",       HTTP_POST, handleSettings);
  webServer.on("/api/settings/save",  HTTP_POST, handleSettingsSave);
  webServer.on("/api/motor",          HTTP_POST, handleMotor);
  webServer.on("/api/reset",          HTTP_POST, handleReset);
  webServer.begin();
}

// ============================================================================
// setup / loop — boot order per docs/07-firmware-design.md
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println(F("\n=== Coin Counter (ESP32) ==="));

  loadSettings();                       // before setupChannels(), so the channel
                                        // table already carries saved multipliers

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

  setupWiFiAP();

  resetCounts();
  updateDisplay();
  Serial.println(F("Ready."));
}

void loop() {
  pollChannels();
  pollResetButton();
  pollStartStopButton();
  autoStopCheck();
  webServer.handleClient();
  serviceStatusLed();
  serviceDisplay();
  // No delay() — the loop must spin fast enough to service ISR-set flags
  // promptly (NFR-3, NFR-12).
}
