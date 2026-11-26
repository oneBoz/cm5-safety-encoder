# Spec Delta

## Purpose

Drive the relay output so that the safe state (relay de-energised) is the default, reached both actively on any trip and passively on power loss, crash, hang or reboot. Also supervise the monitor's own timing.

## ADDED Requirements

### Requirement: De-energise-to-trip output
The system SHALL drive the relay output GPIO high (relay energised) only while the monitor is running with no latched trip. In every other state, it SHALL drive the GPIO low. The output SHALL be updated once per monitoring cycle.

#### Scenario: Running
- **WHEN** the monitor is in the running state
- **THEN** the relay GPIO is high

#### Scenario: Tripped
- **WHEN** the monitor trips for any reason
- **THEN** the relay GPIO is low by the end of that monitoring cycle

### Requirement: Passive safe state
The relay output SHALL be de-energised whenever the firmware is not actively driving it high. This covers power-up, firmware loading and U-Boot, a crash, a halt and a reboot. The hardware SHALL hold the relay driver input low with an external pull-down. The firmware SHALL NOT configure the pin as an output-high at any time before the first acknowledgement.

#### Scenario: Board booting
- **WHEN** the CM5 is powered on, and U-Boot is downloading `k.img` over TFTP
- **THEN** the relay is de-energised

#### Scenario: Firmware halts
- **WHEN** the firmware halts after an unrecoverable error
- **THEN** the relay is de-energised

### Requirement: Output readback
In each cycle after driving the output, the system SHALL read the relay GPIO level back. It SHALL report a supervision fault with reason `output-mismatch` if the read level differs from the commanded level.

#### Scenario: Output pin shorted high
- **WHEN** the output is commanded low but reads high
- **THEN** a supervision fault `output-mismatch` is reported in that cycle

### Requirement: Monitoring cycle supervision
The system SHALL run the monitoring cycle every 1 ms. It SHALL report a supervision fault with reason `overrun` if more than 2 ms pass between the starts of two consecutive cycles.

#### Scenario: Cycle delayed
- **WHEN** a cycle starts 2.5 ms after the previous one
- **THEN** a supervision fault `overrun` is reported in that cycle

#### Scenario: Normal timing
- **WHEN** cycles start every 1 ms ±0.2 ms for 60 s
- **THEN** no `overrun` fault is reported

### Requirement: Safety cycle isolation
The safety cycle SHALL run on a CPU core that handles no interrupts, network traffic, console input or log output. Network load, console activity or a stalled network stack SHALL NOT delay the safety cycle beyond its 1 ms period.

#### Scenario: Network flood
- **WHEN** 10 000 UDP datagrams per second of any content are sent to each of the CM5's network interfaces
- **THEN** the safety cycle keeps a 1 ms period, and no `overrun` trip occurs

### Requirement: Communication core liveness
The safety cycle SHALL monitor a heartbeat from the core that handles networking and the console. It SHALL report a supervision fault `net-stale` if that heartbeat has not advanced for more than 100 ms.

#### Scenario: Network core hangs
- **WHEN** the networking core stops executing
- **THEN** a supervision fault `net-stale` is reported within 101 ms

### Requirement: Network cannot energise the output
The relay output SHALL depend only on the safety cycle's own state. Network input SHALL only be able to make the external channel valid or invalid. It SHALL never be able to clear a trip or command the relay directly.

#### Scenario: Forged external report
- **WHEN** the system is tripped, and perfectly valid external encoder messages are published
- **THEN** the system stays tripped until a serial-console `ack` is accepted

### Requirement: Hardware watchdog
The system SHALL enable the SoC hardware watchdog with a 1 s timeout. It SHALL retrigger the watchdog only from the monitoring cycle. If the monitoring cycle stops running, the board SHALL restart within 1 s. It SHALL come back in the power-up tripped state with the output de-energised.

#### Scenario: Monitoring loop hangs
- **WHEN** the monitoring cycle stops executing (for example, an infinite loop is injected in a test build)
- **THEN** the board restarts within 1 s, and the relay stays de-energised through and after the restart

### Requirement: Fatal error handling
On an unrecoverable software error (a CPU exception, a failed assertion or a panic), the system SHALL drive the relay GPIO low before halting. It SHALL log the error on the debug serial console.

#### Scenario: CPU exception
- **WHEN** the firmware takes a data abort while running
- **THEN** the relay GPIO is driven low, the exception is logged, and the system halts (the watchdog then restarts it)
