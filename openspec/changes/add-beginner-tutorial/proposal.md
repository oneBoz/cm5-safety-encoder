# Proposal

## Why

A student new to the CM5 has to piece together how this board boots and is driven from scattered material: `docs/bringup.md`, `docs/setup-mac.md`, the U-Boot settings in `docs/board/`, and the Circle samples. The material lists *what* to type, but not *why*: what U-Boot does at each step, what the board's settings mean, how a Circle app becomes `k.img`, and how the UART and the two Ethernet ports fit together. Every trap this project hit, from the cable in the wrong port to `reset` hanging and TFTP needing `usb start`, was learned by losing time. A beginner building a safety device should be able to go from "board on the desk" to "I understand how this monitor boots, talks and fails safe" in a guided order.

## What Changes

- A beginner tutorial in `docs/tutorial/`, as a ladder of eight lessons, L0 to L7. Each lesson adds one new piece, which the student sees working before moving on:
  - **L0** the map;
  - **L1** hearing the board over the UART;
  - **L2** driving U-Boot, read-only;
  - **L3** a first Circle app (`01-gpiosimple`, ACT LED);
  - **L4** talking over the UART;
  - **L5** Ethernet, in U-Boot and in Circle (`46-dualethernet`);
  - **L6** making an image permanent on the eMMC;
  - **L7** a tour of this safety device.
- Each lesson uses one fixed template: goal, what you need, concept, steps, expected serial output, "if not" fixes from this project's real failures, a safety note, and self-check questions.
- An illustrated overview page, `docs/tutorial/index.html`: the system map, the boot chain, the lesson ladder with links, and the safety ideas. The page holds no commands; every command lives in the Markdown lessons.
- A link from `README.md`.
- Effect on the safe state and on fault reaction: **none**. This is documentation only. No firmware, tool or configuration changes, and no spec-level behaviour change (`skip_specs: true`). The tutorial teaches the existing safe-state rules, which are unchanged: de-energise to trip, latched trips, power-up tripped, `ack` only from the serial console, and the watchdog.

Out of scope:
- Building U-Boot itself (the `../uboot` fork and its `bootcircle` command). The tutorial uses the U-Boot already on the board.
- Windows-first lessons. Lessons are written for the Mac station, with short Windows notes pointing to `docs/setup-windows.md`.
- Changing any board setting as part of a lesson, except L6's eMMC switch. That step sits behind an explicit "the board is shared: agree with its other users first" step, and L2 stays read-only.
- Encoder and relay wiring detail: L7 points to `docs/wiring.html` rather than repeating it.
- Any claim of certification. The tutorial states that this is an educational demonstrator, not a certified safety device.

## Capabilities

### New Capabilities
- None. Documentation only.

### Modified Capabilities
- None. This change sets `skip_specs: true`.

## Impact

- New files: `docs/tutorial/index.html` and `docs/tutorial/L0-*.md` to `L7-*.md`.
- Edited: `README.md` (a link). `docs/bringup.md` and `docs/setup-mac.md` may get "see the tutorial" pointers.
- No code, build or board changes. Writing the lessons needs board time: each lesson's steps are run on the CM5, so the expected output shown is real.
