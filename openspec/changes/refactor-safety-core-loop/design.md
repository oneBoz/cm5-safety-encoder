# Design

## Context

See proposal.md (Why) for the motivation. The facts that shape the approach:

- `SafetyCore::Run()` is the 1 ms cycle on core 1. Its order is part of the safety
  argument and stays as it is: wait for the tick, read the SSI frame(s), the external
  mailbox, the ack counter and the heartbeat, apply a tolerance request, `Monitor::Step`,
  write the outputs, read them back (`CheckOutput`/`CheckOutputs`), write them again,
  publish the snapshot and events, then kick the watchdog only if `out.healthy`.
- Five `CFG_ZONE_INHIBIT` blocks sit in that loop. Two decide how the frames are read
  (shared clock: one `ReadFramePair`; separate clock: two `ReadFrame`s). Two decide which
  outputs are driven and checked. One writes the inhibit output low before the first
  watchdog kick.
- `SafetyCore` gets its hardware as four raw pointers. A null `ssiEl` means "shared
  clock". `cfg::EL_SSI_SHARED_CLOCK` already holds the same fact as a `constexpr`.
- `SafetyCore` is allocated on core 0 and cleaned to the point of coherency before core
  1 starts (`refactor-kernel-structure` D5), so its members are visible to core 1. After
  start-up, only core 1 touches them.
- Core 1 does no formatting. `FormatEvent`, `FormatStatus`, `FormatZoneMapLine` and
  `FormatTolChange` are called by `CKernel`, `StatusServerTask`, three host test files
  and `tests/interop/fake_board.cpp`.
- `SafetyCore` uses Circle types, so the host tests do not build it. Its behaviour is
  checked on the board, through the serial log and the fault-injection images.
- Pins and timing do not change: relay GPIO17, azimuth SSI clock GPIO11 and data GPIO9,
  elevation SSI data GPIO10 (clock GPIO5 when not shared), inhibit GPIO27. The cycle
  stays 1000 µs, the watchdog 1 s, the overrun gap and heartbeat timeouts as in
  `core/config.h`. The last measured worst cycles (2026-12-12) are 164 µs for the default
  build (`refactor-kernel-structure/baseline.log`) and 327 µs for `ZONE=1` with a
  separate elevation clock (`refz.img`, two SSI reads per cycle). The budget: each
  build stays within 20 µs of its own pre-change value, well under the 1000 µs cycle.

## Goals / Non-Goals

**Goals:**
- The `for (;;)` body of `SafetyCore::Run()` is a list of named steps, one line each,
  with no `#if`.
- Each `CFG_ZONE_INHIBIT` branch lives in the one step that needs it.
- `core/monitor.cpp` contains only the safety decision logic, and the object code of
  every `Monitor::` method is unchanged.
- The log lines, the status and XSAK bytes and the cycle order are unchanged.

**Non-Goals:**
- No change to `Monitor`, its parameters or its two output-check methods (proposal, Out
  of scope).
- No new interfaces or virtual calls in the cycle. `SafetyCore` keeps using the concrete
  `BitBangSsiPort`, `GpioRelay` and `GpioInhibit`, as it does today.
- No host test for `SafetyCore` itself. That needs a HAL-only `SafetyCore`, which is a
  larger change.

## Decisions

### D1. `SafetyCore::Run()` becomes start plus a list of steps

```
void SafetyCore::Run() {
    Start();                                  // outputs low, first kick, core1Started
    for (;;) {
        uint64_t now = WaitNextTick();        // busy-wait to the next 1 ms boundary
        MonitorInputs in = ReadInputs(now);   // frames, ext mailbox, ack, heartbeat
        ApplyTolRequest();                    // before Step: the rule sees the latched state
        MonitorOutputs out = m_monitor.Step(in);
        DriveOutputs(&out);                   // write, read back, write again
        Publish(&out, now);                   // worst cycle time, snapshot, events
        if (out.healthy) m_watchdog.Kick();
        FaultTestHangCore1(out, now);         // FAULT=hang-core1 only, else empty
    }
}
```

- The loop state that is local today (`ext`, `tol`, `lastAck`, `worstUs`, `next`) becomes
  private members. `Start()` sets `next` and `lastAck` where `Run()` sets them today, so
  the first tick and the first ack comparison happen as before.
- The step methods are private and defined in `safety_core.cpp`. GCC keeps
  `ReadInputs`, `ApplyTolRequest`, `DriveOutputs` and `Publish` as separate functions
  (they have external linkage) and inlines `WaitNextTick`. That costs four calls per
  cycle, tens of nanoseconds against a 164 µs cycle. The board check on `cyc_max`
  confirms the timing.
- `FaultTestHangCore1` follows `FaultTestHangCore0`: its body is inside
  `#ifdef SE_FAULT_HANG_CORE1`, with an empty inline function otherwise. Its `static`
  start time becomes a member under the same `#ifdef`.
- *Alternative: leave `Run()` as one function and only add section comments.* Rejected.
  The comments are there already (`// 1.` to `// 7.`), and the `#if` blocks still break
  up the loop.

### D2. The zone branches stay `#if`, inside the step that needs them

- `ReadInputs` calls `ReadFrames(&in)`. That is the only place the frame-reading `#if`
  remains. Inside it, the choice between `ReadFramePair` and two `ReadFrame` calls uses
  `if (cfg::EL_SSI_SHARED_CLOCK)` instead of `m_ssiEl == nullptr`.
- `DriveOutputs` holds the two output paths. The zone path writes the relay and the
  inhibit, calls `CheckOutputs`, and writes both again. The single-axis path does the
  same with the relay and `CheckOutput`. Merging the two paths is out of scope.
- `Start()` holds the `#if` that writes the inhibit low.
- *Alternative: `if (cfg::ZONE_INHIBIT)` everywhere instead of `#if`.* Rejected for
  this change. `m_inhibit` is null in the single-axis build, so the zone code would
  still compile there and only be discarded by the optimiser. That is safe today, but
  it is a different shape of code, and this change keeps the object code of the cycle
  as close as possible to today's.

### D3. `Core1Hardware` replaces the four pointers

```
struct Core1Hardware {                 // created on core 0, owned by core 1 afterwards
    BitBangSsiPort *ssi     = nullptr; // azimuth; with a shared clock also elevation
    BitBangSsiPort *ssiEl   = nullptr; // elevation on its own clock (zone build), else null
    GpioRelay      *relay   = nullptr;
    GpioInhibit    *inhibit = nullptr; // zone build only
};
```

- The struct is declared in `safety_core.h`. `SafetyCore(const Core1Hardware &)` copies
  it.
- `CKernel` replaces `m_pSsi`, `m_pSsiEl`, `m_pRelay` and `m_pInhibit` with one
  `se::Core1Hardware m_Core1Hw`. `CreateCore1Hardware()` fills it in today's order
  (relay first, then inhibit, then the SSI ports), so the GPIO set-up order on the pins
  stays the same.
- The shared-clock decision is `cfg::EL_SSI_SHARED_CLOCK` in both places
  (`CreateCore1Hardware` and `ReadFrames`). It is no longer inferred from a null
  pointer.
- *Alternative: `SafetyCore` creates its own GPIO objects.* Rejected. The objects must
  exist, with outputs low, before the networks start (`refactor-kernel-structure` D1),
  long before `SafetyCore` is constructed.

### D4. `core/log_format.{h,cpp}` holds the four `Format*` functions

- The functions move unchanged, with their example comments, from `core/monitor.{h,cpp}`
  to `core/log_format.{h,cpp}`. The anonymous-namespace helper `Position` moves with
  them. `log_format.h` includes `core/monitor.h`, which provides `MonitorEvent`,
  `TolChange` and `StatusSnapshot`. `monitor.cpp` drops `core/text.h`.
- Callers (`kernel.cpp`, `status_server.cpp`, the three test files and
  `fake_board.cpp`) include `core/log_format.h`. The new object is added to the firmware
  and host-test object lists, and the interop build too if it lists objects
  explicitly.
- Check: the disassembly of every `se::Monitor::` symbol in `monitor.o` is identical
  before and after (`aarch64-none-elf-objdump -d`, filtered to those symbols). The host
  tests that compare log text pass unchanged.
- *Alternative: a `LogFormatter` class.* Rejected. The functions are stateless, and a
  class would add a name without hiding anything.

### D5. `LogDiagnostics()` takes each task's counters once

```
static const se::ExtCounters kNoExt{};
static const se::StatusResponder kNoStatus(0);
const se::ExtCounters &zc = m_pZmq ? m_pZmq->Counters() : kNoExt;
const se::StatusResponder &sr = m_pStatus ? m_pStatus->Responder() : kNoStatus;
```

- The two defaults are file-scope statics in `kernel.cpp`, built by Circle's static
  constructors at start-up. A function-local `static` with a constructor would need a
  thread-safe initialisation guard, which this bare-metal build should not depend on.
- The `Write` call then uses `zc.` and `sr.` fields, with the same format string and
  arguments in the same order. `TornSnapshots()` keeps its own ternary, because it is a
  single value.
- *Alternative: each task logs its own `diag:` line.* Rejected. That changes the log
  text, which this change keeps.

### D6. `StatusServerTask::ForwardAndWait`

`TolChange ForwardAndWait(uint32_t valueUrad, const StatusSnapshot &snap)` holds today's
code for this step:

- post the request with `m_requester`, then poll `g_Shared.tolResult` every 100 µs for
  up to 5000 µs;
- if core 1 has not answered, return `Timeout` with the snapshot's tolerance and
  generation, and increment `m_setTimeouts`.

`HandleSet` keeps the guard check, the ignore logging, `CountResult`, the XSAK reply and
the `TOL` log line. The wait limit and the poll interval stay `RESULT_WAIT_US` and
`RESULT_POLL_US`.

### D7. Comments in the touched files

- Spec and design citations stay.
- One line per member or step.
- A block comment only for an invariant or a reason the code cannot show: the cycle
  order, kicking the watchdog only when healthy, keeping the previous ext copy when the
  mailbox read fails, and the resync after a late cycle.
- The `// 1.` to `// 7.` step numbers in `Run()` are replaced by the method names.

## Risks / Trade-offs

- **[A step reorders the cycle, or the watchdog is kicked on an unhealthy cycle]** →
  The code is moved, not rewritten. The task review compares the new `Run()` against
  `git show main:firmware/safety_core.cpp` step by step. The `FAULT=hang-core0` and
  `FAULT=hang-core1` images must still drop the relay and restart through the watchdog.
- **[Members instead of locals make the cycle slower]** (memory loads instead of
  registers) → `cyc_max` on the board must stay within 20 µs of the same build's pre-change value
  (164 µs default, 327 µs `ZONE=1`). If it does not, the hot state goes back to locals in `Run()`
  and is passed to the steps by reference.
- **[The `Monitor` code changes by accident during the `Format*` move]** → The
  `Monitor::` disassembly is compared (D4), and the host tests run.
- **[The code layout changes, and the core-1 start failure was layout-dependent]** →
  The clean to the point of coherency covers the image, the stacks and the heap. The
  board check requires `core1 alive`, booted from RAM with the start-up watchdog as the
  safety net.
- **[The fault-injection check needs the encoder bench]** → It runs in the same bench
  session as `refactor-kernel-structure` 6.2 and `add-ssi-position-limit-monitor` 6.6.
  Until then, the change stays open.
- **Trade-off:** `SafetyCore` gains five members (D1) in exchange for a loop body with
  no inline blocks.

## Migration Plan

- Reuse `openspec/changes/refactor-kernel-structure/baseline.log` and `normalise.sh` as
  the baseline. The refactored kernel matched it exactly on 2026-12-12, and this change
  does not touch the start-up path's log output.
- Before changing code, save the `Monitor::` disassembly of the current `monitor.o`
  (`make` and `make ZONE=1`) to the scratchpad.
- Do the work as one commit per decision, in the order D4, D5, D6, D3, D1+D2, D7. Each
  commit must build with `-Werror` and pass the host tests.
- Rollback: `git revert`. Nothing is persisted on the board. Tests boot from RAM, so the
  eMMC image is untouched until a deploy.
