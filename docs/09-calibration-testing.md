# Calibration & Testing

## 1. Sensor Polarity Verification (do this first, before flashing final firmware)

For each HW-201 and the acceptor's post-optocoupler signal:

1. Wire only VCC/GND/OUT to a multimeter (or ESP32 running a trivial
   `Serial.println(digitalRead(pin))` sketch on that one pin).
2. Note the idle reading.
3. Pass an object through the beam (or feed a test coin into the acceptor).
4. Confirm which state (HIGH/LOW) corresponds to "coin present."
5. All wiring/firmware in this doc set assumes **active-LOW** (idle HIGH via pull-up,
   pulses LOW on detection). If any sensor is reversed, either swap its interrupt edge
   in firmware (`FALLING` → `RISING`) or invert the module's onboard comparator
   trim-pot if it has one — do not mix polarity across channels without updating the
   channel table accordingly.

## 2. Acceptor Pulse Characterization

Using an oscilloscope or a cheap logic analyzer (e.g. a $10 USB analyzer + PulseView):

1. Feed 10 known ₱10 coins through the acceptor lane, one at a time, with a few
   seconds between each.
2. Capture the pulse waveform for each coin: pulse count per coin, pulse width, and
   inter-pulse gap (if more than 1 pulse/coin).
3. Confirm against the assumption in
   [02-requirements.md](02-requirements.md#assumptions) (single pulse/coin). If it's
   multi-pulse, record `PULSES_PER_COIN` and the max observed inter-pulse gap, and feed
   those into the pulse-train decoder in
   [07-firmware-design.md](07-firmware-design.md#pulse-train-decoding-p10-channel-if-acceptor-is-not-single-pulse-per-coin).
4. Record minimum and maximum pulse width across all 10 samples — this sets the lower
   bound for `debounceMs` on channel 4 (must be shorter than the shortest real pulse
   width, or real coins get rejected).

## 3. HW-201 Beam-Break Timing

For each of the 4 lanes:

1. Drop 20 coins of the correct denomination through the lane at a natural, unhurried
   cadence.
2. Log timestamps of every ISR-confirmed count (temporarily add
   `Serial.println(micros())` inside the debounce-confirmed branch).
3. Compute: (a) whether all 20 were counted (no misses), (b) whether any single coin
   produced 2 confirmed counts (double-count — reduce debounce window is wrong
   direction; you'd instead need to *increase* it, but first check for a physically
   bouncing/tumbling coin re-breaking the beam, which is a mechanical fix, not a
   firmware one).
4. Repeat at a faster cadence (2–3 coins/sec) to validate NFR-2. If misses appear at
   speed, check whether the chute allows coins to queue close enough together that two
   coins occupy the beam gap simultaneously — this is a mechanical spacing issue to fix
   in the sorter/chute, not something firmware debounce tuning can solve.

## 4. Debounce Window Tuning Procedure

Starting points are in the channel table
([07-firmware-design.md](07-firmware-design.md#channel-configuration-table)):
25 ms for HW-201 channels, 30 ms for the acceptor channel.

- If double-counts observed: increase that channel's `debounceMs` in increments of
  5 ms and retest step 3, until double-counts disappear **without** reintroducing
  missed coins at the target cadence (NFR-2).
- If missed coins observed at target cadence with no double-counts: the debounce
  window is not the bottleneck — check mechanical coin spacing/queuing first.

## 5. Accuracy Test (validates NFR-1)

1. Prepare a known batch: e.g. 20 New ₱1, 20 Old ₱1, 20 New ₱5, 20 Old ₱5, 20 ₱10 (100
   coins, known total = ₱20 + ₱20 + ₱100 + ₱100 + ₱200 = ₱440... adjust proportions to
   your actual test batch and compute expected total accordingly).
2. Feed the entire batch through at a natural cadence.
3. Compare the OLED's final per-channel counts and total against the known values.
4. Target: ≥99% per-channel accuracy (NFR-1). Any persistent miscount on one specific
   channel points to that lane's sensor polarity, debounce window, or mechanical
   sorting accuracy — isolate by testing that channel alone with 20+ coins.

## 6. Display Verification

1. Confirm controller identity (SH1106 vs SSD1306) via the back-of-board label or by
   trying both U8g2 constructors and observing which renders without a 2px horizontal
   offset/garbling (see note in
   [04-hardware-bom.md](04-hardware-bom.md#13-i2c-oled)).
2. Confirm I2C address via a standard I2C-scanner sketch (`0x3C` expected).
3. Time a full `sendBuffer()` call (wrap in `micros()` before/after) to confirm it's
   well under the 250 ms budget in NFR-3 — typical full-frame SSD1306/SH1106 I2C
   updates at 400 kHz are on the order of 15–25 ms, leaving comfortable margin.

## 7. Reset Button Test

1. Press-and-hold under 200 ms — should be ignored (bounce/incidental touch).
2. Clean single press — should zero all counters and redraw within one display cycle.
3. Rapid repeated presses — should not crash or corrupt the display buffer (check for
   any shared-state race between `pollResetButton()` and `pollChannels()`; both run in
   the same single-threaded `loop()`, so no locking is required as long as no other
   task/core touches `channels[]` — confirm this remains true if you later add
   FreeRTOS tasks on core 0/1).

## 8. Long-Run Soak Test

Run the machine idle (no coins) for 30+ minutes, watching for:
- Spurious counts from electrical noise (ambient light flicker on HW-201, motor noise
  from the coin acceptor's own mechanism if motorized) — if seen, revisit the
  optocoupler isolation and decoupling capacitors in
  [06-circuit-wiring.md](06-circuit-wiring.md).
- OLED I2C bus lockups (rare but possible with long/unshielded wiring) — if seen,
  shorten the I2C wiring, lower `Wire.setClock()` to 100 kHz, or add a bus-recovery
  routine that reinitializes `Wire` on repeated NACKs.
