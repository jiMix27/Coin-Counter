# Admin Panel (WiFi Access Point)

## Overview

The ESP32 hosts its own WiFi network (Access Point mode) at all times — there is no
router involved, and the AP is not bridged to the internet. Anyone who wants to view
or configure the machine connects their phone/laptop directly to this network.

| Setting | Value |
|---------|-------|
| Mode | WiFi AP (Access Point), always on from boot |
| SSID | `CoinCounter` (change in firmware before deployment) |
| Security | WPA2-PSK, password required (see NFR-10) |
| IP | ESP32 default AP IP, typically `192.168.4.1` |
| Admin page URL | `http://192.168.4.1/` |

## Pages / Endpoints

| Method | Path | Purpose |
|--------|------|---------|
| GET | `/` | Serves the admin HTML page (single page, embedded JS) |
| GET | `/api/status` | Returns live JSON: per-channel counts, total, motor running state, current settings. Polled by the page every ~1s. |
| POST | `/api/settings` | Accepts a JSON body with any subset of: 5 multiplier values, auto-stop enabled flag, 3 group thresholds. Applies as an **in-memory draft** immediately (affects live counting/display) but does **not** write to flash yet. |
| POST | `/api/settings/save` | Commits the current in-memory settings to NVS flash (calls `saveSettings()`). This is the only route that touches flash — see NFR-11. |
| POST | `/api/motor` | Body: `{"action": "start"}` or `{"action": "stop"}`. Calls the same `startMotor()`/`stopMotor()` used by the physical button. |
| POST | `/api/reset` | Zeroes all 5 counters (same effect as the physical reset button). |

### `GET /api/status` — example response

```json
{
  "channels": [
    { "label": "New P1", "count": 12, "value": 1 },
    { "label": "Old P1", "count": 8,  "value": 1 },
    { "label": "New P5", "count": 15, "value": 5 },
    { "label": "Old P5", "count": 6,  "value": 5 },
    { "label": "P10",    "count": 30, "value": 10 }
  ],
  "totalPHP": 470,
  "motorRunning": true,
  "autoStop": {
    "enabled": true,
    "tripped": false,
    "thresholds": { "p1": 100, "p5": 100, "p10": 100 },
    "groupPcs":   { "p1": 20,  "p5": 21,  "p10": 30  }
  }
}
```

`groupPcs` is included so the web UI can show a progress bar toward each threshold
without needing to recompute channel sums client-side.

`tripped` is true when the motor was stopped by `autoStopCheck()` rather than by a
button or by `POST /api/motor`. `motorRunning: false` alone cannot tell those apart, and
the operator's next action differs: a threshold trip means empty that lane or raise its
threshold, otherwise pressing Start just trips again on the next loop pass. Cleared by
any `startMotor()`, so it only ever describes the current stop.

### `POST /api/settings` — example request

```json
{
  "multipliers": { "newP1": 1, "oldP1": 1, "newP5": 5, "oldP5": 5, "p10": 10 },
  "autoStop": { "enabled": true, "thresholds": { "p1": 100, "p5": 100, "p10": 100 } }
}
```

Partial bodies are allowed — only the included fields are updated; omitted fields keep
their current in-memory value.

## Page Layout (conceptual — see implementation for exact markup)

```
┌─────────────────────────────────────────┐
│  Coin Counter — Admin                    │
├─────────────────────────────────────────┤
│  Motor: [ RUNNING ]     [ STOP ]         │
│  Auto-Stop: [x] Enabled                  │
├─────────────────────────────────────────┤
│  New ₱1   12  x ₱[1 ]   Old ₱1    8  x ₱[1 ] │
│  New ₱5   15  x ₱[5 ]   Old ₱5    6  x ₱[5 ] │
│  ₱10      30  x ₱[10]                    │
├─────────────────────────────────────────┤
│  ₱1 group:  20 / [100] pcs  ▓▓░░░░░░░░  │
│  ₱5 group:  21 / [100] pcs  ▓▓░░░░░░░░  │
│  ₱10 group: 30 / [100] pcs  ▓▓▓░░░░░░░  │
├─────────────────────────────────────────┤
│  TOTAL: ₱470                             │
├─────────────────────────────────────────┤
│              [ SAVE SETTINGS ]           │
└─────────────────────────────────────────┘
```

- Multiplier fields and threshold fields are editable `<input type=number>` elements;
  edits update local page state immediately and are sent via `POST /api/settings` on
  blur/change (so the OLED/live total reacts right away), but nothing reaches flash
  until "SAVE SETTINGS" is clicked.
- The Motor Running badge and Stop/Start button reflect `motorRunning` from
  `/api/status` and issue `/api/motor` on click — kept in sync with the physical
  button by always reading truth from the ESP32, never from local page state.

## Security Notes

- WPA2 password is required to join the AP at all (NFR-10) — this is the only access
  control; there is no separate login/auth on top of that once someone is on the
  network. Anyone who knows the WiFi password can view and change settings and
  start/stop the motor. Treat the WiFi password with the same care as a login
  credential.
- The AP is not bridged to any other network or the internet — an attacker would need
  to be within physical WiFi range and know the password to reach the admin panel at
  all.
- Because `/api/motor` can start a 220V motor, physically limit who has the WiFi
  password to the same people you'd trust with the physical Start/Stop button.
