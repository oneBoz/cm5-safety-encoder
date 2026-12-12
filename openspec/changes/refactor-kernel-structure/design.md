# Design

## Context

See proposal.md (Why) for the motivation. The facts that shape the approach:

- `CKernel` owns every core-0 object as a member. The member declaration order in
  `kernel.h` is load-bearing: `m_Interrupt` must exist before the devices that keep its
  address, and `m_Scheduler` must exist before any `CTask` is created.
- `CKernel::Initialize()` is one function, and its steps share state. The clearest case
  is the boot id: `se::BootIdCollector` takes counter samples between the network
  start-up steps (after `InitializeOnBoardDevice`, after USB enumeration, after the
  network stacks), because those durations vary from boot to boot.
- Some failures are fatal (Circle services, USB, starting core 1: `Initialize()` returns
  FALSE and `main()` forces the relay low and halts). Others are not (a missing network
  stack leaves the external channel invalid, which is a safe state).
- Core 1 starts with its MMU and caches off and reads core-0 objects straight from DRAM.
  Circle's `CleanDataCache()` misses the BCM2712 L3, so `kernel.cpp` cleans the kernel,
  stacks and 64 MiB of heap to the point of coherency by address before `CPU_ON`.
  Without that clean, core 1 failed to start in a layout-dependent way.
- Pins and timing are not changed by this design: relay GPIO17, azimuth SSI clock GPIO11
  and data GPIO9, elevation SSI data GPIO10 (clock GPIO5 when not shared), inhibit
  GPIO27. The core-1 cycle stays 1000 us with a 1 s watchdog. The start-up watchdog stays
  15 s. The core-0 loop still sleeps 5 ms per pass, with a status line every 1 s and
  diagnostics every 10 s.
- The host tests (`tests/`) build `core/*.cpp` and every `tests/*.cpp`. Header-only files
  under `firmware/` that avoid Circle (`shared.h`, `tol_exchange.h`) are already tested
  this way.

## Goals / Non-Goals

**Goals:**
- `Initialize()` and `Run()` each fit on one screen, and their bodies are lists of named
  steps in the order they run.
- `kernel.cpp` contains only kernel logic: no inline PSCI assembly, and no line buffer.
- The one piece of new pure logic (console line assembly) is unit-tested on the Mac.
- The serial log, the start-up order and every build flag stay exactly as they are.

**Non-Goals:**
- No new abstraction layers: no "boot sequence" framework, no interfaces for the steps,
  no virtual calls.
- No changes to member declaration order in `kernel.h`, except removing `m_line` and
  `m_lineLen`.
- Removing the `#if CFG_ZONE_INHIBIT` and `SE_DIAG_POLLED_SERIAL` blocks that remain in
  `kernel.cpp`. Those belong to the later core/ and safety_core refactor.

## Decisions

### D1. Initialization steps are private methods of `CKernel`

`Initialize()` becomes:

```
boolean CKernel::Initialize() {
    ForceOutputsSafe();                  // first: relay latch low, 15 s start-up watchdog
    if (!StartCircleServices()) return FALSE;   // interrupt, serial, logger, timer, panic handler
    LogBuildInfo();                      // banner, window, tolerance, zone map lines
    se::BootIdCollector bootId;
    bootId.AddCounterSample();
    CreateCore1Hardware();               // relay, inhibit, SSI port(s): outputs low, clocks idle high
    if (!StartNetworks(bootId)) return FALSE;   // eth0 + USB, net stacks; logs MACs
    FinishBootId(bootId);                // hardware random words, digest, log line
    CreateTasks();                       // ZmqSubTask, StatusServerTask (suspended)
    return StartCore1();                 // last: cache clean, SafetyCore, CPU_ON
}
```

- Each step keeps the code it has today, moved without edits. Fatal steps return
  `boolean`. Steps that cannot fail, or whose failure is non-fatal, return `void`.
  `StartNetworks` returns FALSE only where today's code returns FALSE (on-board device
  or USB initialisation). A missing encoder or frontend stack still only logs and leaves
  the pointer null.
- The `BootIdCollector` stays a local and is passed by reference to `StartNetworks`, so
  the counter samples stay at today's points.
- `ForceOutputsSafe()` stays the first statement, and a comment says why: it runs before
  anything can fail or hang.
- *Alternative: a separate `Bootstrap` class.* Rejected. It would need access to nearly
  every `CKernel` member, either as `friend` or by passing a dozen references. That adds
  a class without hiding anything.
- *Alternative: a table of step function pointers.* Rejected. It hides the fatal and
  non-fatal distinction and the boot id hand-over, and it is harder to read than a list
  of calls.

### D2. `Run()` keeps the loop and calls named helpers

```
TShutdownMode CKernel::Run() {
    StartTasks();                        // tasks start only once core 0 is in its loop
    for (;;) {
        Heartbeat();                     // g_Shared.heartbeat++, "core1 alive" once
        PollConsole();
        DrainEvents();
        EverySecond();                   // StatusLine(); every 10th call LogDiagnostics()
        FaultTestHangCore0();            // SE_FAULT_HANG_CORE0 builds only, else empty
        m_Scheduler.MsSleep(5);
    }
}
```

- `LogDiagnostics()` holds the two `diag:` log calls unchanged.
- `FaultTestHangCore0()` has its body inside `#ifdef SE_FAULT_HANG_CORE0` and is an empty
  inline function otherwise, so the loop itself has no `#ifdef`.
- The loop state (`lastStatus`, `seconds`, `core1Logged`) moves from locals in `Run()` to
  private members, because the helpers need it. They are initialised where the loop
  starts today, so the first status line still comes 1 s after the loop starts.

### D3. `ConsoleReader`: a header-only line assembler with no Circle dependency

`firmware/console_reader.h` provides `class ConsoleReader { const char *Feed(char c); }`.
`Feed` returns the finished line on CR or LF if the line is not empty, otherwise
`nullptr`. It reproduces today's rules exactly:

- Only printable characters from 32 to 126 are kept.
- A line keeps at most 31 characters, and further characters are dropped until the end
  of the line.
- An empty line is ignored.

`CKernel::PollConsole()` keeps the 16-byte `m_Serial.Read`, feeds each byte, and handles
`"ack"` and unknown commands as today, with the same log text.

- Because the class has no Circle includes, `tests/test_console_reader.cpp` tests it on
  the host, the same way `tol_exchange.h` is tested.
- *Alternative: leave it in `CKernel`.* Rejected. It is the only parsing logic in the
  kernel, and today nothing tests it.

### D4. `CSafetyCoreRunner` moves to `firmware/core1_runner.h`

The class moves header-only and unchanged, together with the
`#error ... ARM_ALLOW_MULTI_CORE` check it depends on. `kernel.h` includes it.

### D5. PSCI probe moves to `firmware/diag_psci_probe.{h,cpp}`

- `PsciCall` and `ProbeCore1` move out of `kernel.cpp` unchanged, as
  `se::DiagProbeCore1(CLogger &)`. The `.cpp` body sits inside `#ifdef SE_DIAG_PSCI`.
- The header declares the function when the flag is set, and an empty inline function
  otherwise. `StartCore1()` calls it unconditionally.
- `diag_psci_probe.o` is always in `OBJS`, like `diag_psci.o` today, so the Makefile
  needs no conditional object list.
- `CleanToPointOfCoherency` stays in `kernel.cpp` next to `StartCore1()`. It is part of
  starting core 1, not a diagnostic.

### D6. Comments

Comments are added only where the reason is not visible in the code:

- the order in `Initialize()`
- the cache clean before core 1
- why `StartTasks()` runs in `Run()`
- the fatal and non-fatal split in `StartNetworks`

Existing comments move with their code.

## Risks / Trade-offs

- **[Code layout changes, and the core-1 start failure was layout-dependent]** →
  The clean to the point of coherency covers the whole kernel image, stacks and heap by
  address, so a different layout is covered. The board check requires the
  `core1 alive: safety cycle running` line, and the image is first booted from U-Boot by
  hand (`tftp` / `bootcircle`), with the start-up watchdog as the safety net.
- **[A step quietly changes order, or a fatal path becomes non-fatal]** →
  Code is moved, not rewritten. The serial start-up log is compared line by line with a
  baseline from the current `main`. Each step logs, so a change in order shows up in
  the diff. The tasks also include a review of every `return FALSE` against the
  original.
- **[The log diff is noisy]** (timestamps, build time, boot id, random words) → Those
  fields are normalised before comparing: the time prefix, the build date and time, the
  boot id value and the RNG word count. Everything else must match exactly.
- **[Fault-injection builds stop working]** → `make FAULT=hang-core0` and
  `FAULT=hang-core1` are built and booted. On the board, the relay must drop and the
  board must restart through the watchdog, as before.
- **Trade-off:** the loop counters become members (D2). That slightly widens `CKernel`'s
  state, in exchange for a loop body with no inline blocks.

## Migration Plan

- Capture the baseline serial log from the current `main` image before any code change.
- Do the refactor in small commits, one decision per commit (D4, D5, D3, D1, D2, D6),
  each one building with `-Werror`.
- Do not run this while `add-az-el-zone-inhibit` task 4.1 is checking its own
  unchanged-log condition, so a difference can be traced to one change.
- Rollback: `git revert` the commits. Nothing is persisted on the board, so a revert
  plus redeploying `k.img` restores the previous behaviour.
