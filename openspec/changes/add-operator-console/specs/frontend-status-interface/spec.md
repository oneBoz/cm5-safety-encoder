# Spec Delta

## MODIFIED Requirements

### Requirement: Status request format
The system SHALL accept status requests as 12-byte UDP datagrams on port 5002 of the network interface assigned to the frontend, from any source address. Integers are big-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `XREQ` |
| 4 | 1 | version = 1, 2 or 3 |
| 5 | 3 | reserved = 0 |
| 8 | 4 | request id u32 |

A version 1 request SHALL get the 76-byte version 1 response, a version 2 request the 96-byte version 2 response, and a version 3 request the 112-byte version 3 response. Malformed requests (wrong length, magic or version) SHALL be ignored without a reply, and counted.

#### Scenario: Valid request
- **WHEN** a frontend sends `XREQ`, version 1, request id 42 to port 5002
- **THEN** the system replies to the sender's address and port with a status response whose request id is 42

#### Scenario: Version 2 request
- **WHEN** a frontend sends `XREQ`, version 2, request id 43 to port 5002
- **THEN** the system replies with a 96-byte response, version 2, whose request id is 43

#### Scenario: Version 3 request
- **WHEN** a frontend sends `XREQ`, version 3, request id 44 to port 5002
- **THEN** the system replies with a 112-byte response, version 3, whose request id is 44

#### Scenario: Malformed request
- **WHEN** a 12-byte datagram with magic `XREQ` and version 9 arrives
- **THEN** no reply is sent, and the malformed-request counter increments

## ADDED Requirements

### Requirement: Status response version 3
To a version 3 request, the system SHALL reply with a 112-byte datagram, big-endian. Bytes 0–63 SHALL be as in version 2, except byte 4 = 3. Then:

| Offset | Size | Field |
|---|---|---|
| 64 | 4 | `LIMIT_MIN` u32, counts |
| 68 | 4 | `LIMIT_MAX` u32, counts |
| 72 | 4 | `CROSS_TOL_MIN_RAD` u32, µrad |
| 76 | 4 | `CROSS_TOL_MAX_RAD` u32, µrad |
| 80 | 32 | SHA-256 of bytes 0–79 |

Bytes 64–79 SHALL be the build-time values of the running firmware.

#### Scenario: Limits reported
- **WHEN** the firmware is built with `LIMIT_MIN` 10000, `LIMIT_MAX` 200000 and tolerance bounds 0.01 / 0.50 rad, and a valid version 3 request arrives
- **THEN** the response is 112 bytes long with 10000 at offset 64, 200000 at offset 68, 10000 at offset 72 and 500000 at offset 76

#### Scenario: Version 2 unchanged
- **WHEN** a valid version 2 request arrives after this change
- **THEN** the response is still 96 bytes, byte-identical in layout to version 2

### Requirement: Version 3 integrity and consistency
Bytes 80–111 of every version 3 response SHALL be the SHA-256 digest of bytes 0–79 of that response. Bytes 5–59 SHALL come from the same completed safety cycle, as in version 2.

#### Scenario: Intact version 3 response
- **WHEN** the frontend computes SHA-256 over bytes 0–79 of a received version 3 response
- **THEN** the result equals bytes 80–111

#### Scenario: Corrupted version 3 response is detectable
- **WHEN** any single bit in bytes 0–79 of a version 3 response is flipped in transit
- **THEN** the frontend's recomputed SHA-256 no longer equals bytes 80–111
