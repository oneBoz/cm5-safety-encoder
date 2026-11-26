# Spec Delta

## Purpose

Acquire the absolute position of the AHM58N-0BAAAR0BN-1212 SSI encoder once per monitoring cycle. Decide, for every frame, whether the position can be trusted; otherwise declare an encoder fault.

## ADDED Requirements

### Requirement: SSI frame acquisition
The system SHALL read one SSI frame per 1 ms monitoring cycle. A frame is exactly 25 clock pulses at 200 kHz ±10%, with the clock idle high. It carries 24 position bits, MSB first, followed by one status bit S. The position is the unsigned 24-bit binary value: multiturn count × 4096 + singleturn count.

#### Scenario: Known position decoded
- **WHEN** the encoder transmits position bits `0x012ABC` followed by S = 0
- **THEN** the system reports position 76476 (multiturn 18, singleturn 2748) for that cycle

#### Scenario: Exactly 25 clocks per frame
- **WHEN** a frame is acquired and the clock line is observed on an oscilloscope
- **THEN** exactly 25 falling edges are generated, and the clock is high for at least 40 µs before the next frame starts

#### Scenario: Truncated frame rejected
- **WHEN** fewer than 25 bits are captured for a frame (for example, the acquisition is interrupted)
- **THEN** the frame is classified invalid and its position is not used

### Requirement: Line-idle check
Before the first clock pulse of each frame, the system SHALL sample the data line. The frame SHALL be classified invalid if the data line is low, because a low line means a stuck-low data line, a shorted pair, or an encoder still inside its monoflop time.

#### Scenario: Data line stuck low
- **WHEN** the data line reads low immediately before a frame starts
- **THEN** that frame is classified invalid with reason `idle-low`

### Requirement: Monoflop check
Between 2 µs and 8 µs after the last clock pulse of each frame, the system SHALL sample the data line. The frame SHALL be classified invalid if the data line is high, because the encoder must hold data low during its 10–30 µs monoflop time. A high line indicates an open or stuck-high data line, or no encoder.

#### Scenario: Encoder disconnected
- **WHEN** the encoder cable is unplugged, and the transceiver's fail-safe receiver therefore reads the data line as permanently high
- **THEN** every frame is classified invalid with reason `no-monoflop`

#### Scenario: Healthy encoder
- **WHEN** a connected, powered encoder completes a frame
- **THEN** the data line reads low in the monoflop sampling window, and the frame passes this check

### Requirement: Status bit check
The system SHALL classify a frame invalid if its status bit S is 1. This treats S = 1 as an encoder-reported error, which is the fail-safe interpretation until the meaning of S is confirmed on hardware.

#### Scenario: Encoder reports error
- **WHEN** a frame arrives with S = 1
- **THEN** that frame is classified invalid with reason `status-bit`

### Requirement: Position plausibility
The system SHALL classify a frame invalid if its position differs from the last trusted position by more than 300 counts, using modulo-2^24 difference. 300 counts per 1 ms is above the encoder's 3000 rpm mechanical limit (about 205 counts/ms).

#### Scenario: Corrupted frame with a large jump
- **WHEN** the last trusted position is 100000 and the next frame decodes as 165536 with S = 0
- **THEN** that frame is classified invalid with reason `jump`, and the trusted position stays 100000

#### Scenario: Normal motion accepted
- **WHEN** the last trusted position is 100000 and the next frame decodes as 100150
- **THEN** the frame is valid and the trusted position becomes 100150

#### Scenario: Movement across the 24-bit wrap
- **WHEN** the last trusted position is 16777200 and the next frame decodes as 20
- **THEN** the difference is 36 counts and the frame is valid

### Requirement: Trusted position establishment
After power-up, or after an encoder fault, the system SHALL NOT report a trusted position until 2 consecutive frames are valid and differ by at most 300 counts. Until then the position SHALL be reported as untrusted.

#### Scenario: Start-up
- **WHEN** the system starts and the first valid frame arrives
- **THEN** the position stays untrusted, and becomes trusted only once a second consecutive valid frame agrees within 300 counts

### Requirement: Encoder fault declaration
The system SHALL declare an encoder fault when 3 consecutive frames are invalid. That is within 3 ms of the first invalid frame at the 1 ms cycle. On an isolated invalid frame, the trusted position SHALL keep its last value. On a declared fault, it SHALL become untrusted.

#### Scenario: Single glitch tolerated
- **WHEN** one frame is invalid and the following frame is valid and plausible
- **THEN** no encoder fault is declared, and the glitch is counted in the diagnostics counters

#### Scenario: Cable cut
- **WHEN** the data line opens and all following frames fail the monoflop check
- **THEN** an encoder fault is declared on the third consecutive invalid frame, no later than 3 ms after the first, and the position becomes untrusted
