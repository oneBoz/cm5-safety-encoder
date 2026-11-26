# Spec Delta

## Purpose

Detect when the SSI encoder's angle within one revolution and the external encoder's yaw no longer describe the same axis angle. Such a disagreement exposes faults that neither channel's own checks can see, such as a slipped coupling, a small data error or a frozen sender.

## ADDED Requirements

### Requirement: Angle representation of both channels
The system SHALL convert the SSI single-turn value into an angle: θ_ssi = singleturn × 2π / 4096. It SHALL map the external yaw: θ_ext = `YAW_SIGN` × yaw + `YAW_OFFSET_RAD`. `YAW_SIGN` is +1 or −1 and `YAW_OFFSET_RAD` is fixed at build time. The build SHALL fail if `YAW_SIGN` is not ±1.

#### Scenario: Aligned channels
- **WHEN** `YAW_SIGN` = +1, `YAW_OFFSET_RAD` = 0, the SSI single-turn value is 1024, and yaw is 1.5708 rad
- **THEN** θ_ssi = π/2 and θ_ext = 1.5708, which differ by less than 0.0001 rad

#### Scenario: Reversed direction with offset
- **WHEN** `YAW_SIGN` = −1, `YAW_OFFSET_RAD` = 0.5, and yaw is 0.25 rad
- **THEN** θ_ext = 0.25 rad

### Requirement: Channel discrepancy detection
When both channels are valid, the system SHALL compute the shortest angular distance between θ_ssi and θ_ext, modulo 2π. If that distance exceeds `CROSS_TOL_RAD` in every safety cycle for more than 20 ms continuously, it SHALL declare a `discrepancy`. One cycle within tolerance resets the 20 ms timer.

#### Scenario: Channels agree
- **WHEN** `CROSS_TOL_RAD` is 0.10, and the channels differ by 0.06 rad for 1 s
- **THEN** no discrepancy is declared

#### Scenario: Coupling slips
- **WHEN** `CROSS_TOL_RAD` is 0.10, and the channels differ by 0.5 rad from time t onward
- **THEN** a discrepancy is declared at t + 21 ms at the latest, and not before t + 20 ms

#### Scenario: Brief disagreement tolerated
- **WHEN** the channels differ by 0.15 rad for 10 ms and then return within 0.10 rad
- **THEN** no discrepancy is declared

#### Scenario: Distance across ±π
- **WHEN** θ_ssi is 3.13 rad and θ_ext is −3.13 rad
- **THEN** the distance is about 0.023 rad, and is within tolerance

### Requirement: Cross-check needs both channels
The system SHALL NOT evaluate the cross-check, or run the discrepancy timer, while either channel is invalid. The invalid channel's own fault already trips the system. The timer SHALL restart from zero when both channels are valid again.

#### Scenario: External channel times out mid-disagreement
- **WHEN** the external channel becomes invalid, while the channels had differed by 0.5 rad for 15 ms
- **THEN** no `discrepancy` is declared for that episode, and the trip reason is the external channel fault

### Requirement: Cross-check scope is one revolution
The cross-check SHALL compare angles within one revolution only. The SSI multiturn count SHALL NOT be cross-checked, because yaw carries no turn count. The SSI channel's own checks and the travel window remain the only protection on the turn count.

#### Scenario: Whole-turn offset not detected
- **WHEN** the SSI position is exactly 4096 counts (one turn) away from where yaw would place it
- **THEN** no discrepancy is declared, and this limitation is documented in the bring-up notes
