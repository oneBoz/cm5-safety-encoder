# Design

## Context

- The zone map is an SVG drawn by `tools/se_bridge_page.html`. Its viewBox is 1000 units wide; the plot starts at x = 46 (`ZL`), and each 1° elevation row is 3 units tall (90 rows, 270 units). At the page's 1080 px maximum width, one unit is about 1 px.
- The manual elevation control (change `add-manual-elevation-test-input`, archived 2026-12-14) already has:
  - `testElReady()`, which says when a set may be sent (flag `0x10`, zone file loaded, board responding, not serial-only, nothing in flight);
  - `sendTestEl(deg)`, which posts `/api/test-el` and shows the reply;
  - a dashed target line (`#ztgt`), and click-a-row on the map.
- The board accepts at most 10 set requests a second in total (tolerance and test elevation together), and silently drops the rest.
- The bridge's set takes up to about 0.8 s to fail: a status request with a 0.2 s timeout, then up to 3 XSET tries of 0.2 s each.

## Goals / Non-Goals

**Goals:**
- One continuous drag (or key presses) walks the elevation through a zone edge.
- The requests stay well inside the board's 10-a-second limit.

**Non-Goals:**
- Changing the bridge, the protocol or the firmware.
- Predicting the board's position on the page: the cursor stays the board's report.

## Decisions

### D1. The handle sits on the elevation axis

- The handle is an SVG group drawn in the map's left margin, centred on the plot edge (x = `ZL`), at the y of its elevation:
  - an orange pill with a grip;
  - a readout label (`+52.3°`) next to it while it moves;
  - a transparent hit rectangle at least 44 units square, which is at least 44 px at the page's full width.
- The dashed target line (`#ztgt`) already spans the plot, and now follows the handle.
- Only the handle starts a drag. A press elsewhere on the map keeps today's click-a-row. A click that ends a drag is not treated as a row click (the click handler ignores targets inside the handle).
- *Alternative:* a vertical slider beside the map. Rejected (user's choice): it is further from the rows it sets.

### D2. Pointer events with capture

- `pointerdown` on the handle calls `setPointerCapture`, so the drag continues outside the SVG.
- `pointermove` maps the pointer's y through `getScreenCTM().inverse()`, clamps it to the plot and converts it to elevation. The value is rounded to 0.1° and clamped to the travel.
- `pointerup` ends the drag; `pointercancel` acts like Esc.
- Single pointer only: a second pointer is ignored while one drag is active.

### D3. One sender, one request in flight, at most 4 a second

- All test elevation sets go through one small scheduler: the Set button, a row click, the handle and keys.
- It keeps:
  - `wanted`: the latest value asked for;
  - `inFlight`: whether a request is in flight;
  - `lastSentAt`: when the last request went out;
  - `lastSent`: the value of that request.
- **When it sends:** when nothing is in flight, `wanted` differs from `lastSent`, and at least 260 ms have passed since `lastSentAt`. Otherwise it sets a timer for the remaining time, or waits for the reply.
- So the handle sends at most 4 a second, and the final value goes out at most 260 ms after the last move, plus one round trip: well inside the 1 s bound.
- **Set button and row clicks:** they use the same path, so a Set during a drag cannot overlap a handle request. Clicking Set right after an earlier Set may wait up to 260 ms; it is still shown within 1 s.
- **Why 260, not 250:** the spec bounds the gap at 250 ms. On the bench (4.1 first run, 2026-12-14) the board's `TESTEL` timestamps came 248–255 ms apart with a 250 ms page gap: the bridge's status request before each XSET adds a few ms of jitter. 260 ms keeps the board-side gap above 250 ms, at 3.8 requests a second.
- **Budget:** 4 a second leaves 6 for tolerance changes and retries. A request with no reply is retried by the bridge up to 3 times, so one failing request uses at most 3 of the 10.
- *Alternative:* send only on release. Rejected: the point is to watch the inhibit change while dragging.

### D4. What the line shows

- **While moving:** the handle's value, which is the pending target.
- **Otherwise:** the board's last confirmed target, from the last `applied` (or refused) reply.
- **Esc, `pointercancel` or a failed request:** drops the pending value and moves the line back to the confirmed target.
- Requests already sent are not undone: the board may be slewing to a value sent earlier in the drag. That value is then the confirmed target, and the cursor shows where the board really is.

### D5. Keyboard

- The handle group has `tabindex="0"` and `role="slider"`, with `aria-valuemin`, `aria-valuemax`, `aria-valuenow` and `aria-valuetext` ("45.0 degrees").
- Arrow Up/Down move it by 0.1°, and Page Up/Down by 5°, all clamped to the travel.
- Each key press updates `wanted` and goes through the D3 scheduler.

### D6. When the handle is shown

- The handle is shown exactly when the field is shown (flag `0x10`).
- It is disabled (greyed, not focusable, ignores input) exactly when `testElReady()` would be false for reasons other than "a request in flight": no zone file, board not responding, or serial-only mode.
- A request in flight does not disable the handle; the scheduler queues the latest value.

## Risks / Trade-offs

- [A fast drag sends values the board passes through but never settles on] → This is wanted: the cursor shows the board's slew, and the final value always follows within 1 s.
- [Retries on a lossy link could add up with tolerance changes] → 4 a second plus at most 2 retries each stays under 10 only if tolerance changes are not hammered at the same time. Rate-limited requests get no reply and the panel says "not applied", so the operator sees it.
- [A small window makes the handle smaller than 44 px] → The browser check runs at 1280 px; narrower windows are out of scope (non-goal: phones).

## Migration Plan

Page-only change; the bridge serves the new page on its next start. Rollback: revert the page.
