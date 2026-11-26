# Spec Delta

## Purpose

Let an external frontend query the monitor's state over the network. Each response carries a SHA-256 hash that the frontend recomputes and compares, to confirm the data arrived unaltered. The interface is strictly read-only, and has no influence on the safety function.

## ADDED Requirements

### Requirement: Status request format
The system SHALL accept status requests as 12-byte UDP datagrams on port 5002 of the network interface assigned to the frontend, from any source address. Integers are big-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `XREQ` |
| 4 | 1 | version = 1 |
| 5 | 3 | reserved = 0 |
| 8 | 4 | request id u32 |

Malformed requests (wrong length, magic or version) SHALL be ignored without a reply, and counted.

#### Scenario: Valid request
- **WHEN** a frontend sends `XREQ`, version 1, request id 42 to port 5002
- **THEN** the system replies to the sender's address and port with a status response whose request id is 42

#### Scenario: Malformed request
- **WHEN** a 12-byte datagram with magic `XREQ` and version 9 arrives
- **THEN** no reply is sent, and the malformed-request counter increments

### Requirement: Status response header
The system SHALL reply with a 76-byte datagram, big-endian. Bytes 0–15:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `XRSP` |
| 4 | 1 | version = 1 |
| 5 | 1 | state (0 running, 1 tripped) |
| 6 | 1 | trip reason code |
| 7 | 1 | flags (bit 0 SSI trusted, bit 1 external valid) |
| 8 | 4 | request id |
| 12 | 4 | uptime ms |

#### Scenario: Request id echoed
- **WHEN** a valid request with request id 7 arrives
- **THEN** the response is 76 bytes long, starts with `XRSP` version 1, and has request id 7 at offset 8

### Requirement: Status response measurements
Bytes 16–43 of the response SHALL be:

| Offset | Size | Field |
|---|---|---|
| 16 | 4 | SSI position u32 |
| 20 | 4 | yaw i32, µrad |
| 24 | 4 | pitch i32, µrad |
| 28 | 4 | SSI invalid-frame count |
| 32 | 4 | external rejected count |
| 36 | 8 | build id (ASCII) |

Bytes 44–75 are the integrity hash. Yaw and pitch are the last accepted values, and flag bit 1 tells whether they are currently valid.

#### Scenario: Tripped on overtravel
- **WHEN** the system is latched on `over-limit` with SSI position 200001, and a valid request arrives
- **THEN** the response has state 1, reason code 3 and SSI position 200001

### Requirement: Trip reason codes
The trip reason byte SHALL use these fixed codes:

| Code | Reason |
|---|---|
| 0 | none |
| 1 | power-up |
| 2 | under-limit |
| 3 | over-limit |
| 4 | encoder-fault |
| 5 | ext-fault |
| 6 | discrepancy |
| 7 | overrun |
| 8 | output-mismatch |
| 9 | net-stale |

#### Scenario: Running system
- **WHEN** the system is running with no latched trip
- **THEN** the response has state 0 and reason code 0

#### Scenario: Channel discrepancy
- **WHEN** the system is latched on `discrepancy`
- **THEN** the response has state 1 and reason code 6

### Requirement: Response integrity hash
Bytes 44–75 of every response SHALL be the SHA-256 digest of bytes 0–43 of that same response. A frontend that recomputes SHA-256 over bytes 0–43 can then detect any alteration.

#### Scenario: Frontend validates an intact response
- **WHEN** the frontend computes SHA-256 over bytes 0–43 of a received response
- **THEN** the result equals bytes 44–75

#### Scenario: Corruption is detectable
- **WHEN** any single bit in bytes 0–43 of a response is flipped in transit
- **THEN** the frontend's recomputed SHA-256 no longer equals bytes 44–75

### Requirement: Consistent snapshot
All fields in bytes 5–43 of a response SHALL come from the same completed safety cycle. A response SHALL never mix values from two cycles.

#### Scenario: Request arrives during a cycle update
- **WHEN** a request is handled while the safety core is publishing a new cycle's results
- **THEN** the response contains either entirely the previous cycle's values or entirely the new cycle's values

### Requirement: Response time and rate limit
The system SHALL send each response within 10 ms of receiving a valid request. It SHALL answer at most 100 requests per second, ignoring and counting the excess.

#### Scenario: Normal polling
- **WHEN** a frontend sends 10 requests per second
- **THEN** every request gets a response within 10 ms

#### Scenario: Request flood
- **WHEN** 1000 valid requests arrive within one second
- **THEN** at most 100 are answered, the safety cycle keeps its 1 ms period, and no `overrun` trip occurs

### Requirement: Read-only interface
No datagram received on the status interface SHALL change:
- the monitor state
- a latched trip
- a limit
- a mapping constant
- the relay output

#### Scenario: Frontend cannot reset a trip
- **WHEN** the system is tripped and any datagram is sent to port 5002
- **THEN** the system remains tripped and the relay remains de-energised
