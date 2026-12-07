# Design

## Context

See proposal.md for why. The safety cycle is the pure function `Monitor::Step` (core/monitor.cpp), run every 1 ms on core 1 and in the host tests. It already emits `MonitorEvent`s, which core 0 pops from a shared queue and formats onto the serial console (`CKernel::DrainEvents`). On the Mac, `serialmon.py` appends the console to `../run/serial.log`. `se_events.py` classifies the log lines, and `se_bridge.py` serves them to the console page. No hardware access changes: GPIO11 (SSI clock, pin 23), GPIO9 (SSI data, pin 21) and GPIO17 (relay, pin 11) are as before, behind `core/hal.h`.

## Goals / Non-Goals

**Goals:**
- Reuse the existing event path end to end, so the feature is testable on the Mac with the existing `Rig` harness.
- Add no work to the safety decision itself.

**Non-Goals:**
- A new status-interface field, or a network path for the events.

## Decisions

- **Two new `EventType`s (`PosAbove`, `PosBelow`) in `Monitor::Step`**, evaluated after the limit update and before the acknowledgement events. Alternative: a separate checker on core 0 using the status snapshot. Rejected: the snapshot is sampled at 1 Hz for the status line and would miss short crossings. Being in `Step` also keeps the logic host-testable.
- **Threshold carried in the event (`MonitorEvent::threshold`)**, so `FormatEvent` stays a free function with no access to the parameters. The tests can use a non-default `MonitorParams::testPos`.
- **Hysteresis instead of debouncing over time.** Encoder noise is at most a few counts at standstill, so 16 counts stop repeated lines without a timer. Alternative: a minimum time between events. Rejected: it adds a timer, and a real crossing could be missed.
- **Trusted positions only; the state is held while untrusted.** This matches how the travel window treats untrusted frames: the encoder-fault path already reports those.
- **`make TEST_POS=` maps to `-DCFG_TEST_POS`**, the same pattern as the `DIAG=`/`FAULT=` options. Compile-time `static_assert`s guard the range.
- **Console styling:** "above" in orange with an up arrow, "back" in blue with a down arrow, so neither reads as a red trip.

Timing budget: the check is two comparisons per cycle, well under 1 µs, against the measured `cyc_max` of about 164 µs out of the 1000 µs cycle. Events are formatted on core 0, not core 1.

## Risks / Trade-offs

- [A shaft oscillating by more than 16 counts across the edge produces many events, which could fill the 1 ms event queue] → Each crossing needs at least 16 counts of travel. Overflow is already counted and reported as `diag: events dropped N`. Raise `TEST_POS_HYST` if this happens.
- [Turning backwards through 0 wraps to 16777215 and reads as above] → Documented in docs/bringup.md. Choose `TEST_POS` well away from 0 on the bench.
- [Default `TEST_POS` (2048) is below `LIMIT_MIN` (10000), so the board cannot be acknowledged there] → Intended for the encoder-only bench. Scenarios cover both the tripped and the running case.
