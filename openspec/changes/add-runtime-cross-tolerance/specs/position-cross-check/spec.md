# Spec Delta

## MODIFIED Requirements

### Requirement: Channel discrepancy detection
When both channels are valid, the system SHALL compute the shortest angular distance between θ_ssi and θ_ext, modulo 2π. If that distance exceeds the active tolerance in every safety cycle for more than 20 ms continuously, it SHALL declare a `discrepancy`. One cycle within tolerance resets the 20 ms timer. A change of the active tolerance SHALL NOT reset the timer.

#### Scenario: Channels agree
- **WHEN** the active tolerance is 0.10 rad, and the channels differ by 0.06 rad for 1 s
- **THEN** no discrepancy is declared

#### Scenario: Coupling slips
- **WHEN** the active tolerance is 0.10 rad, and the channels differ by 0.5 rad from time t onward
- **THEN** a discrepancy is declared at t + 21 ms at the latest, and not before t + 20 ms

#### Scenario: Brief disagreement tolerated
- **WHEN** the active tolerance is 0.10 rad, and the channels differ by 0.15 rad for 10 ms and then return within 0.10 rad
- **THEN** no discrepancy is declared

#### Scenario: Distance across ±π
- **WHEN** θ_ssi is 3.13 rad and θ_ext is −3.13 rad
- **THEN** the distance is about 0.023 rad, and is within tolerance

#### Scenario: Tightened below the present distance
- **WHEN** the system is running, the channels have differed by 0.08 rad for 1 s, and a tightening to 0.05 rad is received at time t
- **THEN** a `discrepancy` trip is declared at t + 23 ms at the latest, and the relay is de-energised in that cycle

## ADDED Requirements

### Requirement: Active cross-check tolerance
The system SHALL hold one active cross-check tolerance. Every comparison against the cross-check tolerance SHALL use it: the discrepancy detection, and the "channels within tolerance" condition for an acknowledgement. After every power-up, restart and watchdog reset it SHALL equal the build-time default `CROSS_TOL_RAD`, and the tolerance generation SHALL be 0. It SHALL NOT be stored across restarts.

#### Scenario: Default after power-up
- **WHEN** the board starts with `CROSS_TOL_RAD` = 0.10
- **THEN** a version 2 status response reports active tolerance 100000 µrad and generation 0

#### Scenario: Changed value lost on restart
- **WHEN** the active tolerance was changed to 0.05 rad and the board is then reset by the watchdog
- **THEN** after the restart, the active tolerance is 0.10 rad and the generation is 0

#### Scenario: Acknowledgement uses the active value
- **WHEN** the system is tripped, the active tolerance has been raised to 0.20 rad, both channels are valid and differ by 0.15 rad, the position is trusted and inside the window, and the operator enters `ack`
- **THEN** the acknowledgement is accepted

### Requirement: Tolerance bounds
The system SHALL bound the active tolerance by `CROSS_TOL_MIN_RAD` (placeholder 0.01) and `CROSS_TOL_MAX_RAD` (placeholder 0.50), both fixed at build time. The build SHALL fail unless 0 < `CROSS_TOL_MIN_RAD` ≤ `CROSS_TOL_RAD` ≤ `CROSS_TOL_MAX_RAD` < π. A requested value outside the bounds SHALL be rejected as `out-of-bounds`, never clamped, and leave the active tolerance unchanged.

#### Scenario: Request above the maximum
- **WHEN** the system is tripped, and an authenticated request asks for 600000 µrad
- **THEN** the result is `out-of-bounds`, and the active tolerance is unchanged

#### Scenario: Request below the minimum
- **WHEN** an authenticated request asks for 5000 µrad
- **THEN** the result is `out-of-bounds`, and the active tolerance is unchanged

#### Scenario: Default outside the bounds
- **WHEN** the firmware is built with `CROSS_TOL_RAD` = 0.6 and `CROSS_TOL_MAX_RAD` = 0.5
- **THEN** the build fails with a message naming `CROSS_TOL_RAD`

### Requirement: Tolerance change apply rule
The system SHALL decide and apply an in-bounds request in one safety cycle, starting no later than 2 ms after receipt:
- A value ≤ the active tolerance SHALL be applied in any state.
- A larger value SHALL be applied only if the system is tripped in that cycle. Otherwise it SHALL be rejected as `running`, leaving the active tolerance unchanged.

Applying a value SHALL never clear a trip or energise the relay. The generation SHALL increase by 1 when the value changes.

#### Scenario: Tighten while running
- **WHEN** the system is running with active tolerance 0.10 rad, and an authenticated request asks for 0.05 rad
- **THEN** the active tolerance is 0.05 rad within 2 ms, the generation increases by 1, and the system keeps running unless the channels differ by more than 0.05 rad for over 20 ms

#### Scenario: Loosen while running
- **WHEN** the system is running with active tolerance 0.10 rad, and an authenticated request asks for 0.20 rad
- **THEN** the result is `running`, the active tolerance stays 0.10 rad, and the relay stays energised

#### Scenario: Loosen while tripped
- **WHEN** the system is tripped on `discrepancy` with active tolerance 0.10 rad, and an authenticated request asks for 0.20 rad
- **THEN** the active tolerance is 0.20 rad, and the system stays tripped with reason `discrepancy` until `ack` is entered

#### Scenario: Same value
- **WHEN** an authenticated request asks for exactly the active tolerance
- **THEN** the result is `applied`, and the generation is unchanged

### Requirement: Tolerance changes are logged
The system SHALL log on the debug serial console every applied change, with:
- timestamp
- old and new value in rad
- new generation
- source IP address

It SHALL also log every authenticated request that is not applied, with its result. The first 10 unauthenticated or malformed `XSET` datagrams after start SHALL be logged, then every 100th.

#### Scenario: Applied change logged
- **WHEN** a request from 192.168.2.44 changes the tolerance from 0.10 to 0.05 rad
- **THEN** the console shows a line with a timestamp, `0.100000`, `0.050000`, the new generation and `192.168.2.44`

#### Scenario: Refused loosening logged
- **WHEN** a loosening is rejected as `running`
- **THEN** the console shows a line stating the requested value and `running`
