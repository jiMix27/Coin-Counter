# Four HW-201 Sensors + Universal Coin Slot + OLED

Board: ESP32-WROOM-32 DevKit. Display: 0.96-inch I2C SSD1306, 128x64.
The existing sketch filename is retained for the current Arduino IDE tab.

## Inputs and coin values

| Channel | Coin | Signal pin | Pesos per coin |
|---------|------|------------|----------------|
| S1 | New 1 peso | GPIO33 | 1 |
| S2 | Old 1 peso | GPIO25 | 1 |
| S3 | New 5 pesos | GPIO26 | 5 |
| S4 | Old 5 pesos | GPIO27 | 5 |
| S5 / Slot | Pulse credit (1 pulse = P10) | GPIO32 | 10 |

HW-201 VCC pins share ESP32 3V3; GND pins share ESP32 GND.
Each OUT has its own signal pin. Each IR detection adds one piece;
the peso amount is count multiplied by the channel value.

## Shared button and relay

Use a normally-open momentary push button:

```text
GPIO4 ---- BUTTON ---- GND
```

GPIO4 uses INPUT_PULLUP; no external resistor is needed for the button.
For a four-leg tactile button, use contacts that connect only when pressed.

- Short press and release: toggle relay ON/OFF once. Counts are preserved.
- Hold for 2 seconds: reset all counts, pulse credits and total once. The
  relay keeps its current state. Releasing a long press does not toggle it.
- A button held during startup is ignored until released.
- Serial `r` still resets counts without changing relay state.

The button has 30 ms debounce. Change RESET_HOLD_MS to adjust the 2-second
threshold. Counting continues during presses and holds.

| Relay module connection | ESP32 / supply |
|-------------------------|----------------|
| BC547 base through 1k resistor | GPIO16 |
| BC547 emitter and 5V supply GND | ESP32 GND |
| SSR input 3 (+) | 5V |
| SSR input 4 (-) | BC547 collector |
| BC547 base pull-down | 10k resistor to GND |

The current wiring uses a BC547 to switch the SSR DC control input.
RELAY_ACTIVE_LOW = false: GPIO16 LOW means OFF; HIGH means ON.
The sketch preloads LOW and enables the output as its first setup action,
before Serial or OLED initialization. Serial shows relay state.
The 10k base-to-GND pull-down keeps the transistor off while the GPIO is
high-impedance before setup runs; software alone cannot guarantee that interval.
Verify startup behavior with the AC load disconnected.

For a mains-powered hopper, use the isolated relay control side only and
follow [the mains wiring guide](../../docs/12-mains-electrical-safety.md).
This test sketch uses one GPIO4 button for both actions; the main firmware
has separate GPIO4 Start/Stop and GPIO34 reset buttons.

## Universal coin-slot input

GPIO32 expects an idle-HIGH, active-LOW pulse at 3.3V logic. Use an
opto-isolated or properly level-shifted output. Never wire a 5V/12V pulse
output directly to ESP32. Power the acceptor from its specified supply,
not the ESP32 3V3 rail.

For an optocoupler, connect the ESP32-side collector to GPIO32 with a
10k pull-up to 3V3, and emitter to ESP32 GND. The acceptor-side input and
current-limiting resistor must match the actual acceptor output; confirm its
model, supply and output type before wiring. See the optocoupler section in
[the wiring guide](../../docs/06-circuit-wiring.md#option-a--optocoupler-isolation-recommended).

Sketch defaults (confirm against the acceptor):

- `COINSLOT_VALUE_PHP = 10`: each accepted pulse adds P10.
- `COINSLOT_PULSES_PER_COIN = 1`: each accepted pulse increments the slot count once.
- `COINSLOT_MIN_PULSE_GAP_US = 30000`: reject edges less than 30 ms after
  the previous accepted falling edge.
- `COINSLOT_TRAIN_GAP_US = 250000`: a gap over 250 ms discards a previous
  incomplete pulse train before accepting a new one.

The slot count represents accepted pulses (peso credits), not physical coins.
For example, five valid pulses add P50, whether they come from one coin or
several coins. Configure the acceptor to output one pulse per 10 pesos.
GPIO32 uses an interrupt and protected pending counter so accepted pulses
can accumulate during OLED transfers or Serial output. Serial shows the
accepted pulse count for calibration. It is filtered, not an unfiltered edge count.

## OLED wiring and display

| OLED pin | ESP32 |
|----------|-------|
| VCC | 3V3 |
| GND | GND |
| SDA | GPIO21 |
| SCL | GPIO22 |

The sketch probes 0x3C and 0x3D at startup. If neither responds, Serial
counting continues. Reboot after correcting wiring. This assumes SSD1306
I2C 128x64; SH1106 or SPI modules need different configuration.

The OLED shows all six cells continuously in a two-column, three-row grid:

| Left column | Right column |
|-------------|--------------|
| P1 New x 1 (S1) | P1 Old x 1 (S2) |
| P5 Old x 5 (S4) | P5 New x 5 (S3) |
| P10 x 10 (slot pulses) | Total (pesos) |

Each sensor cell shows its label and configured multiplier above the count,
with larger 8x13 digits. The Total cell has no multiplier label. Long numbers
use a smaller font to fit within the cell. Sensor cells show counts; the
Total cell shows pesos after applying multipliers 1, 1, 5, 5 and 10.
P10 is the display label for the GPIO32 coin-slot input.

There is no rotation and no relay status on the OLED. Relay control and
Serial status remain available. Updating one changed cell at a time limits
I2C blocking; verify IR polling at actual coin speed.

## Upload and verify

1. Test the relay module with its switched load disconnected. Confirm the
   module polarity matches RELAY_ACTIVE_LOW and boot leaves it OFF.
2. Install **U8g2** from Library Manager. Open `single-sensor-test.ino`,
   select **ESP32 Dev Module**, select the board's COM port and upload.
3. Open Serial Monitor at **115200 baud**. Send `r` to clear all counts,
   accepted pulses, incomplete pulse train and peso total.
4. Trigger each IR sensor independently. S1/S2 should add P1 each;
   S3/S4 should add P5 each. Holding an object in place counts once.
5. Verify each valid slot pulse adds P10. Five pulses should add P50 and
   increase the slot count by five.
6. Test one coin per IR channel plus one slot pulse: the default total should be P22. Test repeated
   slot pulses while the display changes; check both counts and totals.
7. Short-press once: relay turns ON; short-press again: OFF. Counts remain.
8. Hold for 2 seconds with the relay OFF, then repeat with it ON: counts and
   total reset once, relay state stays unchanged, and release does not toggle.
   Add a pulse while still holding: it should count without another reset.
9. Release and repeat a short press to confirm the button rearms. Verify
   Serial r resets counts only. Power up holding the button, release it,
   and verify no relay activation occurs until a new short press.
   Reset between coins, not midway through a multi-pulse train.

A sensor already blocked at boot is not counted until cleared and detected
again. Adjust each HW-201 potentiometer if it stays detected without an object.

```sh
arduino-cli lib install U8g2
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/single-sensor-test
```
