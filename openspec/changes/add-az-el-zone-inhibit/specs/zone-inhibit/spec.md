# Spec Delta

## Purpose

Signals, live and fail-safe, when an azimuth/elevation mount points into a built-in keep-out zone. It reads two SSI encoders (multiturn azimuth, singleturn elevation) and drives a dedicated inhibit output next to the latched safety relay.

## ADDED Requirements

### Requirement: Elevation encoder acquisition
The monitor SHALL read the elevation SSI encoder once per 1 ms cycle, applying the same frame checks as the azimuth encoder: line idle, monoflop, status bit and position plausibility. The elevation position SHALL be trusted after 2 consecutive valid frames. An elevation encoder fault SHALL be declared after 3 consecutive invalid frames, and SHALL trip the relay (latched) with reason `encoder-fault` and the axis `el`.

#### Scenario: Elevation becomes trusted
- **GIVEN** the elevation encoder has been untrusted
- **WHEN** 2 consecutive valid elevation frames arrive, 1 ms apart
- **THEN** the elevation position is trusted from the second frame on

#### Scenario: Elevation encoder fault
- **GIVEN** the board is running with both encoders trusted
- **WHEN** 3 consecutive elevation frames fail a check (for example the data line is cut, so the monoflop check fails)
- **THEN** within 3 ms of the first bad frame the relay is de-energised with a latched `encoder-fault` trip naming `el`, and the inhibit output is low

### Requirement: Axis angles from raw counts
The monitor SHALL convert each trusted raw position to signed degrees using that axis's build-time zero count and encoder-turns-per-axis-turn ratio, with 4096 counts per encoder turn. Azimuth SHALL be absolute across turns within its configured travel, not taken modulo 360°. The build SHALL fail if an axis's travel would contain its encoder's wrap point: 2^24 counts for azimuth, 4096 counts for elevation.

#### Scenario: Azimuth beyond one turn
- **GIVEN** azimuth zero = 16 300 000 counts and ratio 1
- **WHEN** the azimuth raw position is 16 300 000 + 5120 counts
- **THEN** azimuth is +450.0°, not +90.0°

#### Scenario: Travel crosses the wrap point
- **GIVEN** azimuth zero = 16 776 000 counts, ratio 1 and travel −270° … +270° (±3072 counts)
- **WHEN** the firmware is built
- **THEN** the build fails, because +3072 counts from the zero passes 16 777 215

### Requirement: Built-in zone map
The keep-out zones SHALL be polygons in degrees, in one repository file. A generated map SHALL cover the configured azimuth and elevation travel at a configured cell size (default 1° × 1°). A cell SHALL be inhibit (1) if any part of it lies within a polygon grown by the configured margin; otherwise it is 0. The firmware SHALL be built from the generated map only.

#### Scenario: Partly covered cell
- **GIVEN** a polygon edge covers 10 % of a cell, and the cell's centre lies outside the polygon
- **WHEN** the map is generated
- **THEN** that cell is 1 (inhibit)

#### Scenario: Map out of date
- **GIVEN** the zone file was edited and the map was not regenerated
- **WHEN** the host tests run
- **THEN** the map check fails and names the zone file

### Requirement: Map identity
The firmware SHALL report its map's SHA-256 (the first 16 hex digits), its size in cells and its cell size. It SHALL print them once in the boot log and include the hash in every status response and STATUS line.

#### Scenario: Boot log
- **WHEN** the firmware starts
- **THEN** the log has one line like `ZONE map 540x90 @1.0deg sha=3f9c0a12b7d4e855` before the first STATUS line

#### Scenario: Map edited without reflashing
- **GIVEN** the zone file and its generated map were changed but not flashed
- **WHEN** an operator compares the file's hash with the board's
- **THEN** the hashes differ, so the board's map is not the file's

### Requirement: Live inhibit output
The inhibit output (GPIO, high = pointing allowed) SHALL be driven high only while all four hold:
- the board is running (not tripped);
- both positions are trusted;
- the current cell is inside the map;
- the current cell is not inhibited.

In every other case it SHALL be low (inhibit). It SHALL be set every 1 ms cycle, in the same cycle as the frames it depends on.

#### Scenario: Pointer enters a zone
- **GIVEN** the board is running and the inhibit output is high
- **WHEN** a cycle's az/el falls in an inhibit cell
- **THEN** the inhibit output is low by the end of that cycle (at most 1 ms after the frame)

#### Scenario: Position unknown
- **GIVEN** the inhibit output is high
- **WHEN** the elevation position becomes untrusted (a single invalid frame)
- **THEN** the inhibit output is low by the end of that cycle

#### Scenario: Outside the map
- **WHEN** azimuth is beyond the map's travel, even if inside the relay's window
- **THEN** the inhibit output is low

#### Scenario: Board tripped
- **GIVEN** the relay is tripped (for example `power-up`) and the pointer is in an allowed cell
- **THEN** the inhibit output is low

### Requirement: Inhibit is not latched
The inhibit SHALL clear without operator action once its conditions allow, subject to the hysteresis rule. It SHALL never require `ack`, never clear a relay trip and never energise the relay.

#### Scenario: Pointer leaves a zone
- **GIVEN** the inhibit output is low only because of the zone
- **WHEN** the pointer moves to a cell outside the zone's hysteresis ring
- **THEN** the inhibit output goes high in that cycle, with no `ack`

#### Scenario: Inhibit does not clear a trip
- **GIVEN** the relay is tripped with `over-limit` and the pointer is in an allowed cell
- **WHEN** the inhibit conditions are otherwise met
- **THEN** the relay stays de-energised and the inhibit output stays low until an accepted `ack`

### Requirement: Inhibit hysteresis
Once the zone has set the inhibit, the inhibit SHALL stay set until the current cell is outside the inhibit cells grown by one cell in each of the 8 directions (the exit ring). This keeps the output from switching more than once while the pointer rests on a zone edge.

#### Scenario: Pointer jitters on an edge
- **GIVEN** the pointer alternates every cycle between an inhibit cell and its neighbour in the exit ring
- **WHEN** 1000 cycles pass
- **THEN** the inhibit output stays low the whole time (one switch, not 1000)

#### Scenario: Leaving through the ring
- **WHEN** the pointer moves from the exit ring to a cell two cells away from the zone
- **THEN** the inhibit output goes high

### Requirement: Inhibit output passive safe state
The inhibit output SHALL read as inhibit (low) whenever the firmware does not actively drive it high. That includes power-up, boot, a firmware hang that the 1 s watchdog resets, loss of supply, and a cut output wire, which the pull-down and the output driver force low.

#### Scenario: Booting
- **WHEN** the CM5 is powered on and before the first monitoring cycle
- **THEN** the inhibit output is low

#### Scenario: Firmware hang
- **WHEN** core 1 stops cycling
- **THEN** the watchdog resets the board within 1 s, during which the output holds its last value at most, and from the reset on it is low

### Requirement: Inhibit output readback
The monitor SHALL read back the inhibit pin every cycle. A mismatch with the commanded level SHALL trip the relay (latched) with reason `output-mismatch`, in the same cycle, and command the inhibit low.

#### Scenario: Output stuck high
- **GIVEN** the monitor commands the inhibit low
- **WHEN** the pin reads back high
- **THEN** within that 1 ms cycle the relay trips with `output-mismatch` naming the inhibit output

### Requirement: Elevation cross-check
The monitor SHALL compare elevation with the external channel's pitch, as azimuth is compared with yaw. If both are valid and differ by more than the active cross-check tolerance continuously for more than 20 ms, the relay SHALL trip (latched) with reason `discrepancy` and the axis `el`.

#### Scenario: Pitch disagrees
- **GIVEN** both channels are valid and the tolerance is 0.1 rad
- **WHEN** elevation and pitch differ by 0.15 rad for 25 ms
- **THEN** the relay trips with `discrepancy` naming `el`, 20 ms (+1 cycle) after the difference began

#### Scenario: Brief disagreement
- **WHEN** they differ by 0.15 rad for 10 ms, then agree
- **THEN** no trip

### Requirement: Azimuth hard window
The relay's travel window SHALL be set in azimuth degrees (`AZ_LIMIT_MIN` … `AZ_LIMIT_MAX`) and SHALL contain the map's azimuth travel. Leaving the window SHALL trip the relay as `under-limit` or `over-limit`. The build SHALL fail if the window does not contain the map's travel.

#### Scenario: Past the window
- **GIVEN** a window of −300° … +300°
- **WHEN** azimuth reaches +300.1°
- **THEN** the relay trips with `over-limit` and the inhibit output is low

#### Scenario: Window inside the map
- **GIVEN** a window of −200° … +200° and a map travel of −270° … +270°
- **WHEN** the firmware is built
- **THEN** the build fails

### Requirement: Zone events
The monitor SHALL log one event each time the zone sets or clears the inhibit. The event SHALL give the uptime, the azimuth and elevation in degrees to 0.1°, and the cell. A pointer that stays put SHALL produce no further events.

#### Scenario: Enter and leave
- **WHEN** the pointer enters a zone and later leaves it
- **THEN** the log has exactly two lines, like `ZONE inhibit az=+123.4 el=+35.0 cell=393,35` and `ZONE clear az=+131.0 el=+35.0 cell=401,35`

#### Scenario: Inhibit for another reason
- **WHEN** the inhibit goes low because elevation became untrusted, not because of the zone
- **THEN** no `ZONE inhibit` line is logged (the encoder events report it)

### Requirement: Zone status fields
Every status response and STATUS line SHALL add the following, all from the same cycle:
- azimuth and elevation in millidegrees;
- the cell (column, row), or none when outside the map;
- the inhibit output state;
- whether the zone is the cause;
- the map hash.

#### Scenario: Status while inhibited
- **WHEN** the status is read while the pointer is in a zone
- **THEN** it shows `inhibit=1 cause=zone`, the cell, both angles and the map hash, all from one cycle

#### Scenario: Status with elevation untrusted
- **WHEN** elevation is untrusted
- **THEN** the status shows the elevation as untrusted, the cell as none, and `inhibit=1 cause=position`
