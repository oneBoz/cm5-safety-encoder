# Proposal

## Why

After `refactor-kernel-structure`, `CKernel` reads as a list of named steps, but core 1
does not. `SafetyCore::Run()` is one 90-line loop with five `CFG_ZONE_INHIBIT` branches,
and about 130 of the 383 lines in `core/monitor.cpp` are log-text formatting that core 1
never calls. This change gives the core-1 loop the same named-step shape and moves the
text out of the safety logic. It leaves the decision logic in `Monitor` alone, so it can
go ahead while `add-az-el-zone-inhibit` waits for its elevation-hardware tests (option A
of the exploration on 2026-12-12).

## What Changes

- Split `SafetyCore::Run()` into private steps, called in today's order: start (outputs
  low, first watchdog kick, `core1Started`), wait for the next tick, read the inputs,
  apply a tolerance request, `Monitor::Step`, drive and read back the outputs, publish,
  kick the watchdog if healthy, and the `SE_FAULT_HANG_CORE1` test hang. The
  `CFG_ZONE_INHIBIT` branches move into the steps that need them (reading the frames,
  driving the outputs), so the loop body itself has none.
- Pass core 1's hardware to `SafetyCore` as one `Core1Hardware` struct. Today it gets
  four raw pointers, and a null `ssiEl` means "shared clock". `CKernel::CreateCore1Hardware()`
  fills the struct, and the shared-clock case gets a named field.
- Move `FormatEvent`, `FormatStatus`, `FormatZoneMapLine` and `FormatTolChange`
  unchanged from `core/monitor.{h,cpp}` to new `core/log_format.{h,cpp}`. Callers
  include the new header.
- `CKernel::LogDiagnostics()`: replace the twelve `m_pZmq ? ... : 0` ternaries with
  one counters reference per task, taken from a zeroed default when the task is absent.
  The log text stays the same.
- `StatusServerTask::HandleSet()`: move posting the request and waiting up to 5 ms for
  core 1's answer into `ForwardAndWait()`, so `HandleSet` reads as check, forward,
  reply, log.
- Comments in the touched files: keep the spec and design citations, cut the prose
  around them to one line per member, and keep block comments only for an invariant or
  a reason that is not obvious from the code.
- No behaviour change: same cycle order, same outputs, same log lines and status
  bytes, same build flags. Nothing here is **BREAKING**.

## Effect on the safe state and fault reaction

None intended. The order within the 1 ms cycle stays the same: read inputs, apply
tolerance, step, drive, read back, drive again, publish, then kick the watchdog only
when healthy. The relay and inhibit outputs are still written low before the first
watchdog kick. The output readback, latched trips and the watchdog behave as they do
today. The new step functions add calls in the 1 ms cycle, so the worst cycle time
(`cyc_max`, 164 µs on the last board run) is measured again on the board and must stay
well under the 1000 µs cycle. The fault-injection builds (`FAULT=hang-core0`,
`FAULT=hang-core1`) must still de-energise the relay and restart the board through the
watchdog.

## Out of scope

- The decision logic in `Monitor`: the `Axis` class for the parallel azimuth and
  elevation fields, splitting `Monitor::Step()`, merging `CheckOutput` and
  `CheckOutputs` into one path, and grouping `MonitorParams` into `AxisParams`. These
  wait until `add-az-el-zone-inhibit` 7.1 and 7.2 have passed on the hardware and that
  change is archived. A golden-trace host test goes in first, as a separate change.
- `LimitMonitor`, `Supervisor`, `ZoneInhibit`, `EncoderMonitor`, `CrossCheck`, the
  HAL interfaces, `shared.h`, `tol_exchange.h`, `status_codec` and `ZmqSubTask`.
- Any change to log text, status or XSET protocol bytes, configuration, pins or
  diagnostic flags.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

None. This is a pure refactor with no requirement changes, so the change sets
`skip_specs: true`.

## Impact

- Code: `firmware/safety_core.{h,cpp}`, `firmware/kernel.{h,cpp}`,
  `firmware/status_server.{h,cpp}`, `core/monitor.{h,cpp}`, new
  `core/log_format.{h,cpp}`; `firmware/Makefile` and `tests/Makefile` (object lists).
- Tests: `tests/test_monitor.cpp`, `tests/test_status_v4.cpp`,
  `tests/test_zone_monitor.cpp` and `tests/interop/fake_board.cpp` call the `Format*`
  functions and need the new include. All host tests must pass unchanged otherwise.
- Board: `make` and `make ZONE=1` both build. The start-up log matches
  `refactor-kernel-structure/baseline.log` after `normalise.sh`. `cyc_max` is checked,
  and the console `ack` is checked on the running log.
- Docs: `docs/firmware_architecture.html` (the core-1 loop section and the file list).
