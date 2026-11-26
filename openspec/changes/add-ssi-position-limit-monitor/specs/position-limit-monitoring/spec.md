# Spec Delta

## Purpose

Decide, each monitoring cycle, whether the monitored axis may run. The axis may run only when the trusted encoder position lies inside the configured travel window and no fault is present. Every trip is latched until an operator deliberately acknowledges it.

## ADDED Requirements

### Requirement: Configured travel window
The system SHALL use a travel window [`LIMIT_MIN`, `LIMIT_MAX`], inclusive, in encoder counts, fixed at build time. The build SHALL fail if `LIMIT_MIN` ≥ `LIMIT_MAX` or if either value is outside 0..16777215.

#### Scenario: Invalid window rejected at build time
- **WHEN** the firmware is built with `LIMIT_MIN` = 50000 and `LIMIT_MAX` = 40000
- **THEN** the build fails with an error naming the limit constants

#### Scenario: Boundary values are inside
- **WHEN** the trusted position equals `LIMIT_MIN` or `LIMIT_MAX` exactly
- **THEN** the position is treated as inside the window

### Requirement: Trip on position outside window
The system SHALL trip when the trusted position is below `LIMIT_MIN` or above `LIMIT_MAX`. The trip SHALL be taken in the same monitoring cycle as the frame that showed the violation, so the output is safe within 2 ms of that frame.

#### Scenario: Overtravel past the upper limit
- **WHEN** the window is [10000, 200000] and the trusted position becomes 200001
- **THEN** the system trips with reason `over-limit` in that cycle, and the output is de-energised within 2 ms

#### Scenario: Overtravel past the lower limit
- **WHEN** the window is [10000, 200000] and the trusted position becomes 9999
- **THEN** the system trips with reason `under-limit`

### Requirement: Trip on untrusted position
The system SHALL trip whenever the position is untrusted, with reason `encoder-fault`. Untrusted means a declared encoder fault, or no trusted position established yet.

#### Scenario: Encoder fault while running
- **WHEN** the system is running and an encoder fault is declared
- **THEN** the system trips with reason `encoder-fault` in the same cycle

### Requirement: Trip on external channel fault
The system SHALL trip with reason `ext-fault` whenever the external encoder channel is invalid. This covers `ext-timeout`, `ext-disconnected`, and no message accepted since the last (re)connection. The detailed sub-reason SHALL be logged.

#### Scenario: External sender stops while running
- **WHEN** the system is running and the external channel becomes invalid with `ext-timeout`
- **THEN** the system trips with reason `ext-fault` in that cycle, and the log shows `ext-timeout`

### Requirement: Trip on channel discrepancy
The system SHALL trip with reason `discrepancy` when the cross-check declares that the two channels disagree.

#### Scenario: Coupling slips while running
- **WHEN** the system is running and a discrepancy is declared
- **THEN** the system trips with reason `discrepancy` in that cycle

### Requirement: Trip on supervision fault
The system SHALL trip when the safe-output capability reports a supervision fault, using that fault's reason: `overrun`, `output-mismatch` or `net-stale`.

#### Scenario: Cycle overrun
- **WHEN** a monitoring cycle overrun is reported
- **THEN** the system trips with reason `overrun`

### Requirement: Latched trip
A trip SHALL remain latched until it is acknowledged, even if the condition that caused it clears. The first trip reason SHALL be kept until acknowledgement; later reasons are only logged.

#### Scenario: Position returns into window
- **WHEN** the system tripped on `over-limit` and the axis is moved back inside the window
- **THEN** the system stays tripped, the output stays de-energised, and the reported trip reason is still `over-limit`

### Requirement: Power-up starts tripped
The system SHALL start in the tripped state with reason `power-up`. This applies after every power-up, restart or watchdog reset, so the axis never runs without a deliberate acknowledgement.

#### Scenario: Board boots with the axis inside the window
- **WHEN** the firmware starts and the encoder position is valid and inside the window
- **THEN** the output stays de-energised, and the system reports `tripped: power-up` until acknowledged

### Requirement: Acknowledge to reset
The system SHALL clear a latched trip, and allow the output to energise, only when the operator enters `ack` on the serial console AND, in that cycle, all of the following hold:
- the SSI position is trusted and inside the window
- the external channel is valid
- the channels are within `CROSS_TOL_RAD`
- no supervision fault is present

Otherwise the acknowledgement SHALL be rejected, and the blocking condition logged. Acknowledgement SHALL only be possible from the serial console.

#### Scenario: Successful acknowledgement
- **WHEN** the system is tripped, the position is trusted and inside the window, and the operator enters `ack`
- **THEN** the latch clears, the system reports `running`, and the output is energised in the next cycle

#### Scenario: Acknowledgement rejected outside the window
- **WHEN** the system is tripped, the trusted position is above `LIMIT_MAX`, and the operator enters `ack`
- **THEN** the system stays tripped, the output stays de-energised, and the log states `ack rejected: over-limit`

#### Scenario: Acknowledgement rejected with an encoder fault
- **WHEN** the encoder is disconnected and the operator enters `ack`
- **THEN** the system stays tripped, and the log states `ack rejected: encoder-fault`

#### Scenario: Acknowledgement rejected without the external channel
- **WHEN** the SSI position is valid and inside the window, no external message has been accepted, and the operator enters `ack`
- **THEN** the system stays tripped, and the log states `ack rejected: ext-fault`

#### Scenario: Acknowledgement rejected while the channels disagree
- **WHEN** both channels are valid but differ by more than `CROSS_TOL_RAD`, and the operator enters `ack`
- **THEN** the system stays tripped, and the log states `ack rejected: discrepancy`

### Requirement: Status reporting
The system SHALL log every trip and every acknowledgement on the debug serial console, with a timestamp, the reason and the position. While running or tripped, it SHALL log a status line at least once per second with:
- state
- SSI position (or `untrusted`)
- external yaw and pitch (or the external channel's invalid reason)
- the invalid-frame counter
- the external rejected-message counter

#### Scenario: Trip is logged
- **WHEN** the system trips on `under-limit` at position 9999
- **THEN** the console shows a timestamped line containing `TRIP`, `under-limit` and `9999`

#### Scenario: Periodic status
- **WHEN** the system has been running for 5 s
- **THEN** at least 5 status lines have been printed, each showing state and position
