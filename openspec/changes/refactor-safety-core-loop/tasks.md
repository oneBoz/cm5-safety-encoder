# Tasks

## 1. Baseline

- [x] 1.1 Before changing any code, build `make` and `make ZONE=1` from the current `main` and save the disassembly of every `se::Monitor::` symbol in `core/monitor.o` for each build (`aarch64-none-elf-objdump -d`, filtered to those symbols) to the scratchpad. Run `make -C tests` and record the pass count. Verify that both disassembly files are non-empty and the host tests pass (build check and host unit test)
  - Done 2026-12-12: the `se::Monitor::` disassembly (8 functions, 860 lines) is identical in the `make` and `make ZONE=1` builds, because the zone switch is a runtime parameter. 193 host tests pass. `make clean` in `firmware/` leaves `../core/*.o`, so each variant was built after deleting them too; the core objects' code was the same in both builds either way.

## 2. Move the log formatting out of Monitor (D4)

- [x] 2.1 Move `FormatEvent`, `FormatStatus`, `FormatZoneMapLine`, `FormatTolChange` and the `Position` helper unchanged, with their comments, from `core/monitor.{h,cpp}` to new `core/log_format.{h,cpp}`. Drop `core/text.h` from `monitor.cpp`, add `$(CORE)/log_format.o` to `OBJS` in `firmware/Makefile`, and include `core/log_format.h` in `firmware/kernel.cpp`, `firmware/status_server.cpp`, `tests/test_monitor.cpp`, `tests/test_status_v4.cpp`, `tests/test_zone_monitor.cpp` and `tests/interop/fake_board.cpp`. Verify that `make -C tests` and `make -C tests fake-board` pass with the same count as in 1.1, that `make` and `make ZONE=1` build with `-Werror`, and that the `se::Monitor::` disassembly of both builds is identical to the 1.1 files (host unit test and build check)

## 3. Core-0 tidy-ups (D5, D6)

- [x] 3.1 In `CKernel::LogDiagnostics()`, replace the `m_pZmq ? ... : 0` and `m_pStatus ? ... : 0` ternaries with the `zc` and `sr` references from D5 (zeroed `kNoExt` and `kNoStatus` defaults). Keep the format string and the argument order. Verify that `make` builds with `-Werror`, and by diff review that the `Write` format strings are unchanged and the arguments map one-to-one to the old ones (build check and code review against `git show main:firmware/kernel.cpp`)
- [x] 3.2 Move the request post and the 5 ms wait loop from `StatusServerTask::HandleSet()` into `TolChange ForwardAndWait(uint32_t valueUrad, const StatusSnapshot &snap)` (D6), keeping `RESULT_WAIT_US`, `RESULT_POLL_US`, the `Timeout` result and the `m_setTimeouts` count. Verify that `make` builds and `make -C tests` passes, including `tests/tools/test_se_tol_e2e.py` against the fake board (build check and host unit test)

## 4. Core1Hardware (D3)

- [x] 4.1 Add `struct Core1Hardware { ssi, ssiEl, relay, inhibit }` to `firmware/safety_core.h` and change the constructor to `SafetyCore(const Core1Hardware &)`. In `CKernel`, replace `m_pSsi`, `m_pSsiEl`, `m_pRelay` and `m_pInhibit` with `se::Core1Hardware m_Core1Hw`, filled by `CreateCore1Hardware()` in today's order (relay, inhibit, SSI ports). Replace the `m_ssiEl == nullptr` test in the cycle with `cfg::EL_SSI_SHARED_CLOCK`. Verify that `make` and `make ZONE=1` build with `-Werror`, and that `make ZONE=1` also builds with `CFG_EL_SSI_SHARED_CLOCK` temporarily set to 1 in `core/config.h` (do not commit that edit; there is no make variable for it) (build check)

## 5. Split SafetyCore::Run() (D1, D2, D7)

- [x] 5.1 Split `SafetyCore::Run()` into `Start`, `WaitNextTick`, `ReadInputs` (with `ReadFrames` holding the frame-reading `#if`), `ApplyTolRequest`, `DriveOutputs` (holding the two output paths), `Publish` and `FaultTestHangCore1` (body inside `#ifdef SE_FAULT_HANG_CORE1`, empty inline otherwise). Move `ext`, `tol`, `lastAck`, `worstUs` and `next` to members, set in `Start()` where `Run()` sets them today. Replace the `// 1.` to `// 7.` comments with the method names and the D7 comments. Verify that `make`, `make ZONE=1`, `make FAULT=hang-core0`, `make FAULT=hang-core1`, `make DIAG=nowd` and `make DIAG=idle1` build with `-Werror`, and that the `for (;;)` body contains no `#if` (build check)
- [x] 5.2 Review the new cycle against `git show main:firmware/safety_core.cpp`: the same order of read, tolerance, `Step`, write, read back, write, publish and kick, the watchdog kicked only when `out.healthy`, outputs written low before the first kick, and the same resync after a late cycle. Record the result as a note under this task (code review)
  - Done 2026-12-12, against `git show f0785a3:firmware/safety_core.cpp`. The order is the same:
    - `Start()`: relay low, then inhibit low, then the first kick, then `core1Started`, then `lastAck` and `next`;
    - `WaitNextTick()`: busy-wait, `next += CYCLE_US`, and the same resync line;
    - `ReadInputs()`: frames first, then the ext mailbox (keeping the previous copy and counting the failure), then ack, then heartbeat;
    - `ApplyTolRequest()`, then `Step`;
    - `DriveOutputs()`: write, read back with `CheckOutputs`/`CheckOutput`, write again;
    - `Publish()`: worst time, snapshot, events;
    - the kick only when `out.healthy`, then the hang test.

    The one change in a condition is the shared-clock branch, which now tests `cfg::EL_SSI_SHARED_CLOCK` instead of `m_ssiEl == nullptr`. The two are equivalent, because `CreateCore1Hardware()` creates `ssiEl` exactly when the clock is not shared. `FAULT=hang-core1` keeps its 3 s constant (checked in `safety_core.o`).

## 6. Docs

- [x] 6.1 Update `docs/firmware_architecture.html`:
  - the `SafetyCore` card and component table: the step methods and `Core1Hardware`;
  - section 6 (the core-1 cycle): the named steps in order;
  - the `CKernel` card: `m_Core1Hw` instead of the four pointers;
  - the file list: add `core/log_format.{h,cpp}`.

  Check that the page's tags balance (the same Python parser check as before), then open the page in a browser (manual check)

  Done: updated in 11bb26c; tags balance; the user checked the page in a browser on 2026-12-14.

## 7. Board verification

- [x] 7.1 Build `make ZONE=1` and `make`, then build `k.img` from the default build with `scripts/deploy.sh`. Boot each image from RAM through U-Boot (`tftp 0x80000 <name>.img; bootcircle 0x80000`) and capture the serial log over the span of `refactor-kernel-structure/baseline.log`. Then type `ack` and `foo`. Verify:
  - the normalised log of the default image equals the normalised baseline (`normalise.sh`; the baseline is a default build);
  - the normalised log of the `ZONE=1` image equals the normalised `baseline-zone.log` (the `refz.img` boot of 2026-12-12, the code before this change);
  - both images log `core1 alive` and a `STATUS` line every second;
  - the console lines are unchanged;
  - `cyc_max` stays within 20 µs of the same build's pre-change value: 164 µs default, 327 µs `ZONE=1`.

  (On-target serial log check.)
  - Done 2026-12-12, both images booted from RAM:
    - `scsz.img` (`ZONE=1`): the normalised log equals `baseline-zone.log`, and `cyc_max` stays at 327 µs (before: 327 µs);
    - `scs.img` (default): the normalised log equals `refactor-kernel-structure/baseline.log`, and `cyc_max` stays at 164 µs (before: 164 µs).

    Both logged `core1 alive`. `ack` gave `console: ack requested`, then `ack rejected: over-limit` (the shaft is outside the window), and `foo` gave the unknown-command line, both as before.

    `scripts/deploy.sh` was not run: it would overwrite `tftpboot/k.img`, which is not this project's image. The same `kernel_2712.img` was tested under the name `scs.img` instead.

- [ ] 7.2 At the encoder bench, with the encoder inside the window, boot `make FAULT=hang-core0` and then `make FAULT=hang-core1` from RAM. For each, acknowledge the start-up trip with `ack` and check that about 3 s later the relay drops and the board restarts through the watchdog, as with the pre-refactor images. Run this in the same session as `refactor-kernel-structure` 6.2 (manual hardware check and on-target serial log check)

## Workflow follow-up

- Archive the change once 7.1 and 7.2 pass. With `skip_specs: true`, no main spec is updated.
- After `add-az-el-zone-inhibit` 7.1 and 7.2 pass on the hardware and that change is archived, write the golden-trace host test as its own change. Then start the `Monitor` refactor: the `Axis` class, splitting `Step()`, one output-check path, and `AxisParams`.
