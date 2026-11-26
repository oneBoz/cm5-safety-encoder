# Proposal

## Why

An operator watching the axis currently needs three things open: the serial console, `frontend_check.py` and the tolerance page. None of them shows the travel window, and only the serial console shows what happened. This change replaces the tolerance-only page with one operator console that shows the whole monitor state, the event history and the tolerance controls. The layout follows the approved mockup (Safety Monitor Operator Console, three artboards: running, tripped, tighten confirmation).

## What Changes

- **New operator console page**, served by `tools/se_bridge.py` in place of the tolerance-only page:
  - state banner: running, tripped with its reason, or board not responding;
  - SSI position against the travel window;
  - external encoder values;
  - cross-check distance, active tolerance and margin, with a 60 s chart;
  - tolerance controls;
  - event list and diagnostics;
  - light and dark appearance.
- **No acknowledge control.** When tripped, the page tells the operator to type `ack` on the serial console. Nothing on the page can clear a trip or energise the relay.
- **Confirmation before a self-inflicted trip.** While running, tightening below the current distance first asks for confirmation ("Tighten and Trip" or "Cancel").
- **Status response version 3** (112 bytes): the version 2 fields plus the build-time travel window `LIMIT_MIN`/`LIMIT_MAX` and the tolerance bounds. The gauge and the input limits then always match the firmware actually running. Versions 1 and 2 are unchanged.
- **Event list from the serial console log.** The bridge reads `../run/serial.log`, written by `tools/serialmon.py`, and shows only events from the boot the board currently reports, by matching the boot id. If the log is missing, or from another boot, the list says so instead of showing stale events.
- **Bridge protections unchanged:** `127.0.0.1` only, a token, `Host` and `Origin` checks, and the key held by the bridge.

**Effect on the safe state and fault reaction.** None on the board's behaviour.
- The firmware change only adds read-only fields to a new status version.
- The page cannot do anything `se_tol.py` cannot already do. Every tolerance request still goes through the board's apply rule.
- If the page, the bridge or the serial log fails, the operator loses the view, never protection. The page shows "board not responding" within 2 s of losing replies, instead of the last values.

## Capabilities

### New Capabilities
- `operator-console`: the local operator page and its bridge. It covers what the page must show for each state, the tolerance-change flow with its confirmation, the event list and its staleness rules, and local-only access.

### Modified Capabilities
- `frontend-status-interface`: status requests accept version 3, which adds the status response version 3 carrying the travel window and tolerance bounds. This builds on the deltas of `add-ssi-position-limit-monitor` and `add-runtime-cross-tolerance`, which must be archived first.

## Out of Scope

- Access from any machine other than the one running the bridge: no remote access, TLS or user accounts.
- Acknowledging, resetting or any control besides the tolerance.
- Sending board events over the network; the serial log stays the source.
- Storing history beyond the page's 60 s chart and the events in the current serial log.
- Changing the limits or any other parameter at runtime.
- A native macOS or iOS app. The page follows Apple's Human Interface Guidelines but is a web page.

## Impact

- **core/:** `status_codec` gains XRSP v3 (build and parse); `config.h` is unchanged.
- **firmware/:** `status_server` answers version 3; there is no other firmware change.
- **tests/:**
  - host tests and a golden vector for XRSP v3;
  - fake board answers v3 and writes a serial-style log;
  - bridge tests for events and staleness;
  - a browser check of the page against the fake board.
- **tools/:**
  - `se_protocol.py` decodes v3;
  - `se_bridge.py` gains `/api/events` and serves the new page;
  - `se_bridge_page.html` is replaced by the console page.
- **docs/:** `bringup.md` covers the console's use and its event source.
- **Depends on:** `add-runtime-cross-tolerance` (XRSP v2, XSET/XSAK, bridge), which depends on `add-ssi-position-limit-monitor`.
