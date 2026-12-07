# Proposal

## Why

The SSI encoder is being bench-tested on its own, without the external encoder. In that setup the board stays tripped: the external channel is disconnected, and on the bench the position is usually below `LIMIT_MIN`. So no position event ever reaches the serial console or the operator console. The operator needs a visible signal that the encoder has turned past a known position, without changing the safety function.

## What Changes

- A build-time test position `TEST_POS` (counts, default 2048 = half a turn) and a hysteresis `TEST_POS_HYST` (counts, default 16), both checked at compile time and settable from `make` (`TEST_POS=`, `TEST_POS_HYST=`).
- Two new serial console events, logged in the cycle the trusted position crosses the threshold:
  - `POS above <TEST_POS> pos=<p>`;
  - `POS back at or below <TEST_POS - TEST_POS_HYST> pos=<p>`.
- The operator console's event list shows both events, styled apart from trips.
- Effect on the safe state and on fault reaction: **none**. The events are notifications only. They never trip, never clear a trip, never block or allow an `ack`, and never drive the relay. The travel window, trip reasons, latching and acknowledgement rules are unchanged.

Out of scope:
- Changing `TEST_POS` at runtime, or over the network.
- Using the test position as a trip condition, or as a second travel window.
- Reporting the events in the UDP status interface (`XRSP`); they reach the Mac only through the serial console log.
- Wrap-around handling: the position is the raw 24-bit value, so turning backwards through 0 reads as 16777215 (above).
- Any change to the tolerance key or the signed tolerance protocol.

## Capabilities

### New Capabilities
- `test-position-notification`: the build-time test position, the serial events logged when the trusted SSI position crosses it, and their display in the operator console.

### Modified Capabilities
- None. The operator console's event list already shows events from the serial log; this change adds two event kinds under the new capability. There are no main specs under `openspec/specs/` yet to modify.

## Impact

- Code: `core/config.h`, `core/monitor.{h,cpp}`, `firmware/Makefile`, `tools/se_events.py`, `tools/se_bridge_page.html`.
- Tests: `tests/test_monitor.cpp`, `tests/tools/test_se_events.py`.
- Docs: `docs/bringup.md` §5.
- Firmware image: changes; it must be rebuilt and redeployed (TFTP `k.img`, or `flash.py` to the eMMC).
- No new dependencies. The status wire formats are unchanged.
