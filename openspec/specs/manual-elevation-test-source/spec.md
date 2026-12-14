# manual-elevation-test-source Specification

## Purpose

Lets a bench with only the azimuth encoder test the zone-inhibit logic on the board. In a dedicated test build, elevation comes from a target set in the operator console instead of an elevation encoder. Every safety check stays active, and the test build is marked in every output.

## Requirements

### Requirement: Test-build only
The manual elevation source SHALL exist only in a build made with both `ZONE=1` and `EL_SOURCE=manual`. The build SHALL fail when `EL_SOURCE=manual` is given without `ZONE=1`, when `EL_SOURCE` has any other value, or when the elevation shared clock is on. In a manual build, GPIO10 and GPIO5 SHALL NOT be driven or read, and the boot log's version SHALL end in `+manual-el` (the 8-character status build ID is unchanged).

#### Scenario: Manual build
- **WHEN** `make ZONE=1 EL_SOURCE=manual` is run
- **THEN** the image builds, and its boot log version ends in `+manual-el`

#### Scenario: Manual without the zone build
- **WHEN** `make EL_SOURCE=manual` is run without `ZONE=1`
- **THEN** the build fails with a message naming `ZONE=1`, and no image is produced

#### Scenario: Unknown source value
- **WHEN** `make ZONE=1 EL_SOURCE=dial` is run
- **THEN** the build fails with a message naming `EL_SOURCE`

### Requirement: Manual elevation frames
In a manual build, the board SHALL produce one valid elevation frame (status bit 0) every 1 ms cycle, encoding the manual elevation through the configured elevation zero and ratio, so the reported elevation equals it within 1 encoder count. The elevation encoder checks (trust after 2 frames, 300-count jump limit, fault after 3 invalid frames) SHALL run on these frames unchanged.

#### Scenario: Trusted at boot
- **WHEN** the manual build boots
- **THEN** elevation is trusted within 2 cycles of the first cycle, and the status reports el=+45.000°

#### Scenario: Azimuth encoder unplugged
- **GIVEN** the manual build is running with both axes trusted
- **WHEN** the azimuth encoder is unplugged
- **THEN** the board declares `encoder-fault` naming `az` after 3 invalid frames (3 ms) and trips the relay, the inhibit goes low with cause `position` in the same cycle, and elevation stays trusted

### Requirement: Slew-limited manual elevation
At boot, the manual elevation and its target SHALL be the build-time start angle (default 45.000°). Each 1 ms cycle, the manual elevation SHALL move toward the target by at most the build-time slew rate (default 30 millidegrees per cycle, 30°/s), and stop exactly on it.

#### Scenario: Slew to a new target
- **GIVEN** the manual elevation is +45.000° and trusted
- **WHEN** the target becomes +15.000°
- **THEN** the reported elevation decreases by at most 0.030° per cycle, reaches +15.000° after 1000 cycles (1.0 s), and elevation stays trusted throughout, with 0 jump or invalid-frame counts

#### Scenario: No fault from the manual source
- **GIVEN** the manual build has run for 10 minutes with 100 target changes across the full elevation travel
- **THEN** no `encoder-fault` naming `el` has been declared, and the elevation invalid-frame counter is 0

### Requirement: Setting the target
In a manual build, the board SHALL accept a new target only through a signed set request (XSET) with parameter 2, carrying the target in millidegrees as a signed 32-bit value. It SHALL pass the same checks, in the same order, as a tolerance request: authentication, boot ID, replay counter, the shared limit of 10 per second. An accepted target SHALL take effect from the next cycle; the reply SHALL report `applied`, the new target and a generation that increases by 1 per accepted target.

#### Scenario: Target accepted
- **GIVEN** a manual build with elevation travel 0°…90°
- **WHEN** a valid signed request sets the target to 30000 mdeg
- **THEN** the reply is `applied` with target 30000 and the next generation, and the board logs `TESTEL target=+30.000 gen=<n>`

#### Scenario: Rate limited
- **WHEN** 11 valid signed requests for parameter 2 arrive within 1 s
- **THEN** the 11th gets no reply and does not change the target, and the rate-limit counter increases by 1

### Requirement: Target rejection
A target outside the configured elevation travel SHALL be rejected with `out-of-bounds`. A build without the manual source SHALL reject parameter 2 with `bad-parameter`. In both cases the target and generation SHALL stay unchanged.

#### Scenario: Target out of travel
- **WHEN** a valid signed request sets the target to 95000 mdeg
- **THEN** the reply is `out-of-bounds`, and the target and generation are unchanged

#### Scenario: Replayed request
- **WHEN** a request with an already used counter sets the target to 10000 mdeg
- **THEN** the reply is `replay`, and the target is unchanged

#### Scenario: Bad signature
- **WHEN** a request for parameter 2 has a wrong HMAC
- **THEN** there is no reply, the target is unchanged, and the authentication-failure counter increases by 1

#### Scenario: Normal zone build
- **GIVEN** a `ZONE=1` build without `EL_SOURCE=manual`
- **WHEN** a valid signed request for parameter 2 arrives
- **THEN** the reply is `bad-parameter`, and elevation still comes from the elevation encoder

### Requirement: Safety checks stay active
In a manual build, every zone-build check SHALL stay active with its normal timing and output: the elevation-vs-pitch cross-check (discrepancy over tolerance for 20 ms latches a trip naming `el`), the inhibit readback, the azimuth window and encoder checks, the watchdog and the latched relay. The inhibit SHALL be low whenever the point is in an inhibit cell, outside the map, untrusted, or the board is tripped.

#### Scenario: Pitch not following
- **GIVEN** the manual build is running, with the external pitch fixed at 0 rad
- **WHEN** the target is set to +45.000°
- **THEN** the relay trips with a discrepancy naming `el` within 20 ms plus 1 cycle of the difference exceeding the tolerance, and the inhibit goes low in the same cycle

#### Scenario: Entering a zone by elevation
- **GIVEN** the shaft holds azimuth at a column where the zone spans 20°…40° elevation (including its margin), the board is running, and the target is +10.000°
- **WHEN** the target is set to +30.000°
- **THEN** the inhibit goes low in the cycle where the elevation first reaches the zone's first cell, and exactly one zone-enter event is logged

#### Scenario: Leaving by elevation with hysteresis
- **GIVEN** the inhibit is low for a zone
- **WHEN** the target is moved back out of the zone
- **THEN** the inhibit stays low until the elevation has left the exit ring, then goes high, and exactly one zone-clear event is logged

### Requirement: Test build is marked
A manual build SHALL mark itself in every output:
- the boot log SHALL print `TEST BUILD: elevation is manual (start <deg>, slew <deg>/s)` at warning level, before the safety cycle starts;
- status version 4 SHALL set zone flag bit `0x10`, and every other build SHALL leave it 0;
- each STATUS log line SHALL include `el_src=manual`.

#### Scenario: Markers present
- **WHEN** the manual build boots and runs for 2 s
- **THEN** the boot log has the `TEST BUILD` line, every STATUS line has `el_src=manual`, and a status v4 reply has flag `0x10` set

#### Scenario: Markers absent
- **WHEN** a plain `ZONE=1` build runs for 2 s
- **THEN** there is no `TEST BUILD` line, no `el_src=` field in any STATUS line, and flag `0x10` is clear

### Requirement: Console test elevation control
Only while the board's latest status has flag `0x10`, the zone map panel SHALL show a "TEST: manual elevation" badge and a test elevation control: a number field in degrees bounded to the elevation travel, with a Set button; clicking a map row SHALL set the target to that row's centre. Each set SHALL send one signed request and show its result within 1 s. The cursor SHALL show the board's reported position, not the typed target.

#### Scenario: Set from the field
- **GIVEN** a manual build is running and the panel shows the badge
- **WHEN** the operator types 30.0 and presses Set
- **THEN** one request is sent, "applied" is shown within 1 s, and the cursor moves toward +30.0° over about 0.5 s

#### Scenario: Board rejects the target
- **WHEN** the operator sets 95.0 on a board with travel 0°…90°
- **THEN** the field's bounds stop it before sending; if sent through the bridge directly, the panel shows "out-of-bounds" and the cursor does not move

### Requirement: Bridge refuses on a normal build
The bridge SHALL refuse a test elevation set with HTTP 409, sending nothing to the board, when the board's latest status lacks flag `0x10` or no status has been received.

#### Scenario: Control hidden on a normal build
- **GIVEN** the board's status has flag `0x10` clear
- **THEN** the panel shows no badge and no control, and `POST /api/test-el` returns 409 without sending a request

#### Scenario: No status yet
- **WHEN** `POST /api/test-el` is called before the bridge has any status from the board
- **THEN** it returns 409 and sends nothing

### Requirement: Simulated pitch follows elevation
The external encoder simulator SHALL be able to publish pitch derived from the board's reported elevation (`--pitch-follow`, used together with `--follow`), through the configured pitch sign and offset. It SHALL also offer a pitch offset fault injection (`offsetp X`).

#### Scenario: Cross-check satisfied
- **GIVEN** the simulator runs with `--follow <board> --pitch-follow`
- **WHEN** the target moves from +45.000° to +15.000°
- **THEN** no discrepancy trip naming `el` occurs

#### Scenario: Injected pitch error
- **GIVEN** the simulator runs with `--pitch-follow`, and the board is running
- **WHEN** `offsetp 0.2` is typed
- **THEN** the board trips with a discrepancy naming `el` within 20 ms plus 1 cycle plus the simulator's publish period, and the inhibit goes low

#### Scenario: Pitch follow without follow
- **WHEN** the simulator is started with `--pitch-follow` but no `--follow`
- **THEN** it exits with a usage error and publishes nothing
