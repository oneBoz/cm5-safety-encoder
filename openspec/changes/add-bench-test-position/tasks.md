# Tasks

## 1. Configuration

- [x] 1.1 Add `CFG_TEST_POS` (2048) and `CFG_TEST_POS_HYST` (16) with range `static_assert`s to `core/config.h`, and the `make TEST_POS=`/`TEST_POS_HYST=` options to `firmware/Makefile`; verified with `make -C firmware -n TEST_POS=3000` showing `-DCFG_TEST_POS=3000`
- [x] 1.2 Add `TEST_POS=16777216` and `TEST_POS_HYST > TEST_POS` cases to `tests/config_check.sh`; verify with `make -C tests check-config` that each fails naming the constant

## 2. Safety cycle events

- [x] 2.1 Add `PosAbove`/`PosBelow` events with hysteresis, trusted positions only, to `Monitor::Step`, and their log lines to `FormatEvent`; verified by host unit tests `mon_test_pos_notifies_without_tripping`, `mon_test_pos_while_running`, `mon_test_pos_held_while_untrusted` (`make -C tests run`: 156 tests, 0 failed)
- [x] 2.2 Document the feature in `docs/bringup.md` §5 (Bench test position); verified by checking that the documented `make -C firmware TEST_POS=3000` passes the define

## 3. Operator console

- [x] 3.1 Classify `POS above` / `POS back at or below` in `tools/se_events.py`, and add their glyphs and colours to `tools/se_bridge_page.html`; verified by `tests/tools/test_se_events.py` (`python3 -m unittest tests/tools/test_se_events.py tests/tools/test_se_bridge.py`: 26 tests OK)
- [x] 3.2 Add a malformed `POS above two pos=x` line to the `test_se_events.py` sample and check that it is ignored; verify with the same unittest command

## 4. Board verification

- [x] 4.1 Build `k.img` (`scripts/deploy.sh`), boot it over TFTP, turn the shaft past half a turn and back, and verify on the serial log that `POS above 2048` and `POS back at or below 2032` each appear once per crossing, the latched trip reason is unchanged, and the operator console lists both within 1 s
  - Done 2026-12-07, with two deviations: the board now autoboots from the eMMC, so the image was written with `flash.py` instead of TFTP; and the shaft sat near position 16300000 (wrapped multiturn), so the image was built with `make TEST_POS=16302080`. The serial log showed 5 `POS above 16302080` and 5 `POS back at or below 16302064` lines, alternating one per crossing, with the board `tripped: power-up` throughout. The operator showed the events in the console.
