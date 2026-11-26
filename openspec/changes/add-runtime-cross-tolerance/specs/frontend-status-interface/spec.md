# Spec Delta

## MODIFIED Requirements

### Requirement: Status request format
The system SHALL accept status requests as 12-byte UDP datagrams on port 5002 of the network interface assigned to the frontend, from any source address. Integers are big-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `XREQ` |
| 4 | 1 | version = 1 or 2 |
| 5 | 3 | reserved = 0 |
| 8 | 4 | request id u32 |

A version 1 request SHALL get the 76-byte version 1 response. A version 2 request SHALL get the 96-byte version 2 response. Malformed requests (wrong length, magic or version) SHALL be ignored without a reply, and counted.

#### Scenario: Valid request
- **WHEN** a frontend sends `XREQ`, version 1, request id 42 to port 5002
- **THEN** the system replies to the sender's address and port with a status response whose request id is 42

#### Scenario: Version 2 request
- **WHEN** a frontend sends `XREQ`, version 2, request id 43 to port 5002
- **THEN** the system replies with a 96-byte response, version 2, whose request id is 43

#### Scenario: Malformed request
- **WHEN** a 12-byte datagram with magic `XREQ` and version 9 arrives
- **THEN** no reply is sent, and the malformed-request counter increments

### Requirement: Status response header
To a version 1 request, the system SHALL reply with a 76-byte datagram, big-endian. Bytes 0–15:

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
- **WHEN** a valid version 1 request with request id 7 arrives
- **THEN** the response is 76 bytes long, starts with `XRSP` version 1, and has request id 7 at offset 8

#### Scenario: Version 1 layout unchanged by the active tolerance
- **WHEN** the active tolerance has been changed to 0.05 rad, and a valid version 1 request arrives
- **THEN** the response is still 76 bytes, version 1, with the same field layout

### Requirement: Response integrity hash
Bytes 44–75 of every version 1 response SHALL be the SHA-256 digest of bytes 0–43 of that same response. A frontend that recomputes SHA-256 over bytes 0–43 can then detect any alteration.

#### Scenario: Frontend validates an intact response
- **WHEN** the frontend computes SHA-256 over bytes 0–43 of a received version 1 response
- **THEN** the result equals bytes 44–75

#### Scenario: Corruption is detectable
- **WHEN** any single bit in bytes 0–43 of a version 1 response is flipped in transit
- **THEN** the frontend's recomputed SHA-256 no longer equals bytes 44–75

### Requirement: Read-only interface
No datagram received on the status interface SHALL change:
- the monitor state
- a latched trip
- a limit
- a mapping constant
- the relay output

The one exception: an authenticated tolerance set request may change the active cross-check tolerance, under the rules of the position cross-check. A tightened tolerance can lead to a `discrepancy` trip through the normal cross-check. No datagram SHALL clear a trip or energise the relay.

#### Scenario: Frontend cannot reset a trip
- **WHEN** the system is tripped and any datagram is sent to port 5002
- **THEN** the system remains tripped and the relay remains de-energised

#### Scenario: Applied loosening does not restart the axis
- **WHEN** the system is tripped, and an authenticated request raises the active tolerance from 0.10 to 0.20 rad
- **THEN** the change is applied, the system remains tripped, and the relay remains de-energised until `ack` is entered on the serial console

#### Scenario: Unauthenticated datagram changes nothing
- **WHEN** a 56-byte `XSET` datagram with a wrong HMAC arrives
- **THEN** the active tolerance, the monitor state and the relay output are unchanged

## ADDED Requirements

### Requirement: Status response version 2
To a version 2 request, the system SHALL reply with a 96-byte datagram, big-endian. Bytes 0–43 are as in version 1, except byte 4 = 2 and flag bit 2 = cross-check evaluated. Then:

| Offset | Size | Field |
|---|---|---|
| 44 | 4 | active tolerance u32, µrad |
| 48 | 4 | tolerance generation u32 |
| 52 | 4 | boot id u32 |
| 56 | 4 | cross-check distance u32, µrad (0 if not evaluated) |
| 60 | 4 | set requests not applied, u32 |

#### Scenario: Active tolerance reported
- **WHEN** the active tolerance is 0.05 rad after 3 applied changes, and a valid version 2 request arrives
- **THEN** the response is 96 bytes long, with 50000 at offset 44 and 3 at offset 48

#### Scenario: Cross-check not evaluated
- **WHEN** the external channel is invalid, and a valid version 2 request arrives
- **THEN** flag bit 2 is 0 and the distance at offset 56 is 0

### Requirement: Version 2 integrity and consistency
Bytes 64–95 of every version 2 response SHALL be the SHA-256 digest of bytes 0–63 of that response. Bytes 5–59 SHALL come from the same completed safety cycle.

#### Scenario: Intact version 2 response
- **WHEN** the frontend computes SHA-256 over bytes 0–63 of a received version 2 response
- **THEN** the result equals bytes 64–95

#### Scenario: Corrupted version 2 response is detectable
- **WHEN** any single bit in bytes 0–63 of a version 2 response is flipped in transit
- **THEN** the frontend's recomputed SHA-256 no longer equals bytes 64–95

### Requirement: Boot id
At every power-up, restart and watchdog reset, the system SHALL choose a new 32-bit boot id, never 0, from a source that varies between starts. It SHALL keep the boot id until the next restart.

#### Scenario: Boot id changes across restarts
- **WHEN** the board is power-cycled 5 times and the boot id is read from a version 2 response after each start
- **THEN** all 5 values are non-zero and distinct

### Requirement: Tolerance set request format
The system SHALL accept tolerance set requests as 56-byte UDP datagrams on port 5002 of the frontend interface, big-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `XSET` |
| 4 | 1 | version = 1 |
| 5 | 1 | parameter id (1 = cross-check tolerance) |
| 6 | 2 | reserved = 0 |
| 8 | 4 | boot id |
| 12 | 8 | counter u64 |
| 20 | 4 | requested value u32, µrad |
| 24 | 32 | HMAC-SHA256 of bytes 0–23 |

#### Scenario: Well-formed request
- **WHEN** a 56-byte datagram with magic `XSET`, version 1 and parameter id 1 arrives
- **THEN** the system goes on to check its HMAC

### Requirement: Malformed set requests
An `XSET` datagram with the wrong length, magic or version SHALL be ignored without a reply, and counted as not applied.

#### Scenario: Wrong length
- **WHEN** a 55-byte datagram starting with `XSET` arrives
- **THEN** no reply is sent, the active tolerance is unchanged, and the not-applied counter increments

### Requirement: Tolerance set authentication
The system SHALL compute HMAC-SHA256 over bytes 0–23 of each well-formed `XSET`, using a 32-byte key fixed at build time. It SHALL compare the result with bytes 24–55 in constant time. On a mismatch, it SHALL ignore the request without a reply and count it. The build SHALL fail if the key is missing, not exactly 32 bytes, or all zero.

#### Scenario: Wrong key
- **WHEN** a well-formed `XSET` signed with a different key arrives
- **THEN** no reply is sent, the active tolerance is unchanged, and the not-applied counter increments

#### Scenario: Missing key
- **WHEN** the firmware is built without a key file
- **THEN** the build fails with a message naming the missing key

### Requirement: Replay protection
For an authenticated `XSET`, the system SHALL check two things:
1. The boot id SHALL equal the current boot id, otherwise the result is `bad-boot-id`.
2. The counter SHALL be greater than the highest counter accepted since this start, otherwise the result is `replay`.

A request passing both checks SHALL raise that highest counter, whatever its final result. The highest counter SHALL be 0 after every start.

#### Scenario: Identical request sent twice
- **WHEN** an authenticated `XSET` with counter 5 is applied, and the same datagram arrives again
- **THEN** the second one gets result `replay` and changes nothing

#### Scenario: Request from before a restart
- **WHEN** a request captured before a power cycle is sent after it
- **THEN** the reply is `bad-boot-id`, and nothing changes

#### Scenario: Rejected loosening cannot be replayed later
- **WHEN** an authenticated loosening with counter 9 is rejected as `running`, the system later trips, and the same datagram is sent again
- **THEN** the second one gets result `replay`, and the active tolerance is unchanged

### Requirement: Tolerance set reply
For every authenticated `XSET`, the system SHALL reply within 10 ms with a 60-byte `XSAK` datagram, big-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `XSAK` |
| 4 | 1 | version = 1 |
| 5 | 1 | result code |
| 6 | 2 | reserved = 0 |
| 8 | 4 | current boot id |
| 12 | 8 | counter from the request |
| 20 | 4 | active tolerance after the request, µrad |
| 24 | 4 | tolerance generation |
| 28 | 32 | HMAC-SHA256 of bytes 0–27, same key |

#### Scenario: Reply is signed
- **WHEN** an authenticated `XSET` with counter 12 is processed
- **THEN** a 60-byte `XSAK` echoing counter 12 arrives within 10 ms, and HMAC-SHA256 of its bytes 0–27 with the key equals bytes 28–59

#### Scenario: Core 1 does not answer
- **WHEN** an authenticated, in-bounds `XSET` arrives and the safety core does not take it within 5 ms
- **THEN** the `XSAK` has result 6, and the frontend reads the generation from a version 2 response to learn the outcome

### Requirement: Tolerance set result codes
The `XSAK` result code SHALL be one of:

| Code | Result |
|---|---|
| 0 | applied |
| 1 | out-of-bounds |
| 2 | running (loosening refused) |
| 3 | bad-boot-id |
| 4 | replay |
| 5 | bad-parameter |
| 6 | timeout (outcome unknown, the frontend must read the status) |

#### Scenario: Tightening applied
- **WHEN** the system is running with active tolerance 0.10 rad, and an authenticated `XSET` requests 50000 µrad
- **THEN** an `XSAK` with result 0, active tolerance 50000 and a valid HMAC arrives within 10 ms

#### Scenario: Loosening refused while running
- **WHEN** the system is running with active tolerance 0.10 rad, and an authenticated `XSET` requests 200000 µrad
- **THEN** the `XSAK` has result 2 and active tolerance 100000

#### Scenario: Unknown parameter
- **WHEN** an authenticated `XSET` with parameter id 2 arrives
- **THEN** the `XSAK` has result 5 and nothing changes

### Requirement: Tolerance set rate limit
The system SHALL process at most 10 `XSET` datagrams per second. It SHALL ignore the excess without a reply, and count it as not applied. This limit SHALL be separate from the status-request limit. Set requests SHALL NOT delay the safety cycle.

#### Scenario: Set request flood
- **WHEN** 1000 `XSET` datagrams arrive within one second
- **THEN** at most 10 are processed, the safety cycle keeps its 1 ms period, and no `overrun` trip occurs
