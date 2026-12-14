# Design

## Context

See proposal.md for the motivation. The facts that shape the approach:

- **Elevation path in a `ZONE=1` build.** `SafetyCore::ReadFrames` fills `in.ssiEl`:
  - with a separate clock, through `m_ssiEl->ReadFrame()`;
  - with a shared clock, through `m_ssi->ReadFramePair()`.

  `Monitor::Step` then runs the elevation `EncoderMonitor`:
  - trusted after 2 agreeing valid frames;
  - a frame more than `SSI_JUMP_MAX_COUNTS` (300) from the last position is invalid;
  - 3 invalid frames in a row declare `encoder-fault el`.

  After that come `AxisMdeg`, `crossEl` (elevation vs the external pitch, tolerance
  0.10 rad, 20 ms) and `ZoneInhibit`.
- **XSET (`core/status_codec`).** The signed request is 56 bytes:
  - a `param` byte;
  - a `u32` value;
  - one replay counter shared by all parameters, and a rate limit of 10 per second.

  `SetGuard::Check` rejects any `param != XSET_PARAM_CROSS_TOL` with `BadParameter`.
  The 60-byte XSAK reply carries `result`, `bootId`, `counter`, a `u32` value and a
  `u32` generation. `tools/se_protocol.py` already takes a `param` argument in
  `encode_xset`.
- **The simulator.** `tools/ext_encoder_sim.py --follow HOST` already polls the status
  reply and derives yaw from it. Pitch is only fixed or swept.
- **The bench.** The board has one AHM58N on azimuth (GPIO11/9) and nothing on GPIO10/5.
  An inhibit LED or meter is on GPIO27.

## Goals / Non-Goals

**Goals:**

- Reach any (az, el) point on the bench: azimuth from the real shaft, elevation from the
  console.
- Leave every line of `Monitor`, `EncoderMonitor`, `CrossCheck` and `ZoneInhibit`
  untouched. The manual source has to look like an encoder to them.
- Make it impossible to build or enable by accident. Make it obvious in every output when
  it is on.

**Non-Goals:**

- Simulating encoder faults from the console. Unplugging is the real azimuth test;
  elevation faults stay with the real encoder in `add-az-el-zone-inhibit` 7.1.
- A smooth trajectory planner: a constant slew rate is enough.

## Decisions

### D1. Build switch `EL_SOURCE=manual` → `CFG_EL_SOURCE_MANUAL`

- `make ZONE=1 EL_SOURCE=manual` adds `-DCFG_EL_SOURCE_MANUAL=1`. Any other
  `EL_SOURCE` value fails the make with a message.
- `core/config.h` has:

  ```c++
  static_assert(!EL_SOURCE_MANUAL || ZONE_INHIBIT,
                "EL_SOURCE=manual needs ZONE=1");
  ```
- The boot line's version gains `+manual-el` (`safety-encoder SE-0.1.0+manual-el, built …`).
  `cfg::BUILD_ID` stays `SE-0.1.0`: it is a fixed 8-byte field in every status reply, so
  in status the manual build is marked by zone flag `0x10` (D5) instead. (Decided during
  apply, 2026-12-14.)

*Alternative:* a runtime switch (a console command or an XSET to enable it). Rejected: it
would put a test path into every zone build.

### D2. `ManualElPort` behind `ISsiPort`, with the logic in `core/`

- **Pure part, `core/manual_el.{h,cpp}`, host-tested:**
  - `ManualElSource { int32_t targetMdeg; int32_t outMdeg; }`.
  - `Step()` moves `outMdeg` toward `targetMdeg` by at most `EL_MANUAL_SLEW_MDEG_PER_MS`
    (default 30, which is 30°/s).
  - `Frame(SsiRawFrame*)` converts `outMdeg` to a raw count (the inverse of `AxisMdeg`:
    `EL_ZERO_RAW + MdegToCounts(outMdeg, EL_RATIO)`, wrapped to the encoder's count range)
    and encodes a 25-clock frame in the format `DecodeSsiFrame` accepts: valid idle and
    monoflop bits, status bit 0.
- **Thin wrapper, `firmware/manual_el_port.h`:**
  - `ManualElPort : ISsiPort`. `ReadFrame()` reads the latest target from `g_Shared`
    (D4), calls `Step()`, then `Frame()`.
  - It touches no GPIO.
- **Wiring.** `Core1Hardware::ssiEl` becomes `ISsiPort *`. `BitBangSsiPort` already
  implements it, and `ReadFramePair` stays on `m_ssi`.
  - In the manual build, `CKernel::CreateCore1Hardware()` creates a `ManualElPort`
    instead of the GPIO10/5 port.
  - `ReadFrames` takes the separate-clock branch, so azimuth is read alone.
  - `static_assert(!EL_SOURCE_MANUAL || !EL_SSI_SHARED_CLOCK)` fails a manual build that
    asks for a shared clock, instead of ignoring the setting.

The step per frame is far below the jump limit: 30 mdeg at `EL_RATIO` 1 is about
0.34 counts, against the 300 allowed. So the elevation `EncoderMonitor` sees a smooth,
valid encoder: it becomes trusted after 2 frames and never declares a fault.

*Alternative:* inject at the `Monitor` level, with a new input field. Rejected: it would
change `Monitor` and skip the trust, jump and frame-decode path this test is meant to
exercise.

### D3. The target over XSET parameter 2

- `XSET_PARAM_TEST_EL = 2`. The XSET `u32` value is the target as a two's-complement
  `int32` in millidegrees.
- `SetGuard` keeps its checks and their order: HMAC, boot ID, replay counter, rate limit.
  The parameter test becomes:
  - **param 1:** the existing tolerance bounds, then Forward. Unchanged.
  - **param 2 in a manual build:** reject with `OutOfBounds` if the value is outside
    [`EL_TRAVEL_MIN_MDEG`, `EL_TRAVEL_MAX_MDEG`]. Otherwise return a new action,
    `ApplyLocal`.
  - **param 2 in any other build, or any other param:** `BadParameter`, as today.
- `ApplyLocal` is handled by `StatusServerTask::HandleSet` on core 0:
  - write the target to the mailbox (D4);
  - bump the target generation;
  - reply with an XSAK at once: `Applied`, value = the new target, generation = the
    target generation;
  - log `TESTEL target=<deg> gen=<n>`.
- No round trip to core 1 is needed. Unlike the tolerance, the target has no apply rule
  that depends on the latched state.

### D4. Cross-core target: one `SeqlockMailbox<int32_t>`

- `g_Shared.testElTarget`, written by `StatusServerTask` and read by core 1 every cycle,
  exists only in the manual build.
- If the read fails (torn 3 times), core 1 keeps the previous target, as the external
  mailbox does.
- At boot the target is `EL_MANUAL_START_MDEG` (default 45 000), and `outMdeg` starts
  there too. A `static_assert` checks that it lies within the elevation travel.

### D5. Markers

- **Boot.** Right after the build line, the board prints at warning level:
  `TEST BUILD: elevation is manual (start <deg>, slew <deg>/s)`.
- **Status v4.** Zone flag bit `0x10` means manual elevation. It is 0 in every other
  build.
- **Logs.**
  - The STATUS line in the manual build gets `el_src=manual`.
  - `se_events.py` parses `TESTEL` lines and the `TEST BUILD` line.
  - `TESTEL` lines show in the console's event list as "Test elevation set to <deg>",
    styled as a notice, not a trip.

### D6. Console: `/api/test-el` and the panel control

- **se_bridge** gains `POST /api/test-el {"deg": x}`:
  - it builds XSET param 2 with `encode_xset(..., param=PARAM_TEST_EL)`, using the same
    key file and counter as `/api/tol`;
  - it returns the XSAK as JSON: `{result, target_deg, generation}`.
  - If the board's last status lacks flag `0x10`, it returns 409 without sending
    anything.
- **Panel**, shown only while the status has flag `0x10`:
  - a "TEST: manual elevation" badge on the zone panel;
  - a number input (degrees, 0.1 step, travel bounds as min/max) with a Set button;
  - clicking the map sets the elevation to the centre of the clicked row, and the click
    shows a horizontal guide line;
  - the reply's result shows next to the control.
- The panel still draws the cursor from the board's reported az/el, not from the value
  typed in. So the slew is visible, and what you see is what the board decided.

### D7. Simulator pitch follow

- `ext_encoder_sim.py --pitch-follow` derives pitch from the polled status v4 elevation
  position, the same way `--follow` derives yaw from the azimuth position:

  ```
  theta_el = (el_position mod 4096) * 2*pi / 4096
  pitch    = (theta_el - PITCH_OFFSET) / PITCH_SIGN
  ```

  The board's elevation cross-check compares `PITCH_SIGN * pitch + PITCH_OFFSET` with
  the raw single-turn angle of the elevation SSI position, not with the elevation in
  degrees. The two differ unless `EL_ZERO_RAW` is 0 and `EL_RATIO` is 1, so the raw
  position is the one to follow (corrected during task 5.3).

  It uses `--pitch-sign` and `--pitch-offset` to match `CFG_PITCH_*`.
- It needs `--follow HOST`, which owns the status poll. Using it without `--follow` is
  a usage error.
- **Fault injection:** typing `offsetp X` adds X rad to every published pitch. This is
  the bench test for `discrepancy el`.

### Pins and timing

- **Pins:** none new.
  - In the manual build, GPIO10 and GPIO5 are not configured and stay inputs.
  - GPIO27 (inhibit, high = allowed, read back) and GPIO17 (relay) are unchanged.
  - Azimuth stays on GPIO11 (clock) and GPIO9 (data).
- **Timing per 1 ms cycle, worst case:**

  | Step | µs |
  |---|---|
  | Azimuth idle check and read | about 165 |
  | Manual elevation step and frame encode | < 2 |
  | Rest (checks, zone lookup, outputs, publish) | inside today's figure |
  | **Expected `cyc_max`** | **about 170** (below `ZONE=1` separate clock at 327) |
  | **Measured `cyc_max`** (2026-12-14, task 6.1, 10.5 min running) | **169**, largest gap 1000 |
  | Budget | 500 |

- Polling the status at 10 Hz (`--follow`) and sending XSET at up to 10/s run on core 0
  and do not touch the 1 ms cycle.

## Risks / Trade-offs

- [Someone flashes the manual build to a real mount.] → Every output shows it: the build
  boot-line suffix `+manual-el`, the warning line at boot, status flag `0x10`, the STATUS field,
  and the console badge. `docs/bringup.md` says to use it on the bench only. The build
  also needs two explicit make variables.
- [The console sends a target before it knows the board's build.] → se_bridge refuses
  (409) unless the board reports `0x10`, and the board refuses param 2 in any other
  build anyway.
- [Without `--pitch-follow`, the board trips `discrepancy el` 20 ms after the first
  target away from pitch.] → That is the correct behaviour, not a bug. bringup.md gives
  the full command line, and the trip shows the cross-check is live.
- [A fake elevation hides an elevation-encoder problem.] → It is only for the polygon and
  the panel. The real-encoder checks stay as `add-az-el-zone-inhibit` 7.1 and 7.2.
- [XSET's shared replay counter: tolerance and elevation requests from two tools could
  race.] → Both go through se_bridge, which owns the one counter. A rejected `Replay` is
  harmless and visible in the reply.

## Migration Plan

This adds a build-time option; default builds are unchanged. To roll back, build without
`EL_SOURCE=manual`, or revert the change.
