# Proposal

## Why

The zone build (`add-az-el-zone-inhibit`, `make ZONE=1`) needs an elevation encoder, and
the bench has only the azimuth encoder. With nothing on GPIO10, the board declares
`encoder-fault el` and keeps the inhibit low. So the polygon logic (the bitmap lookup,
the hysteresis ring, the inhibit pin and its readback, the zone events and the console's
zone panel) cannot be exercised on the board until that encoder arrives (tasks 7.1 and
7.2 of that change). This change adds a test-only elevation source, set from the operator
console, so every point of the map can be reached with one real encoder: azimuth from the
shaft, elevation typed in.

## What Changes

- **Manual elevation source (test build only).**
  - A new build flag, `make ZONE=1 EL_SOURCE=manual` (`CFG_EL_SOURCE_MANUAL`), replaces
    the elevation SSI read with a `ManualElPort`. It implements `ISsiPort` and produces
    valid SSI frames for a commanded elevation.
  - The build fails if the flag is set without `ZONE=1`.
  - Everything above the port runs unchanged: `EncoderMonitor` trust and jump checks, the
    axis conversion, the pitch cross-check, `ZoneInhibit`, the readback and the events.
- **Slew-limited target.**
  - The port moves its output toward the commanded angle at a fixed build-time rate
    (default 30°/s), so consecutive frames always pass the jump check
    (`SSI_JUMP_MAX_COUNTS`).
  - The cursor sweeps across zone edges, so the hysteresis ring is exercised.
  - At boot the target is a build-time start angle (default 45°), clamped to the
    elevation travel.
- **Setting the target over the network.**
  - A new signed XSET parameter, `XSET_PARAM_TEST_EL` (2), carries the target in
    millidegrees. It reuses the HMAC key, boot id, replay counter and rate limit of the
    tolerance request.
  - Only a manual-elevation build accepts it. Every other build rejects it as an unknown
    parameter, exactly as today.
  - A target outside the elevation travel is rejected, not clamped.
  - The XSAK reply reports applied or rejected, plus the current target.
- **Visible everywhere.**
  - The boot log prints `TEST BUILD: elevation is manual`.
  - The status v4 zone flags gain a "manual elevation" bit.
  - Each accepted target is logged as `TESTEL target=<deg>`.
- **Operator console.**
  - `se_bridge` gains `POST /api/test-el {"deg": x}`, which sends the signed XSET.
  - In a manual-elevation build, the zone panel shows a TEST badge and a "Test elevation"
    control: a number field with a Set button.
  - Clicking a row on the map sets the elevation to that row's centre.
  - The panel still only shows the board's decision; it does not compute the inhibit.
- **Pitch that follows.** `tools/ext_encoder_sim.py` gains `--pitch-follow`, which copies
  pitch from the board's status elevation (as `--follow` does for yaw), and an
  `offsetp X` fault injection. This keeps the elevation-vs-pitch cross-check active and
  testable.

## Effect on the safe state and fault reaction

- **Normal and plain `ZONE=1` builds:** unchanged. They do not contain the manual port.
  They reject the new XSET parameter as unknown, so the network cannot set elevation on
  them.
- **Manual-elevation build:** a test build only, never for a real mount. Every safety
  check stays active:
  - the trust and jump checks, and the pitch cross-check (with a latched `discrepancy el`
    trip);
  - the inhibit readback (`output-mismatch`);
  - the azimuth window, the watchdog and the relay.

  The inhibit's safe state is unchanged: pin low whenever the position is untrusted, the
  board is tripped, or the point is in a zone or outside the map. The only difference is
  where elevation comes from, and the boot line, status flag and console badge make that
  impossible to miss.
- A rejected or lost XSET leaves the target where it was. The manual source never
  produces an invalid frame by itself, so it cannot cause an `encoder-fault el` trip.

## Out of scope

- Any change to `Monitor`, `ZoneInhibit`, the zone map format or `tools/zone_map.py`.
- A manual azimuth, or manual inputs in non-zone builds.
- Changing the zones at run time.
- Weakening or disabling the pitch cross-check, or any other check, in the test build.
- The real elevation encoder bring-up (`add-az-el-zone-inhibit` 7.1, 7.2), which stays
  as it is.
- Moving the mount.

## Capabilities

### New Capabilities

- `manual-elevation-test-source`: the test-build elevation source:
  - the build switch and its guard;
  - the slew-limited synthetic frames;
  - the signed XSET target parameter and its validation;
  - the boot, log and status markers;
  - the console control and `/api/test-el`;
  - the simulator's pitch follow.

### Modified Capabilities

None in `openspec/specs/`. The XSET protocol (`frontend-status-interface`) and the zone
behaviour (`zone-inhibit`, `zone-map-view`) this change extends are still specified only
in the active changes `add-ssi-position-limit-monitor` and `add-az-el-zone-inhibit`.
`design.md` lists the effects on them; delta specs follow once those changes are archived.

## Impact

- **core/:**
  - `config.h`: `CFG_EL_SOURCE_MANUAL`, slew rate and start angle, and the guard against
    use without `ZONE`;
  - `status_codec`: `XSET_PARAM_TEST_EL`, the zone flag bit, and the XSAK fields for this
    parameter;
  - a pure, host-tested slew and frame generator (target to raw count, to 25-bit frame).
- **firmware/:**
  - `ManualElPort`, chosen in `CKernel::CreateCore1Hardware()`;
  - the target mailbox in `g_Shared` (core 0 to core 1);
  - `StatusServerTask` handles the new parameter;
  - the boot and log lines.
- **tools/:**
  - `se_bridge.py`: `/api/test-el`;
  - `se_bridge_page.html`: the badge and the control;
  - `ext_encoder_sim.py`: `--pitch-follow` and `offsetp`;
  - `tools/se_protocol.py`: the new parameter.
- **Makefile:** `EL_SOURCE=manual`.
- **Tests:**
  - host unit tests for the generator and the XSET parameter;
  - fake-board and bridge tests;
  - a bench run: turn the shaft at several typed elevations and watch the inhibit pin,
    the events and the panel.
- **Docs:** `docs/bringup.md` (how to run the polygon test with one encoder),
  `docs/zones.md`.
- **Cycle time:** no added SSI read in the manual build, so `cyc_max` should drop below
  the separate-clock `ZONE=1` figure (327 µs).
