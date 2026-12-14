# Tasks

## 1. Sender (D3, D4)

- [x] 1.1 In `tools/se_bridge_page.html`, route every test elevation set (the Set button, a row click, and later the handle) through one scheduler: one request in flight, at least 250 ms between requests, the latest wanted value only, nothing sent when it equals the last sent value. Keep the board's last confirmed target, and return the line to it on a failed request instead of hiding it. Verify with the existing `tests/tools/browser_check.py` manual-build checks (Set, 95° not sent, out-of-bounds, row click: all still pass) (host script check)

  Done 2026-12-14: Set, 95° not sent, out-of-bounds and row click checks all pass through the new sender.

## 2. Handle (D1, D2, D5, D6)

- [x] 2.1 Draw the handle in the map's left margin (pill, grip, readout label, transparent 44-unit hit area) and make the dashed target line follow it. Add drag with pointer capture, 0.1° snapping and travel clamping, Esc and `pointercancel` to cancel, and keep a click that ends a drag from also setting a row. Verify with `browser_check.py`, driving real mouse events through the DevTools protocol (spec "Drag the handle", "Drag past the travel", "Esc cancels a drag", "Esc with no drag"), counting the `TESTEL` lines in the fake board's log (host script check)

  Done 2026-12-14: drag 35.1→10 applied 10.0 at once on release; past the travel clamps at 0.0; Esc mid-drag sent only the first value (20.0) and the line returned to it; Esc with no drag sent nothing.

- [x] 2.2 Keyboard: `tabindex`, `role="slider"` and the aria values; Arrow Up/Down ±0.1°, Page Up/Down ±5°, clamped. Show and disable the handle exactly as the field is (D6). Verify with `browser_check.py` (spec "Keyboard", "Key at the end of the travel", "Handle absent on a normal build", the latter against the plain zone fake board and with the board stopped) (host script check)

  Done 2026-12-14: two Page Downs 45→35.0 applied in 0.27 s; Arrow Up 35.0→35.1; at 90 Page Up/Arrow Up sent nothing; no handle on the plain zone build; handle `off`, tabindex -1, with the field disabled while the board was stopped.

- [x] 2.3 Rate and failure checks in `browser_check.py`:
  - a 2 s continuous drag sends at most 9 requests, with the fake board's rate-limited count unchanged;
  - holding still for 2 s mid-drag sends nothing;
  - stopping the fake board mid-drag gives "not applied" within 1 s and the line back at the confirmed target.

  Add the handle's colours to `contrast_check.py`, and check its hit area is at least 44 × 44 px at 1280 px (host script check)

  Done 2026-12-14: 9 requests over a 2.00 s drag, minimum gap 250 ms, rate-limited count not raised; a 2 s hold sent 0; board stopped mid-drag → `Not applied` in 0.74 s, line back at 20.0. Hit area 44.7 × 44.7 px. Contrast: the pill fill is 2.87:1 on the dark card, so the pill has an `--orange` outline (5.28:1 light, 8.28:1 dark); grip and readout white on `--iorange` 5.28/5.92:1; focus ring 7.56/6.01:1. `browser_check.py` 73/73, pytools 79 + 54 OK, host tests 208, 0 failed.

## 3. Docs

- [x] 3.1 Describe the handle in `docs/bringup.md` §7.3: drag, Esc, keys, the 4-a-second limit, and that the cursor still shows the board. Verify by following the text against the manual fake board (manual check)

  Done 2026-12-14: §7.3 and docs/zones.md updated; each statement in the text is exercised by the `browser_check.py` drag-handle checks against the manual fake board.

## 4. On the board

- [x] 4.1 Build the manual test image (`make ZONE=1 EL_SOURCE=manual`, adding `DIAG=extfe` while the board's eth0 cable is missing) and boot it from RAM over TFTP. The firmware is unchanged by this change, and this image is never deployed as `k.img` or flashed. With the console open:
  - drag the handle from +45° through a zone edge and back;
  - check on the serial log that the `TESTEL` lines are at least 250 ms apart, that one `ZONE inhibit` and one `ZONE clear` appear per crossing, and that the `diag:` line shows `rate-limited 0`;
  - check that the cursor follows the board's elevation.

  (on-target serial log check and manual check in the browser)

  Done 2026-12-14 (boot id 3E3EC779, `manual-el-fe.img` 390728 B from RAM over TFTP, `+manual-el` and `TEST BUILD` lines, azimuth still at −77.8°, no trips during the run):
  - 26 `TESTEL` sets (gen 29–54), board-side gaps 258–6441 ms, at most 4 in any 1 s window;
  - drag up 10.4 → 44.4: one `ZONE inhibit` at el +24.1; drag down 44.2 → 10.5: one `ZONE clear` at el +22.0;
  - every `diag:` line `not applied 0 (... rate-limited 0, rejected 0)`; the user saw the cursor follow the handle.

  A first run with a 250 ms page gap gave board-side gaps down to 248 ms (the bridge's status request before each XSET adds jitter), so the page gap was raised to 260 ms (design D3). That run also tripped `discrepancy on az` before any set, because the azimuth moved (the known simulator follow lag), and was repeated with the shaft still.

## Workflow follow-up

- Archive after 4.1 passes; this syncs the five added requirements into `openspec/specs/manual-elevation-test-source`.
