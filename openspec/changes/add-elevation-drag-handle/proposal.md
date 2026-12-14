# Proposal

## Why

The manual elevation test build is set from the console by typing a number or clicking one map row at a time. Walking the elevation through a zone edge, to see where the inhibit sets and clears, takes many separate sets. A handle on the map that is dragged up and down makes that one continuous movement.

## What Changes

- In the zone map panel of the operator console, manual elevation test builds only:
  - a **drag handle** on the map's elevation axis, with the dashed target line across the map;
  - dragging moves the line and sends the target to the board while dragging, at most 4 requests a second, and once more on release;
  - the value is snapped to 0.1° and held inside the elevation travel;
  - Esc during a drag stops it and sends nothing more;
  - the handle can also be moved with the keyboard (arrow keys, Page Up/Down).
- The typed field, the Set button and click-a-row stay as they are.
- The blue cursor still shows the elevation the board reports, never the handle's position.
- `tests/tools/browser_check.py` drives the handle; `docs/bringup.md` §7.3 describes it.

**Effect on the safe state and fault reaction:** none. Nothing changes on the board: the handle sends the same signed XSET parameter 2 requests as the Set button, through the same bridge endpoint, and the board applies the same checks (authentication, boot ID, replay counter, 10 requests a second, travel bounds). The handle exists only on a manual elevation test build. Every safety check, trip and the inhibit output behave as before; the console still only shows what the board reports.

**Out of scope:**
- the firmware, the status and XSET formats, and the bridge;
- azimuth (it comes from the encoder);
- any control on builds without zone flag `0x10`;
- touch gestures beyond a single pointer, and dragging on phones;
- the simulator's follow lag on fast hand turns (a separate issue).

## Capabilities

### New Capabilities

### Modified Capabilities
- `manual-elevation-test-source`: five added requirements for the console elevation drag handle: the handle itself (snapping, travel clamping), cancelling with Esc, keyboard operation, the send limit (at most 4 requests a second, final value on release) and the reaction to a missing reply. The existing console control requirement is unchanged.

## Impact

- `tools/se_bridge_page.html` (the zone panel script and styles).
- `tests/tools/browser_check.py`, `tests/tools/contrast_check.py`.
- `docs/bringup.md` §7.3.
- No firmware, protocol or bridge change; no new dependencies.
