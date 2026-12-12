# Proposal

## Why

`firmware/kernel.cpp` is the hardest file in the firmware to read. `CKernel::Initialize()`
runs to about 130 lines and does seven jobs in a row: forcing the outputs safe, starting
Circle, creating the GPIO objects, bringing up the networks, computing the boot id,
creating the tasks and starting core 1. The order of those steps matters for safety, but
nothing in the code makes it visible. `CKernel::Run()` mixes the core-0 loop with a
20-line diagnostic log block and test-only fault injection. The file also carries about
40 lines of PSCI probe code with inline `smc` assembly, left over from debugging the
core-1 start-up problem. This change splits the kernel into named steps so that a reader
can see the start-up sequence and the loop at a glance. It touches only core-0
start-up code, so it can go ahead while `add-az-el-zone-inhibit` finishes its board
tasks. The larger `core/` refactor (an `Axis` class in `Monitor`) waits for that change.

## What Changes

- Split `CKernel::Initialize()` into private methods, called in today's order:
  force outputs safe, start Circle services, create the core-1 hardware objects, start
  the networks, compute the boot id, create the tasks, start core 1. `Initialize()`
  becomes a short list of these calls, with a comment saying why the order matters.
- Split `CKernel::Run()`: move the 10-second `diag:` log lines into `LogDiagnostics()`.
  Move the `SE_FAULT_HANG_CORE0` test hang into a helper, so the loop body reads as
  heartbeat, console, events, status line, sleep.
- Move the serial command-line buffer (`m_line`, `m_lineLen`, the `PollConsole` parsing)
  into a small `ConsoleReader` class, which returns complete lines to the kernel.
- Move `CSafetyCoreRunner` out of `kernel.h` into its own header.
- Move the `SE_DIAG_PSCI` probe (`PsciCall`, `ProbeCore1`) out of `kernel.cpp` into a
  separate diagnostics file next to `diag_psci.S`. The flag keeps working.
- Add short comments where the reason is not obvious from the code: start-up order,
  the cache clean before core 1, why the tasks start in `Run()`.
- No behaviour change: same start-up order, same log lines, same timing, same build
  flags. Nothing here is **BREAKING**.

## Effect on the safe state and fault reaction

None. The relay latch is still forced low and the 15 s start-up watchdog still armed
before anything else runs. Core 1 still starts last, after the cache clean to the point
of coherency. The panic handler, `main()`'s failure path and the core-1 safety cycle are
not touched. The fault-injection builds (`SE_FAULT_HANG_CORE0/1`) must still behave as
they do today: the board de-energises the relay and restarts through the watchdog.

## Out of scope

- `core/` code, including the `Monitor` two-axis refactor (`Axis` class) and moving the
  text formatting out of `monitor.cpp`. Planned as a separate change after
  `add-az-el-zone-inhibit` is archived.
- `firmware/safety_core.cpp` and its `CFG_ZONE_INHIBIT` branches, `hal_circle`,
  `ZmqSubTask`, `StatusServerTask`, `shared.h`, `status_codec`.
- Removing any diagnostic flag (`SE_DIAG_PSCI`, `SE_DIAG_IDLE_CORE1`,
  `SE_DIAG_POLLED_SERIAL`, `SE_DIAG_NO_WATCHDOG`). They are moved or kept as they are;
  whether to delete them is a separate decision.
- Any change to log text, protocols, configuration or pin assignments.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

None. This is a pure refactor with no requirement changes, so the change sets
`skip_specs: true`.

## Impact

- Code: `firmware/kernel.cpp`, `firmware/kernel.h`; new small files for
  `CSafetyCoreRunner`, `ConsoleReader` and the PSCI probe; `firmware/Makefile` (object
  list).
- Tests: host tests are not affected (they do not build `firmware/kernel.cpp`). The
  check is that `make` and `make ZONE=1` both build, and the serial start-up log on the
  board is unchanged apart from the build time.
- Coordination: `add-az-el-zone-inhibit` task 4.1 also checks that the serial log is
  unchanged. Do this refactor before or after that check, not during it, so a log
  difference can be traced to one change.
