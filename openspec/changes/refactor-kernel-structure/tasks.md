# Tasks

## 1. Baseline

- [ ] 1.1 Before changing any code, build the current `main` with `make` in `firmware/`, boot it on the board from U-Boot (`tftp 0x80000 <name>.img; bootcircle 0x80000`), and save the serial start-up log through the first two `STATUS` lines and the first `diag:` block to `openspec/changes/refactor-kernel-structure/baseline.log`. Write a small normalisation (a `sed` command recorded in this task's notes) that blanks the time prefix, the build date and time, the boot id value and the RNG word count. Verify that the saved log contains `core1 alive: safety cycle running` and that normalising it twice gives the same output (on-target serial log check)

## 2. Move code out of the kernel (D4, D5)

- [ ] 2.1 Move `CSafetyCoreRunner` and the `ARM_ALLOW_MULTI_CORE` `#error` from `firmware/kernel.h` to a new header-only `firmware/core1_runner.h`, unchanged, and include it from `kernel.h`. Verify that `make` and `make ZONE=1` build with `-Werror`
- [ ] 2.2 Move `PsciCall` and `ProbeCore1` from `firmware/kernel.cpp` to `firmware/diag_psci_probe.{h,cpp}` as `se::DiagProbeCore1(CLogger &)`. The `.cpp` body goes inside `#ifdef SE_DIAG_PSCI`, and the header provides an empty inline function otherwise. Add `diag_psci_probe.o` to `OBJS` in `firmware/Makefile` and call it unconditionally from `kernel.cpp`. Verify that `make`, `make ZONE=1` and `make DIAG=psci` build with `-Werror`, and that `kernel.cpp` no longer contains `smc` or `SE_DIAG_PSCI`

## 3. ConsoleReader (D3)

- [ ] 3.1 Add header-only `firmware/console_reader.h` (no Circle includes) with `ConsoleReader::Feed(char)`: returns the line on CR or LF if it is not empty; keeps only characters 32 to 126; keeps at most 31 characters and drops the rest until the end of the line. Add `tests/test_console_reader.cpp` covering: `ack\r` and `ack\n`, CRLF giving one line, empty lines ignored, control and non-ASCII bytes dropped, a 40-character line cut to 31, and a byte-by-byte split across two `Feed` sequences. Verify with the host unit tests (`make -C tests` passes)
- [ ] 3.2 Make `CKernel::PollConsole()` use `ConsoleReader`, and remove `m_line` and `m_lineLen` from `CKernel`. Log text for `ack` and unknown commands stays the same. Verify that `make` builds, and that on the board typing `ack` and `foo` gives the same two log lines as in `baseline.log`, or as on the baseline image if the baseline log has no console lines (on-target serial log check)

## 4. Split Initialize() (D1, D6)

- [ ] 4.1 Split `CKernel::Initialize()` into the private methods `ForceOutputsSafe`, `StartCircleServices`, `LogBuildInfo`, `CreateCore1Hardware`, `StartNetworks(se::BootIdCollector &)`, `FinishBootId`, `CreateTasks` and `StartCore1`, called in today's order. Move the code without editing it. Keep `CleanToPointOfCoherency` beside `StartCore1`. Add the comments from D6: the start-up order, the cache clean, and the fatal/non-fatal split in `StartNetworks`. Verify that `make` and `make ZONE=1` build, and check line by line against the original that every `return FALSE` and every log call is still on the same path, in the same order (code review against `git show main:firmware/kernel.cpp`)

## 5. Split Run() (D2, D6)

- [ ] 5.1 Split `CKernel::Run()` into `StartTasks`, `Heartbeat`, `EverySecond` (which calls `StatusLine` and, every 10th call, `LogDiagnostics`) and `FaultTestHangCore0`. The hang's body goes inside `#ifdef SE_FAULT_HANG_CORE0`, with an empty inline function otherwise. Move `lastStatus`, `seconds` and `core1Logged` to members, initialised where the loop starts today. Comment why the tasks start in `Run()`. Verify that `make`, `make FAULT=hang-core0`, `make FAULT=hang-core1`, `make DIAG=poll`, `make DIAG=nowd` and `make DIAG=idle1` all build with `-Werror`, and that the `for (;;)` body in `Run()` contains no `#ifdef`

## 6. Board verification

- [ ] 6.1 Build `k.img` from the refactored code with `make` and `scripts/deploy.sh`, boot it on the board, and capture the serial log over the same span as task 1.1. Verify that the normalised log equals the normalised `baseline.log` exactly. It must include `core1 alive: safety cycle running`, the same net device and MAC lines, and a `STATUS` line every second. Then check that `cyc_max` in the `STATUS` lines is no higher than in the baseline (on-target serial log check)
- [ ] 6.2 Build and boot `make FAULT=hang-core0`, then `make FAULT=hang-core1`. For each, acknowledge the start-up trip with `ack` and check that about 3 s later the relay drops and the board restarts through the watchdog back to U-Boot, as with the pre-refactor images (manual hardware check and on-target serial log check)
- [ ] 6.3 Build `make ZONE=1` and `make DIAG=psci`, boot each on the board, and check that the zone boot lines (`ZONE map ...`, `zone inhibit: ...`) and the `PSCI diag:` lines appear as they did before the refactor, followed by `core1 alive` (on-target serial log check)
- [ ] 6.4 Run `make -C tests` and check that every host test, including the new console reader test, passes, and that `docs/firmware_architecture.html` still matches the refactored code. Update its `CKernel` card and component table to list the new methods and files, then open the page in a browser to check it (host unit test and manual check)

## Workflow follow-up

- Archive the change once the board checks pass. With `skip_specs: true`, no main spec is updated.
- After `add-az-el-zone-inhibit` is archived, start the separate core/ refactor (an `Axis` class in `Monitor`, text formatting moved out of `monitor.cpp`, and a single output path in `safety_core.cpp`).
