# Tasks

## 1. Build switch (D1)

- [ ] 1.1 Add `CFG_EL_SOURCE_MANUAL`, `EL_MANUAL_START_MDEG` (45000) and `EL_MANUAL_SLEW_MDEG_PER_MS` (30) to `core/config.h`, with `static_assert`s for: manual needs `ZONE_INHIBIT`; manual excludes `EL_SSI_SHARED_CLOCK`; the start angle lies within the elevation travel; the slew is 1..`SSI_JUMP_MAX_COUNTS` counts per cycle at `EL_RATIO`. Add `EL_SOURCE=manual` to `firmware/Makefile` (any other value fails with a message naming `EL_SOURCE`), and the `+manual-el` build-ID suffix. Extend the config compile checks in `tests/` with these cases. Verify that `make -C tests` passes; that `make ZONE=1 EL_SOURCE=manual` builds; that `make EL_SOURCE=manual` and `make ZONE=1 EL_SOURCE=dial` fail with their messages; and that `make` and `make ZONE=1` produce images the same size as before this change (host unit test and build check)

## 2. Manual elevation generator (D2, D4)

- [ ] 2.1 Write `core/manual_el.{h,cpp}` (pure): `ManualElSource` with `SetTarget`, `Step` (slew toward the target, stop exactly on it) and `Frame` (manual elevation, to raw count through `EL_ZERO_RAW`/`EL_RATIO`, to a 25-clock frame). Add it to both Makefiles. Verify with host unit tests in `tests/test_manual_el.cpp`:
  - `Frame` → `DecodeSsiFrame` → `AxisMdeg` returns the manual elevation within 1 count, at the travel ends, at 0, and at the start angle;
  - a 45° → 15° step takes exactly 1000 steps with no step above 30 mdeg;
  - feeding the frames into `EncoderMonitor` gives trusted after 2 frames, and 0 jump and invalid counts over a 10-minute run of 100 random in-travel targets (spec "No fault from the manual source");
  - `SetTarget` keeps the previous target when given a value outside the travel.

  (host unit test)

## 3. Protocol (D3, D5)

- [ ] 3.1 Add `XSET_PARAM_TEST_EL = 2` and zone flag `0x10` to `core/status_codec`. Change `SetGuard::Check` as in D3: param 2 in a manual build checks the elevation travel and returns `ApplyLocal`; in other builds it stays `BadParameter`; the order of checks is unchanged. Add `PARAM_TEST_EL` and flag `0x10` to `tools/se_protocol.py`. Verify with host unit tests in `tests/test_tolerance_protocol.cpp` and `tests/test_status_v4.cpp`, built both ways (manual and plain zone):
  - spec "Target accepted", "Target out of travel", "Replayed request", "Bad signature", "Rate limited", "Normal zone build";
  - flag `0x10` is set only in the manual build.

  Also verify that `tests/tools/test_se_protocol.py` round-trips param 2 with a negative value (host unit test)

## 4. Firmware (D2, D3, D4, D5)

- [ ] 4.1 Change `Core1Hardware::ssiEl` to `ISsiPort *`. Add `firmware/manual_el_port.h` (`ManualElPort : ISsiPort`, reading `g_Shared.testElTarget` each cycle and keeping the previous target on a failed read). Create it in `CKernel::CreateCore1Hardware()` in the manual build, with GPIO10/5 left unconfigured. Verify that `make`, `make ZONE=1`, `make ZONE=1 EL_SOURCE=manual`, both `FAULT=` variants with `ZONE=1 EL_SOURCE=manual`, and `make ZONE=1` with `CFG_EL_SSI_SHARED_CLOCK` temporarily 1 all build with `-Werror`. Also verify with `nm` that the manual image has no reference to the GPIO10 port constructor path (build check)
- [ ] 4.2 In `StatusServerTask::HandleSet`, handle `ApplyLocal`: write the mailbox, bump the generation, reply with the XSAK (`Applied`, target, generation), and log `TESTEL target=<±deg.mmm> gen=<n>`. Add the `TEST BUILD: elevation is manual (start <deg>, slew <deg>/s)` warning line before core 1 starts, and `el_src=manual` in `FormatStatus` for the manual build. Verify with host unit tests of the text functions in `core/log_format` (exact strings, both builds), and that `tests/interop/fake_board.cpp` built as a manual build answers param 2 (`make -C tests fake-board`) (host unit test)
- [ ] 4.3 Update `docs/firmware_architecture.html`: `ManualElPort` in the `SafetyCore` hardware group with the note "EL_SOURCE=manual only"; `g_Shared.testElTarget` in the shared table; XSET param 2 in the component table. Verify with the tag-balance check, and by opening the page in a browser (host script check and manual check)

## 5. Tools and console (D6, D7)

- [ ] 5.1 `tools/se_bridge.py`: add `POST /api/test-el {"deg": x}` (signed XSET param 2 with the shared counter; 409 without sending when the latest status lacks flag `0x10` or no status has been received; the XSAK as JSON). `tools/se_events.py`: parse `TESTEL` and `TEST BUILD` lines. Verify with `tests/tools/test_se_bridge.py` and `test_se_events.py` against the manual-build fake board: spec "Set from the field" at the API level, "Control hidden on a normal build", "No status yet", "Board rejects the target" (host unit test)
- [ ] 5.2 Zone panel in `tools/se_bridge_page.html`: the TEST badge, the bounded number field with a Set button, click-a-row to set, the result text, and "Test elevation set to <deg>" in the event list; all hidden unless flag `0x10`. Verify with `tests/tools/browser_check.py` against both fake-board builds (control present and absent), and with `contrast_check.py` for the badge (host script check and manual check in the browser)
- [ ] 5.3 `tools/ext_encoder_sim.py`: `--pitch-follow` (with `--pitch-sign`, `--pitch-offset`; a usage error without `--follow`) and the `offsetp X` stdin command. Verify with a unit test that runs the simulator against the fake board: the pitch tracks the status elevation; `offsetp 0.2` shifts it by 0.2 rad; `--pitch-follow` alone exits non-zero with no publish (host unit test)
- [ ] 5.4 Document the one-encoder polygon test in `docs/bringup.md`: the build command, the bench-only warning, the simulator command line with `--follow --pitch-follow`, using the panel, and what to expect. Add a note in `docs/zones.md`. Verify that every documented command runs as written against the fake board (manual check)

## 6. On the board

- [ ] 6.1 Build `make ZONE=1 EL_SOURCE=manual` and boot it from RAM over TFTP (no eMMC write), with `ext_encoder_sim.py --follow <board> --pitch-follow`, the console open, and the inhibit LED on GPIO27. Check on the serial log and the bench:
  - the `TEST BUILD` line and `+manual-el` build ID;
  - el=+45.000 trusted;
  - `el_src=manual` in every STATUS line;
  - after `ack`, `cyc_max` ≤ 500 µs after 10 minutes (expected about 170), recorded in design.md;
  - with the shaft held at a zone column, setting elevation into and out of the zone from the panel gives exactly one `ZONE inhibit` and one `ZONE clear` line, and the LED and the panel's Inhibit box follow;
  - `offsetp 0.2` trips `discrepancy` naming `el` with the LED off;
  - unplugging the azimuth encoder trips `encoder-fault` naming `az` with the LED off.

  This is an on-target serial log check plus a manual hardware check.
- [ ] 6.2 Boot the plain `make ZONE=1` image from RAM and check that there is no `TEST BUILD` line and no `el_src=` field, that flag `0x10` is clear, and that the console shows no test control. Check that `/api/test-el` returns 409 (on-target serial log check and manual check in the browser)

## Workflow follow-up

- When `add-ssi-position-limit-monitor` and `add-az-el-zone-inhibit` are archived, decide whether `manual-elevation-test-source` stays a separate main spec or becomes a delta to `zone-inhibit`.
- Archive this change after 6.1 and 6.2 pass.
