# Tasks

## 1. Core logic (D2, D3, D4, D5)

- [x] 1.1 `core/config.h` and `firmware/Makefile`: add `EXT_SWITCH=1` → `CFG_EXT_SWITCHABLE`, the two endpoints, `EXT_BOOT_SOURCE` (sim with `DIAG=extfe`), and the build error with `SINGLE_NIC=1`. Verify: the default, `ZONE=1` and `EXT_SWITCH=1 DIAG=extfe` builds succeed; `EXT_SWITCH=1 SINGLE_NIC=1` fails naming both flags; the default build's behaviour is unchanged (build check)

  Done 2026-12-14: default 366280 B (was 366056: the generation check in `Monitor::Step` is in every build; behaviour unchanged, parameter 3 still `bad-parameter`), `ZONE=1` 390872 B, `EXT_SWITCH=1` 368408 B, `EXT_SWITCH=1 DIAG=extfe` 368408 B, `EXT_SWITCH=1 DIAG=extfe ZONE=1 EL_SOURCE=manual` 393016 B with 0 warnings; `make EXT_SWITCH=1 SINGLE_NIC=1` stops at Makefile:98 naming both flags, and `tests/config_check.sh` proves the `static_assert` for `-DCFG_EXT_SWITCHABLE=1 -DCFG_SINGLE_NIC=1`.
- [x] 1.2 `core/status_codec.*`: `XSET_PARAM_EXT_SOURCE`, the `SetGuard` `extSwitch` path (`ForwardExtSource`, `out-of-bounds` above 1, `bad-parameter` when not switchable), and v4 flags 0x20/0x40. Verify with host unit tests: every result code, counter consumed before forwarding, flags set and clear, and a normal build's guard unchanged (host unit test)

  Done 2026-12-14: host tests `status_v4_ext_source_flags`, `guard_ext_source_forwarded_in_switchable_build`, `guard_ext_source_bad_value_replay_signature`, `guard_ext_source_refused_in_normal_build`. The flags are written outside the zone block, so single-axis builds report them too.
- [x] 1.3 `ExtChannel` generation check (`ExtInput.gen`) and the core 1 side of the exchange: `running` when not tripped; on `applied`, the source and generation are changed and the channel is invalid in the same cycle. Verify with host unit tests driving `Monitor`: switch refused while running; while tripped, an old-generation sample keeps the channel invalid; an ack is refused until a new-generation sample arrives, then accepted; a mismatched new source gives `discrepancy` on ack (host unit test)

  Done 2026-12-14: `Monitor::SetExtSource` and the `ExtInput.gen` check in `Step`; host tests `ext_source_switch_refused_while_running`, `ext_source_switch_old_samples_ignored_then_ack_on_new_source`, `ext_source_switch_mismatched_new_source_refused_ack`, `ext_source_same_source_and_back`, `ext_source_boot_source_param`. The source is also in the snapshot (`extSim`) for the STATUS line and status flags. The mailbox side is in 2.1.
- [x] 1.4 `core/log_format.*`: `EXTSRC` lines, ` ext_src=` on STATUS lines, and the boot line. Verify with host unit tests against exact strings (host unit test)

  Done 2026-12-14: host tests `status_line_ext_src`, `ext_source_log_lines`; 219 host tests, 0 failed.

## 2. Firmware (D1, D3, D4)

- [x] 2.1 `shared_state.h` mailboxes (`extSrcRequest`, `extSrcResult`, `extSelect`), `safety_core.cpp` applying the request, `status_server.cpp` forwarding parameter 3 and replying, and `zmq_sub.*` holding both net subsystems and reconnecting on a new generation. Verify: `EXT_SWITCH=1 DIAG=extfe` builds without warnings, and the tol-exchange stress test (`make -C tests stress`) passes with the new exchange added (host stress test)

  Done 2026-12-14: `ResultBox<Change>` templates the exchange (tolerance unchanged); `extSrcRequest`/`extSrcResult`/`extSelect`; `SafetyCore::ApplyExtSourceRequest` before `Step`; `StatusServerTask::HandleExtSource`; `ZmqSubTask` with two `ExtEndpoint`s following `extSelect`. `make -C tests stress` PASS (3 479 087 tolerance requests answered, 0 wrong), full switchable build 0 warnings.

## 3. Host tools (D5, D6)

- [x] 3.1 `tools/se_protocol.py`, `tests/interop/fake_board.cpp` (`--ext-switch`), `tools/se_bridge.py` (`POST /api/ext-source`, 400/409 cases), and `tools/se_events.py` (`ext-source`, `ext-source-refused`, `ext_src`). Verify with `make -C tests pytools`: bridge tests for applied, running, out-of-bounds, 409 on a normal fake board and when serial-only, and 400 on a bad body; event parsing tests; the Python/C++ XSET vector for parameter 3 (Python tool tests)

  Done 2026-12-14: `make -C tests pytools` 85 + 54 OK. New: `ExtSourceBridgeTest` (409 before status, 403/400 bodies, `running` while running, applied → real gen 1 with the channel invalid during the 200 ms reconnect, switched to an absent endpoint → `ext-disconnected` and the ack refused, back → valid and ack accepted, events listed), `ExtSourceRefusedOnNormalBuildTest` (409, nothing sent; direct → `bad-parameter`), serial-only 409, `test_status_ext_src`, `test_ext_source_events`, `test_cpp_parser_accepts_ext_source`, `test_ext_switch_flags`. The `BENCH BUILD` line is a kernel line after the boot id, so `se_events` matches it there (like `TEST BUILD`). The fake board gains `--ext-switch sim|real` and an `absent sim|real|none` command.
- [x] 3.2 Console: a Simulator | Real encoder switch and a BENCH: simulator badge on the External encoder card (D6). Verify with `browser_check.py` against `fake_board --ext-switch`:
  - switching while tripped shows the result within 1 s, with the badge and the event;
  - the switch is disabled with "Switch only while tripped" while running;
  - nothing is shown on a normal fake board;
  - both buttons are at least 44 × 44 px.

  Add the badge to `contrast_check.py` (browser and contrast checks)

  Done 2026-12-14: `browser_check.py` 83/83, with 10 new checks: shown with Simulator selected and the badge; disabled while running with "Switch only while tripped" and nothing sent on a click; enabled while tripped; switch to the real encoder applied in 0.05 s; Real encoder shown from the board's status and the badge gone; event listed; 44 × 44 px; nothing on the plain zone board. `contrast_check.py`: four new pairs pass in both themes (selected 7.56/5.65:1, other 18.12/13.94:1, disabled 5.17/6.30:1, focus ring 6.53/4.92:1); the BENCH badge reuses the TEST badge colours, which are already checked.

## 4. Docs

- [x] 4.1 `docs/bringup.md`: the switchable build, how to switch from the console, the tripped-only rule and what the operator sees; the protocol section lists parameter 3 and flags 0x20/0x40. Verify by following the text against `fake_board --ext-switch` (manual check)

  Done 2026-12-14: new §7.4, §6 (parameter byte 1/2/3, flags 0x20/0x40) and the console table rows. Followed §7.4's fake board commands through the bridge: boots on the simulator; refused while running (`EXTSRC refused: running`); tripped with `distance 0.5`/`0`; switched to real (gen 1), back to sim (gen 2); with `absent real`, a switch to real (gen 3) left `ext-disconnected` and the ack was refused with `ext-fault`; after `absent none` the ack was accepted; STATUS lines end with `ext_src=real`.

## 5. On the board

The switchable image is booted from RAM over TFTP and is never deployed as `k.img` or flashed. It is a bench build, so it deviates from the usual final "build k.img" task.

- [x] 5.1 Build `make EXT_SWITCH=1 DIAG=extfe`, boot it from RAM, and run the simulator with `--follow`. Then:
  - check the `BENCH BUILD … (boot source sim)` line and that every STATUS line ends with `ext_src=sim`;
  - ack, then try a switch while running: `EXTSRC refused: running`, the source is unchanged, and no trip;
  - trip it (`offset` in the simulator), switch to the real encoder from the console: `EXTSRC source=real`, the channel is `ext-disconnected` (no eth0 cable), and an ack is refused with `ext-fault`;
  - switch back to the simulator: the channel becomes valid, the ack is accepted, and the board runs.

  (on-target serial log check and manual check in the browser)

  Done 2026-12-14: run with `EXT_SWITCH=1 DIAG=extfe ZONE=1 EL_SOURCE=manual` (393016 B, boot id F6C6C521), booted from RAM. The single-axis image booted the same way, but the shaft position is outside its placeholder travel window, so it could not run. Switches were sent through the bridge's `POST /api/ext-source`, the same call the console makes. Results:
  - the BENCH line said "(boot source sim)" and STATUS lines ended in `ext_src=sim`;
  - ack accepted; a switch while running was answered `running` (`EXTSRC refused: running source=sim`), with no trip and the source unchanged;
  - `offset 0.5` tripped it on discrepancy; `EXTSRC source=real gen=3` made the channel `ext-disconnected` in the same cycle, and the ack was refused with `ext-fault (ext-disconnected)`;
  - `EXTSRC source=sim gen=4`: the channel became valid, the ack was accepted, and the board ran.

  Measured: core 0 saw the switch back to the simulator 2.3–2.8 s after it applied, because it was blocked in a connect to the absent 192.168.3.10. The board stayed tripped throughout; D7 now records this.
- [ ] 5.2 When the eth0 cable and the real external encoder are available: switch from the simulator to the real encoder while tripped, check that the channel becomes valid and the ack is accepted against the real encoder, then switch back (on-target serial log check)

## Workflow follow-up

- Archive after 5.1 and 5.2 pass. If the eth0 cable is still missing, 5.2 can move to a later change.
