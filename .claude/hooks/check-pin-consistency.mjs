#!/usr/bin/env node
// Validates that every doc and firmware file agrees with the pin-mapping single
// source of truth in docs/05-pin-mapping.md.
//
// Usage:
//   node .claude/hooks/check-pin-consistency.mjs --all          scan all docs + firmware
//   node .claude/hooks/check-pin-consistency.mjs <file> [...]   scan specific files
//   (no args) read a Claude Code PostToolUse hook payload from stdin
//
// Exit code is always 0 — findings are advisory, emitted as hook JSON on stdout
// when run as a hook, or as plain text when run with file arguments.

import { readFileSync, existsSync } from 'node:fs';
import { join, relative, resolve, sep } from 'node:path';
import { execFileSync } from 'node:child_process';

const ROOT = resolve(new URL('../..', import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
const CANON_DOC = join(ROOT, 'docs', '05-pin-mapping.md');

// ── ESP32 pin classes (see docs/05-pin-mapping.md "GPIO Selection Rules Applied")
const STRAPPING = new Set([0, 2, 5, 12, 15]);
const INPUT_ONLY = new Set([34, 35, 36, 39]);

// Signal keywords → the row in the canonical table they refer to. Keys are regexes
// matched case-insensitively against a line; values match the canonical Signal cell.
const SIGNALS = [
  { re: /new\s*(?:₱|P)\s*1\b/i, row: /new ₱1/i, name: 'New ₱1 sensor' },
  { re: /old\s*(?:₱|P)\s*1\b/i, row: /old ₱1/i, name: 'Old ₱1 sensor' },
  { re: /new\s*(?:₱|P)\s*5\b/i, row: /new ₱5/i, name: 'New ₱5 sensor' },
  { re: /old\s*(?:₱|P)\s*5\b/i, row: /old ₱5/i, name: 'Old ₱5 sensor' },
  { re: /(?:₱|P)\s*10\b/i, row: /₱10 pulse acceptor/i, name: '₱10 acceptor' },
  { re: /reset\s*(?:button|btn)/i, row: /reset button/i, name: 'Reset button' },
  { re: /start\s*\/?\s*stop\s*(?:button|btn)/i, row: /start\/stop button/i, name: 'Start/Stop button' },
  { re: /relay/i, row: /relay control/i, name: 'Relay control' },
  { re: /\bSDA\b/, row: /OLED SDA/i, name: 'OLED SDA' },
  { re: /\bSCL\b/, row: /OLED SCL/i, name: 'OLED SCL' },
  { re: /status\s*LED/i, row: /status LED/i, name: 'Status LED' },
  { re: /buzzer/i, row: /buzzer/i, name: 'Buzzer (reserved)' },
];

// Firmware constants whose value must equal a canonical GPIO.
const CONSTANTS = [
  { re: /\bRELAY_GPIO\s*=\s*(\d+)/, row: /relay control/i, name: 'RELAY_GPIO' },
  { re: /\bSTARTSTOP_GPIO\s*=\s*(\d+)/, row: /start\/stop button/i, name: 'STARTSTOP_GPIO' },
  { re: /\bRESET_BTN_GPIO\s*=\s*(\d+)/, row: /reset button/i, name: 'RESET_BTN_GPIO' },
  { re: /\bBUZZER_GPIO\s*=\s*(\d+)/, row: /buzzer/i, name: 'BUZZER_GPIO' },
];

function parseCanonical() {
  const text = readFileSync(CANON_DOC, 'utf8');

  // Pin Assignment Table: | Signal | GPIO | ... |
  const pins = [];
  for (const line of text.split('\n')) {
    const cells = line.split('|').map((c) => c.trim());
    if (cells.length < 4) continue;
    const gpio = /^GPIO\s?(\d+)$/i.exec(cells[2]);
    if (!gpio) continue;
    pins.push({ signal: cells[1], gpio: Number(gpio[1]) });
  }

  // Channel → Denomination Map: | index | label | gpio | value |
  const channels = [];
  const mapSection = text.split('## Channel → Denomination Map')[1] ?? '';
  for (const line of mapSection.split('\n## ')[0].split('\n')) {
    const cells = line.split('|').map((c) => c.trim());
    if (cells.length < 6) continue;
    if (!/^\d+$/.test(cells[1]) || !/^\d+$/.test(cells[3]) || !/^\d+$/.test(cells[4])) continue;
    channels.push({ index: Number(cells[1]), label: cells[2], gpio: Number(cells[3]), value: Number(cells[4]) });
  }
  return { pins, channels };
}

const canon = parseCanonical();
const gpioFor = (rowRe) => canon.pins.find((p) => rowRe.test(p.signal))?.gpio;

// A pin used against its hardware class. `pull` naming an external pull is fine —
// that is exactly how GPIO34 is made usable as the reset button.
function checkPinClass(n, gpio, direction, pull, add) {
  const wantsPullup = /INPUT_PULLUP|pull-?up/i.test(pull) && !/extern/i.test(pull);
  const wantsOutput = /\bOUTPUT\b|Digital out/i.test(direction);
  if (wantsPullup && INPUT_ONLY.has(gpio)) {
    add(n, `GPIO${gpio} is input-only with no internal pull — it needs an external pull-up`);
  }
  if (wantsOutput && INPUT_ONLY.has(gpio)) {
    add(n, `GPIO${gpio} is input-only and cannot drive an output`);
  }
  if (wantsPullup && STRAPPING.has(gpio)) {
    add(n, `GPIO${gpio} is a strapping pin — a sensor holding it at boot can block boot or flashing`);
  }
}

// Only structured lines pair a signal with a pin unambiguously: a table row, a
// pinout-diagram label, or a line of code. Prose cross-references ("same pattern as
// the reset button, but on GPIO4") legitimately name one signal next to another's
// pin, so they are not machine-checkable and are left alone.
const GPIO_REF = /GPIO\s?(\d+)(?![\dx])/gi;

function checkFile(file, findings) {
  const rel = relative(ROOT, file).split(sep).join('/');
  const isCanon = rel === 'docs/05-pin-mapping.md';
  const isSource = /\.(ino|cpp|c|h|hpp)$/i.test(rel);
  const text = readFileSync(file, 'utf8');
  const lines = text.split('\n');
  const add = (line, msg) => findings.push({ file: rel, line, msg });

  // Compare one (signal text, gpio) pairing against the canonical table.
  const checkPairing = (n, signalText, gpio, where) => {
    for (const sig of SIGNALS) {
      if (!sig.re.test(signalText)) continue;
      const want = gpioFor(sig.row);
      if (want === undefined || want === gpio) continue;
      add(n, `${where} pairs ${sig.name} with GPIO${gpio}, but 05-pin-mapping.md assigns it GPIO${want}`);
    }
  };

  let inFence = false;
  lines.forEach((raw, i) => {
    const n = i + 1;
    if (/^\s*```/.test(raw)) {
      inFence = !inFence;
      return;
    }
    const line = raw;

    // 1. Markdown table row: | Signal | GPIOn | Direction | Pull | ... |
    //    Only cells 1-4 are authoritative; GPIOs named in the Notes cell are
    //    cross-references, not assignments, so they are ignored.
    const cells = line.trim().startsWith('|') ? line.split('|').map((c) => c.trim()) : null;
    const rowGpio = cells && cells.length >= 4 ? /^GPIO\s?(\d+)$/i.exec(cells[2]) : null;
    if (rowGpio) {
      const gpio = Number(rowGpio[1]);
      checkPairing(n, cells[1], gpio, 'this row');
      checkPinClass(n, gpio, cells[3] ?? '', cells[4] ?? '', add);
    }

    // 2. Pinout-diagram labels inside a fence: GPIO27 ──┤10 (Sensor1: New P1)
    if (inFence && !isSource) {
      // The gap may not cross another GPIO reference — the diagram has two columns
      // per line, so a greedy gap would pair the left pin with the right pin's label.
      for (const m of line.matchAll(/GPIO\s?(\d+)(?![\dx])((?:(?!GPIO)[^(\n])*)\(([^)]*)\)/g)) {
        checkPairing(n, m[3], Number(m[1]), 'this diagram label');
      }
    }

    // 3. Firmware constants must match the canonical table.
    for (const c of CONSTANTS) {
      const m = c.re.exec(line);
      if (!m) continue;
      const want = gpioFor(c.row);
      if (want !== undefined && Number(m[1]) !== want) {
        add(n, `${c.name} = ${m[1]} but 05-pin-mapping.md assigns GPIO${want}`);
      }
    }

    // 4. Channel table entries in firmware: { gpio, "label", value, ... }
    const chan = /\{\s*(\d+)\s*,\s*"([^"]*)"\s*,\s*(\d+)/.exec(line);
    if (chan && !isCanon) {
      const gpio = Number(chan[1]);
      const value = Number(chan[3]);
      const c = canon.channels.find((x) => x.gpio === gpio);
      if (!c) {
        add(n, `channel entry uses GPIO${gpio}, which is not in the Channel → Denomination Map`);
      } else if (c.value !== value) {
        add(n, `channel GPIO${gpio} (${c.label}) is worth ₱${c.value} in 05-pin-mapping.md, but this entry says ${value}`);
      }
      checkPairing(n, chan[2], gpio, 'this channel entry');
    }

    // 5. pinMode(pin, MODE) in code.
    const pm = /pinMode\s*\(\s*(?:GPIO\s?)?(\d+)\s*,\s*(\w+)/i.exec(line);
    if (pm) checkPinClass(n, Number(pm[1]), pm[2], pm[2], add);
  });

  // 5. A file that changes the canonical doc's own tables: re-state the table sizes.
  if (isCanon && canon.channels.length !== 5) {
    add(1, `Channel → Denomination Map has ${canon.channels.length} rows; the firmware declares channels[5]`);
  }
}

function targets(args) {
  if (args.includes('--all')) {
    const out = [];
    for (const pat of ['docs', 'firmware', 'src', 'README.md']) {
      const p = join(ROOT, pat);
      if (!existsSync(p)) continue;
      try {
        // --others --exclude-standard so new, not-yet-committed docs are checked too.
        const found = execFileSync('git', ['ls-files', '--cached', '--others', '--exclude-standard', pat], {
          cwd: ROOT,
          encoding: 'utf8',
        });
        out.push(...found.split('\n').filter(Boolean).map((f) => join(ROOT, f)));
      } catch {
        out.push(p);
      }
    }
    return out;
  }
  return args.map((a) => resolve(ROOT, a));
}

const WATCHED = /(^|\/)(docs\/.*\.md|README\.md|.*\.(ino|cpp|h|hpp|c))$/i;

function main() {
  const args = process.argv.slice(2);
  const fromHook = args.length === 0;
  let files;

  if (fromHook) {
    let payload = {};
    try {
      payload = JSON.parse(readFileSync(0, 'utf8') || '{}');
    } catch {
      return;
    }
    const f = payload.tool_response?.filePath ?? payload.tool_input?.file_path;
    if (!f) return;
    const rel = relative(ROOT, resolve(f)).split(sep).join('/');
    if (rel.startsWith('..') || !WATCHED.test(rel)) return;
    // A change to the canonical doc can invalidate any other file, so re-scan everything.
    files = rel === 'docs/05-pin-mapping.md' ? targets(['--all']) : [resolve(f)];
  } else {
    files = targets(args);
  }

  const findings = [];
  for (const f of files) {
    if (!existsSync(f)) continue;
    try {
      checkFile(f, findings);
    } catch (err) {
      findings.push({ file: relative(ROOT, f), line: 0, msg: `could not check: ${err.message}` });
    }
  }

  if (!fromHook) {
    if (!findings.length) {
      console.log(`pin-consistency: OK (${files.length} file(s) checked against docs/05-pin-mapping.md)`);
      return;
    }
    for (const f of findings) console.log(`${f.file}:${f.line}: ${f.msg}`);
    console.log(`\n${findings.length} finding(s). docs/05-pin-mapping.md is the single source of truth.`);
    return;
  }

  if (!findings.length) return;
  const body = findings.map((f) => `- ${f.file}:${f.line} — ${f.msg}`).join('\n');
  process.stdout.write(
    JSON.stringify({
      systemMessage: `Pin-mapping check: ${findings.length} inconsistency(ies) with docs/05-pin-mapping.md`,
      hookSpecificOutput: {
        hookEventName: 'PostToolUse',
        additionalContext:
          `Pin-mapping consistency check found ${findings.length} conflict(s) with docs/05-pin-mapping.md ` +
          `(the single source of truth for GPIO assignments):\n${body}\n` +
          `Fix the edited file to match the canonical table, or — if the pin assignment itself is changing — ` +
          `update docs/05-pin-mapping.md first and then every file that repeats the old value.`,
      },
    })
  );
}

main();
