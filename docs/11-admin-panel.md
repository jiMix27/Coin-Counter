# Standalone Operation

The local admin panel has been removed from the firmware. Operation uses the
OLED, physical Start/Stop button, and reset button.

Coin values are defined in `channels[]`. Auto-stop is configured using
`AUTO_STOP_ENABLED` (default `false`) and `AUTO_STOP_THRESHOLD_PCS`
(default `{100, 100, 100}` for P1, P5, P10) in the sketch.
Changes require compiling and uploading the firmware.
