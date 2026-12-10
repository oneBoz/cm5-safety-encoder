# Design

## Context

See proposal.md for the motivation. The board today:
- reads one SSI encoder (AHM58N, 24 bits: 12 for turns, 12 within a turn) on core 1 every 1 ms;
- checks it against a 1-D window in raw counts, and cross-checks it against the external yaw;
- drives one latched relay (GPIO17).

The safety logic is a pure function in `core/` (`Monitor::Step`), host-tested; `firmware/` is the thin hardware layer.

The worst cycle seen on the board is 163 µs of 1000 µs (L7 log, `cyc_max`). An SSI read at 200 kHz is 25 clocks × 5 µs = 125 µs, plus at least 40 µs of idle check.

The behaviour this change extends is specified in the still-active change `add-ssi-position-limit-monitor`, not in main specs:

| Its spec | Effect of this change |
|---|---|
| encoder-acquisition | applies unchanged to a second encoder (elevation, 13 or 24 bits, D2) |
| position-limit-monitoring | window in azimuth degrees (spec `zone-inhibit`, "Azimuth hard window"); trips gain an axis |
| position-cross-check | adds elevation vs pitch; azimuth vs yaw still compares within one revolution (az mod 360) |
| external-encoder-input | "Pitch is reported only" no longer holds: pitch is cross-checked |
| safe-output | a second output (inhibit) with its own readback; the relay rules are unchanged |
| frontend-status-interface | a new response version 4 carries the zone fields; versions 1–3 are unchanged (D8) |

Main spec `test-position-notification` is unaffected: it stays on the raw azimuth position.

## Goals / Non-Goals

**Goals:**
- **The 1 ms cycle stays 1 ms:** the worst cycle with both encoders stays at or below 500 µs.
- **Zone decision in constant time:** integer arithmetic only, no polygon maths on the board.
- **One implementation of map generation and hashing**, shared by the build and the console, so their hashes cannot disagree by construction.
- **The single-encoder bench keeps building and running unchanged**, until the elevation encoder arrives.

**Non-Goals:**
- A dynamic (pulsed) inhibit output; see Risks.
- Run-time map upload.
- Polygon offsetting by exact geometry: the margin is applied in whole cells (D4).

## Decisions

**D1. Feature switch `CFG_ZONE_INHIBIT` (default 0).**
- At 0, the firmware is today's single-axis monitor, bit for bit in behaviour, and the bench set-up and tutorial stay valid.
- At 1, it needs the elevation encoder, the map and the inhibit pin.
- `make ZONE=1` sets it, like `TEST_POS`.

*Alternative:* switching over for good. Rejected: there is no elevation encoder on the bench yet, and L7 of the tutorial describes the single-axis board.

**D2. Pins and SSI timing.** All pins are on the 40-pin header, BCM numbering.

| Signal | GPIO | Pin | Note |
|---|---|---|---|
| SSI clock, azimuth (today) | 11 | 23 | unchanged |
| SSI data, azimuth (today) | 9 | 21 | unchanged |
| SSI data, elevation | 10 | 19 | through a second RS-422 receiver channel |
| SSI clock, elevation (only if not shared) | 5 | 29 | second RS-422 driver channel |
| Relay (today) | 17 | 11 | unchanged |
| Inhibit output | 27 | 13 | high = allowed; 10 kΩ pull-down; read back on the same pin |

There are two ways to read the elevation encoder:
- **Shared clock** (preferred): one 25-clock burst on GPIO11, with GPIO9 and GPIO10 sampled on the same edge. This works only if the elevation encoder's frame has the same length and timing as the azimuth one. A singleturn encoder that pads to 24 data bits + S qualifies; one that sends 13 bits does not.
- **Separate clock**: a second burst on GPIO5, after the azimuth read.

`CFG_EL_SSI_SHARED_CLOCK` selects between them. Separate is the default, because it works with any frame.

**D3. Timing budget (per 1 ms cycle, worst case).**

| Step | Shared clock | Separate clock |
|---|---|---|
| Azimuth idle check + read (today) | 165 µs | 165 µs |
| Elevation read | +5 µs (extra sampling) | +165 µs |
| Checks, conversion, zone lookup, hysteresis | < 5 µs | < 5 µs |
| Rest of today's cycle (decide, outputs, publish) | ~ 0 µs (inside the 163 µs seen) | ~ 0 µs |
| **Expected worst** | **≈ 175 µs** | **≈ 335 µs** |
| Budget (goal) | 500 µs | 500 µs |

The overrun supervision (> 2 ms between cycle starts) is unchanged. `cyc_max` in STATUS shows the real figure, and task 7.x records it.

**D4. Map generation: rasterise, then grow by whole cells.**
- `tools/zone_map.py` (standard library only) reads `zones/az_el.json`: travel, cell size, `margin_deg`, and polygons as lists of [az, el] in degrees.
- **Step 1, raster:** a cell is 1 if the polygon touches it. That means any cell corner inside the polygon, any polygon vertex inside the cell, or any polygon edge crossing a cell edge.
- **Step 2, grow by the margin:** every cell within ⌈margin / cell size⌉ cells of a 1 cell becomes 1, counting diagonal neighbours as 1 cell away (Chebyshev distance).
- **Step 3, exit ring:** a second bitmap is the result grown by 1 more cell. The firmware uses it for hysteresis.
- The output is `firmware/zone_map.h`: a header record (columns, rows, cell size and origin in millidegrees), the enter bitmap, the exit bitmap, and the hash.

*Alternative:* exact polygon offsetting (a Minkowski sum). Rejected: complex, and growing in whole cells is never smaller than the exact margin, so it errs on the safe side.

At 1° × 1° over 540° × 90°, each bitmap is 48 600 bits (6 075 bytes), so the two are about 12 KB of constant data.

**D5. Fixed-point angles on core 1.**
- Positions become `int32` millidegrees: `(raw − zero)` as a signed 24-bit difference × 360 000 / (4096 × ratio).
- The cell index is integer division by the cell size.
- The cross-check converts to radians as today (double, already used).
- This keeps the lookup exact and the same on the Mac and the board.

**D6. The inhibit is a separate small state machine in `core/`.** It is `ZoneInhibit::Step(running, azTrusted, elTrusted, cell) -> {pinHigh, cause, event}`, with cause one of `none`, `zone`, `position`, `tripped` or `outside`. The latched `Monitor` only feeds it. Its readback mismatch goes back into the Monitor's conditions as `output-mismatch`, a latched trip. It is pure, so all the spec scenarios run on the host (`make -C tests`), including the 1000-cycle edge jitter case.

**D7. Hash: SHA-256 over the canonical bytes, computed in one place.**
- The canonical bytes are the header record, then the enter bitmap, then the exit bitmap.
- `tools/zone_map.py` writes the hash into `zone_map.h`. The firmware also recomputes it once at boot with `core/sha256`; a mismatch means the build or flash is corrupt, and the board refuses to leave the `power-up` trip.
- se_bridge imports `tools/zone_map.py` to compute the file's hash, so the console and the build cannot disagree.

**D8. Status protocol: a new version 4, the older ones unchanged.**
- A version 4 request gets a 156-byte response: bytes 0–79 as in version 3 (byte 4 = 4), then the zone block (layout in `core/status_codec.h`), then SHA-256 over bytes 0–123. The zone block holds flags (enabled, elevation trusted, cell inside, inhibit), cause, cell, az/el in mdeg, the elevation raw position, the 16-digit map hash, and the azimuth window in mdeg.
- Versions 1–3 are unchanged, so existing clients keep working against a zone build; a single-axis build answers version 4 too, with the zone block zero.
- The STATUS log line gains `az=… el=… cell=c,r inhibit=0|1 cause=… map=…` in the zone build only. An untrusted position prints as `untrusted`, a cell outside the map as `none`.
- The serial-only parser in `tools/se_events.py` reads these too, and se_bridge asks for version 4.

**D9. Console panel.**
- A new panel in `tools/se_bridge_page.html`, reusing the concept sketch's SVG approach: grid, polygons, cursor, Inhibit box.
- Its data comes from `/api/status`, and from a new `/api/zones` (GET only) that returns the zone file's polygons, grid and hash.
- No other endpoint changes; there is no write endpoint.
- The staleness limit is 2.5 s, as in `SERIAL_STALE_S`.

## Risks / Trade-offs

- **A firmware hang holds the inhibit high for up to 1 s** (the watchdog timeout); the relay has the same exposure today. → Accepted for this change, and documented in the spec. Mitigation path: a follow-up change for a dynamic output. Core 1 toggles the pin at 1 kHz into an external retriggerable monostable, so a hang drops the output within about 2 ms.
- **The zone is only as good as the zero calibration:** a wrong `AZ_ZERO_RAW` shifts every zone. → Bring-up step: point at two known landmarks and check az/el in STATUS before enabling motion. The margin covers the residual error. The STATUS line shows the angles, so the check needs no new tools.
- **Separate clock reads take 335 µs, a third of the cycle.** → Still under the 500 µs goal. A shared clock cuts it to ~175 µs when the encoder allows. The overrun supervision catches any surprise.
- **Coarse cells inhibit more than the polygon.** → That is the safe direction. A smaller cell size (0.5°) quadruples the map to about 48 KB, which is still fine.
- **The edge-of-travel wrap at the elevation encoder is a mounting constraint the firmware can't see.** → It is a build-time check of the configured numbers, plus a bring-up step: sweep elevation 0 → 90° and check for no jump in STATUS.
- **Hash mismatch is shown, not enforced, in the console.** → Intended: the board is the authority, and the console only warns.

## Migration Plan

1. Land with `CFG_ZONE_INHIBIT=0`. Behaviour is unchanged, and all existing tests and the tutorial stay valid.
2. Fit the elevation encoder, the receiver channel and the inhibit driver, and update `docs/wiring.html` and `docs/bringup.md`.
3. Build with `make ZONE=1`, flash with `flash.py`, calibrate the zeros, and check cyc_max and the zone events on the board.
4. **Rollback:** `flash.py --rollback`, or rebuild with `ZONE=0`.

## Open Questions

These can be answered later without changing the approach, specs or tasks:
- **The elevation encoder model.** Its frame format picks shared or separate clock (D2), a configuration value.
- **Real values:**
  - the gear ratios;
  - the azimuth travel and window (−270° … +270° and ±300° are examples);
  - the cell size (default 1°);
  - `margin_deg` (needs the top slew speed and the reaction time of whatever acts on the inhibit);
  - the zeros.
- **The external channel's pitch convention:** its sign and offset, like `YAW_SIGN`/`YAW_OFFSET_RAD`.
- **GPIO27 for the inhibit** is a placeholder, like GPIO17 for the relay today.
