# Tasks

## 1. Configuration and switch

- [x] 1.1 Add `CFG_ZONE_INHIBIT` (default 0) and the zone settings to `core/config.h` (D1, D2): per-axis zero and ratio, azimuth/elevation travel, `AZ_LIMIT_MIN`/`MAX` in degrees, cell size, the GPIO numbers (10, 5, 27) and `CFG_EL_SSI_SHARED_CLOCK`. Add `make ZONE=1` in `firmware/Makefile`. Add static_asserts for: a wrap point inside the travel, a window not containing the map, and pins clashing with 9/11/17. Verify with host test `tests/config_check.sh` cases (one passing configuration, one failing per assert), and by checking that `make` with `ZONE=0` builds a firmware whose host tests all still pass

## 2. Zone map generation (Mac)

- [x] 2.1 Write `tools/zone_map.py` (D4, D7): read `zones/az_el.json`; rasterise with "any touched cell", grow by ⌈margin/cell⌉ cells (Chebyshev), make the exit ring; write `firmware/zone_map.h` with the header record, both bitmaps and the SHA-256; `--check` exits 1 when the header is stale. Verify with host unit tests in `tests/tools/test_zone_map.py`: partly covered cell = 1 (spec "Partly covered cell"); margin and ring widths; a known hash for a fixed small map; `--check` stale → 1. Add them to `make -C tests pytools`
- [x] 2.2 Add an example `zones/az_el.json` (the concept sketch's polygon, in degrees) and its generated `firmware/zone_map.h`. Document the file format and the regenerate command in `docs/zones.md`. Verify that `python3 tools/zone_map.py --check` passes and that the doc's command runs as written

## 3. Core logic (host-tested)

- [x] 3.1 Axis conversion to millidegrees and cell index (D5). Verify with host unit tests: the spec "Azimuth beyond one turn" (+450.0°); negative angles; cell edges (exactly on a boundary goes to the higher cell); outside the map → none
- [x] 3.2 A second `EncoderMonitor` for elevation in `Monitor` (behind `CFG_ZONE_INHIBIT`). Trips name the axis in events and log text. Verify with host unit tests: spec "Elevation becomes trusted" (2 frames); "Elevation encoder fault" (3 frames → `encoder-fault` naming `el`, within 3 ms)
- [x] 3.3 `ZoneInhibit` state machine (D6): pin level, cause, enter/leave events, the exit-ring hysteresis. Verify with host unit tests covering every `zone-inhibit` scenario for "Live inhibit output", "Inhibit is not latched", "Inhibit hysteresis" (the 1000-cycle jitter case) and "Zone events"
- [x] 3.4 Elevation-vs-pitch cross-check and the azimuth window in degrees (spec "Elevation cross-check", "Azimuth hard window"). Verify with host unit tests: 0.15 rad for 25 ms trips at 20 ms + 1 cycle; 10 ms does not; +300.1° → `over-limit`; and that with `ZONE=0` the existing cross-check and window tests pass unchanged
- [x] 3.5 Inhibit readback into the `output-mismatch` trip, and the boot-time map hash recheck (D7). Verify with host unit tests: commanded low, read high → relay trip in the same cycle (spec "Output stuck high"); a corrupted bitmap byte → the board stays in the `power-up` trip
- [x] 3.6 Status and log text (D8): the snapshot fields, XRSP version bump, the STATUS line fields and the `ZONE map …` boot line. Verify with host unit tests of the status codec and the text functions (exact expected strings, as in the spec "Boot log" and "Enter and leave")

## 4. Firmware (hardware layer)

- [ ] 4.1 Elevation SSI read in `firmware/`, shared or separate clock per `CFG_EL_SSI_SHARED_CLOCK` (D2), behind the existing `ISsiPort` interface; inhibit GPIO27 output with readback and pull-down. Verify that `make ZONE=1` builds, and that `make` (ZONE=0) builds and its image boots on the board with today's serial log unchanged, apart from the build time (on-target serial log check)

## 5. Operator console

- [x] 5.1 se_bridge: parse the new XRSP version and fields; add `GET /api/zones` (polygons, grid, hash, via `tools/zone_map.py`); the serial-only parser reads the new STATUS fields. Verify with tests in `tests/tools/test_se_bridge.py` and `test_se_events.py`: fields parsed; `/api/zones` hash equals `zone_map.py`'s; a POST to it → 404 (spec "Panel is read-only")
- [x] 5.2 Zone map panel in `tools/se_bridge_page.html` (D9): grid, polygons, cursor, the Inhibit box with cause, the hash warning, staleness after 2.5 s. Verify with the fake board (`tests/interop/fake_board.cpp`, extended to send zone fields) by viewing the page in a browser for: an allowed cell; `inhibit=1 cause=position` in an allowed cell; a hash mismatch (dimmed zones, both hashes shown); the board silent for 3 s (stale)
- [x] 5.3 Document the panel in `docs/bringup.md` (operator console section) and the new STATUS fields in L7's log-reading notes only if `ZONE=1` is in use. Verify that the documented commands run as written

## 6. Hardware documentation

- [x] 6.1 Update `docs/wiring.html` and `docs/bringup.md` with the elevation encoder (second RS-422 channel, GPIO10, and GPIO5 if a separate clock), the inhibit output driver on GPIO27 with its pull-down, and the bring-up steps: zero calibration at two landmarks, the elevation sweep with no jump, the D3 timing check. Verify by manual check against D2's pin table, and that every pin in `core/config.h` appears in the wiring page

## 7. Integration on the board

- [ ] 7.1 With the elevation encoder and inhibit driver fitted, build `k.img` with `make ZONE=1` / `scripts/deploy.sh`, flash it with `flash.py`, and check on the serial log:
  - the `ZONE map` boot line, with the hash equal to `zone_map.py`'s;
  - `cyc_max` ≤ 500 µs after 10 minutes, recorded in design.md D3;
  - entering and leaving the example zone gives exactly one `ZONE inhibit` and one `ZONE clear` line, and the inhibit pin (meter or LED) follows;
  - unplugging the elevation encoder trips `encoder-fault` naming `el`, with the inhibit low.

  This is an on-target serial log check plus a manual hardware check.
- [ ] 7.2 With the same board, run the operator console and check that the panel's cursor follows the mount at 100 ms and that the Inhibit box matches the pin, by manual check in the browser

## Workflow follow-up

- When `add-ssi-position-limit-monitor` is archived, write delta specs for the capabilities this change touches (see design.md, Context table).
- Archive this change after the board checks pass.
