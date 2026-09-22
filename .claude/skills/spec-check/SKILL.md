---
name: spec-check
description: Verify that a change to the Coin-Counter docs or firmware still agrees with the pin-mapping single source of truth and the rest of the spec set. Use after editing anything in docs/, before committing a doc or firmware change, when adding or moving a GPIO/sensor channel, or when asked to "check the docs", "check the pinout", or "is this consistent".
---

# Spec consistency check

This repo is a spec set for one machine: 12 cross-referencing docs, and (once it
exists) firmware that must match them. The same facts — GPIO numbers, denomination
values, auto-stop group indices, requirement IDs — are repeated across many files, so
a single-file edit is how the spec goes wrong.

`docs/05-pin-mapping.md` is the **single source of truth** for every GPIO assignment.
`docs/07-firmware-design.md`'s `channels[]` array derives from its Channel →
Denomination Map. When those disagree, 05 is right and the other file is wrong —
unless the user is deliberately changing the pinout, in which case 05 changes first
and every repeater follows.

## 1. Run the mechanical check

```bash
node .claude/hooks/check-pin-consistency.mjs --all
```

Or on specific files: `node .claude/hooks/check-pin-consistency.mjs docs/06-circuit-wiring.md`

It checks, against 05's tables: signal↔GPIO pairings in markdown table rows, pinout
diagram labels, firmware `*_GPIO` constants, `channels[]` entries (GPIO **and** ₱
value), `pinMode` calls, and ESP32 pin-class misuse (a pull-up on an input-only pin,
a sensor on a strapping pin, an output on an input-only pin).

It deliberately does **not** check prose, because prose legitimately names one signal
beside another's pin ("same pattern as the reset button, but on GPIO4"). Flagging
those would make the check noise. That is what step 2 is for.

## 2. Check by reading what the script cannot

Only for the files the change actually touches:

- **Prose GPIO mentions.** Grep the changed area for `GPIO` and confirm each mention
  still matches 05. This is where real drift hides.
- **Denomination values.** Five channels, values ₱1/₱1/₱5/₱5/₱10. Defaults appear in
  three places that must agree: 05's Channel → Denomination Map, `channels[]` in 07,
  and `settings.multiplier[]`'s default `{1,1,5,5,10}` in 07.
- **Auto-stop group indices.** 0 = ₱1 (channels 0+1), 1 = ₱5 (channels 2+3), 2 = ₱10
  (channel 4). Used in 07's `groupPcs()`, `thresholdPcs[3]`, and 11's admin API.
- **Requirement IDs.** FR-*/NFR-* cited in 03, 07, and 11 must exist in
  `docs/02-requirements.md` with the meaning the citing text claims.
- **Cross-doc links.** Relative links between docs resolve, and a new doc is listed in
  the README table.
- **Mains safety.** Any change touching the relay, the hopper motor, or 220V wiring
  must keep its pointer to `docs/12-mains-electrical-safety.md`, and must not describe
  a GPIO as switching mains directly — GPIO16 drives an opto-isolated relay input and
  never touches the 220V side.

## 3. Report

State what you checked and what you found. For each finding give the file, the line,
the conflicting values, and which file you believe is wrong. Fix inconsistencies in
the repeating file, not in 05 — unless the pinout itself is changing, then update 05
first and propagate. If a finding is a script false positive, say so and fix the
script rather than editing correct prose to satisfy it.
