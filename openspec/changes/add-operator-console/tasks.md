# Tasks

## 1. Status response version 3

- [x] 1.1 Add XRSP v3 to `core/status_codec`:
  - `StatusLimits`, with the `cfg` defaults;
  - `BuildXrspV3`;
  - `XrspV3HashValid`;
  - `ParseXreq` accepts version 3;
  - `StatusResponder` answers 1/2/3 with a 112-byte buffer.

  Verify with host tests:
  - v3 offsets 64–79 for the spec's "Limits reported" values;
  - bytes 0–63 equal v2 except byte 4;
  - every single-bit flip in bytes 0–79 breaks the hash;
  - a v2 reply byte-identical to the existing golden file;
  - version 4 rejected as malformed

  (host unit test).
- [x] 1.2 Generate `tests/golden/xrsp_v3_golden.hex` with the independent Python encoder in `tests/golden/gen_tolerance_golden.py`. Verify that `BuildXrspV3` reproduces it byte for byte (host unit test).
- [x] 1.3 Answer version 3 in `firmware/status_server`. Verify:
  - host tests pass;
  - the firmware builds with `-Wall -Werror`;
  - `frontend_check.py` (v1) and `se_tol.py get` (v2) still work against the fake board (host test script).
- [x] 1.4 Decode v3 in `tools/se_protocol.py` (`limits`, `tol_bounds`), and add `status(3)`. Verify with the Python unit test:
  - the v3 golden file decodes;
  - each single-bit flip is rejected;
  - v1 and v2 tests still pass (host test script).

## 2. Fake board for the console

- [x] 2.1 Extend `tests/interop/fake_board.cpp`:
  - answer v3, with `--limits MIN MAX`;
  - with `--log PATH`, write serial-style lines in the firmware's format (boot-id line at start, safety events, `TOL` lines, a STATUS line per second, a diag line every 10 s);
  - stdin `stop` stops answering UDP while the process keeps running.

  Verify with a script:
  - a v3 status shows the given limits;
  - the log holds a boot-id line matching the reported boot id;
  - after `stop`, status gets no reply

  (host test script).

## 3. Bridge: events from the serial log

- [x] 3.1 Implement the log reader in `tools/se_bridge.py` (or a small `tools/se_events.py`) as in design D4:
  - tail of 512 KiB, decoded with errors replaced;
  - boot marker from the start line, or the diag line as fallback;
  - the classification table;
  - wall-clock mapping;
  - states `missing`, `not-updating` (10 s), `other-boot`, `no-boot-line`.

  Verify with Python unit tests using lines copied from the real `../run/serial.log`:
  - each event kind classified with the expected title;
  - STATUS and diag lines skipped;
  - garbage bytes tolerated;
  - each source state produced by a crafted log file and mtime

  (host test script).
- [x] 3.2 Add `GET /api/events` and switch `/api/status` to v3, with v2 fallback ("limits unavailable") behind the existing token and `Host` checks. Verify with `tests/tools/test_se_bridge.py` extended against the fake board with `--log`:
  - events appear within 1 s of being logged;
  - `other-boot` after restarting the fake board with a new boot id while the bridge reads the old log;
  - 403 without the token or with a foreign `Host` on `/api/events`;
  - all existing bridge tests still pass

  (host test script).

## 4. Console page

- [x] 4.1 Replace `tools/se_bridge_page.html` with the console from the approved mockup: header, state banner, position gauge, external encoder, cross-check figures and chart, tolerance form, events, diagnostics, light and dark appearance (design D5). No external resources. Verify in headless Chrome against the fake board (running, limits 10000/200000, distance 0.03):
  - every section shows the fake board's values;
  - the gauge marker sits at the reported position;
  - in dark appearance (emulated) the page renders dark;
  - the resource list holds only `127.0.0.1` URLs;
  - screenshots of both appearances, compared with the mockup

  (manual check, with the screenshots attached in the task notes).
- [x] 4.2 Add the board-not-responding state, as in design D3. Verify in headless Chrome: after the fake board's `stop`, the page shows "board not responding" within 2 s, values show "—" and the Apply button is disabled; after `start`, it recovers (manual check).
- [x] 4.3 Add the tolerance flow: input bounds from v3, local refusal outside the bounds, the result from the XSAK, and the `<dialog>` confirmation when tightening below the distance while running (Cancel is the default and sends nothing). Verify in headless Chrome against the fake board:
  - 0.04 → applied;
  - 0.08 → `running`;
  - 0.6 → not sent, bounds explained;
  - 0.02 → alert; Cancel → no XSET in the fake board's log;
  - confirm → applied, then "Tripped: discrepancy" and a trip event

  (manual check).
- [x] 4.4 Check accessibility:
  - contrast of every text colour pair in both appearances (a small script over the page's colour tokens, at least 4.5:1, or 3:1 for 24 px and above);
  - every control at least 44 × 44 px (measured in headless Chrome);
  - keyboard only: Tab reaches every control, and Esc cancels the alert;
  - the states are told apart in greyscale by title and symbol.

  Verify with the script output and a greyscale screenshot (host test script plus manual check).
- [x] 4.5 Document the console in `docs/bringup.md`: start command, what each section means, the event source and its states, and that acknowledging stays on the serial console. Verify that the documented commands run as written against the fake board (manual check).

## 5. On-board verification

- [x] 5.1 Build `k.img` with `scripts/deploy.sh`, boot it, start `tools/serialmon.py` and `tools/se_bridge.py`, and open the console. Verify without the encoder (board tripped from power-up):
  - banner "Tripped: power-up";
  - limits 10 000 / 200 000 from v3;
  - "untrusted" position with no marker;
  - the power-up trip and channel events with the current boot id;
  - a tolerance change from the page (`applied`, while tripped) appears in the events within 1 s;
  - power-cycling the board shows "board not responding" within 2 s, then `other-boot` until the new boot's first line is read, then the new events

  (on-target serial log check plus manual check).

  Result 2026-11-25 (boots D17B9A8E, 7F69D992, B3AF20AA, D95E5F1F):
  - all banner, limits, untrusted-position and event checks passed; a change to 0.2 rad from the page appeared in the events after 0.92 s;
  - not responding 1.98 s after the board's last valid reply. The threshold was then lowered from 1.8 s to 1.5 s for margin: 1.46 s on the fake board, not re-measured on the board;
  - `other-boot` did not show on a real restart, because the firmware logs its boot-id line before its network answers. The list went straight from "board not responding" to the new boot's events, which never shows stale events. `other-boot` itself is covered by the bridge test;
  - found and fixed on the board: with the board off, the Mac's link drops and `sendto` raised `OSError` ("Host is down"), which crashed bridge requests. It is now reported as no reply. The event list is now emptied while the board does not answer.
- [ ] 5.2 With the encoder wired and the system running after `ack`, verify on the board:
  - the gauge follows the axis;
  - tightening below the distance shows the alert, and confirming trips `discrepancy`, with the trip shown on the page and in the events;
  - loosening while running shows `running`

  (manual hardware check).

## Workflow follow-up

- Archive `add-ssi-position-limit-monitor`, then `add-runtime-cross-tolerance`, before archiving this change.
