# Spec Delta

## Purpose

Shows the operator, in the operator console, the keep-out zones, where the mount points, and whether the board is inhibiting. The board stays the only authority: the panel draws what it reports and flags any map that differs from the board's.

## ADDED Requirements

### Requirement: Zone map panel
The operator console SHALL show a zone map panel:
- the map's cell grid, over the configured azimuth and elevation travel, with axis labels in degrees;
- the inhibit cells;
- the zone polygons as drawn in the repository's zone file;
- a cursor at the board's reported azimuth and elevation.

#### Scenario: Board pointing in an allowed cell
- **GIVEN** the board reports az=+40.0°, el=+20.0° and an allowed cell
- **WHEN** the panel updates
- **THEN** the cursor is on the cell containing (+40.0°, +20.0°), and that cell is not shaded as inhibit

#### Scenario: Zone file missing
- **WHEN** the console starts and the zone file cannot be read
- **THEN** the panel shows "zone file not found" and the cursor and inhibit state only, with no grid

### Requirement: Inhibit state is the board's
The panel's inhibit indicator SHALL show the inhibit state and cause from the board's latest status. It SHALL NOT compute the inhibit itself from the cursor and the map.

#### Scenario: Board inhibits for a position fault
- **GIVEN** the cursor is in an allowed cell
- **WHEN** the board reports `inhibit=1 cause=position`
- **THEN** the indicator shows INHIBIT with the cause "position", even though the drawn cell is allowed

### Requirement: Map hash comparison
The console SHALL compute the zone file's map hash the same way the firmware does, and compare it with the hash in every status response. On a mismatch, the panel SHALL show a red warning naming both hashes and mark the drawn zones as "not the board's map".

#### Scenario: Board runs an older map
- **GIVEN** the zone file was edited after the board was flashed
- **WHEN** a status response arrives with a different hash
- **THEN** the warning shows both 16-digit hashes, and the zones are drawn dimmed

#### Scenario: Hashes match
- **WHEN** the hashes are equal
- **THEN** no warning is shown

### Requirement: Cursor update rate and staleness
The cursor and indicator SHALL update from each status response: every 100 ms in network mode, and about 1 s in serial-only mode. When no fresh status has arrived for more than 2.5 s, the panel SHALL grey out the cursor and indicator and label them "stale".

#### Scenario: Network mode
- **WHEN** the board answers status requests every 100 ms
- **THEN** the cursor moves at most 100 ms behind the board's reports

#### Scenario: Board goes silent
- **WHEN** no status arrives for 3 s
- **THEN** the cursor and indicator are grey and labelled "stale", not left showing the last state as current

### Requirement: Panel is read-only
The panel SHALL NOT offer any way to edit zones, change the map, or command the inhibit output.

#### Scenario: Request to change zones
- **WHEN** a request to change the zones is sent to any console endpoint
- **THEN** no such endpoint exists, and the request is answered 404
