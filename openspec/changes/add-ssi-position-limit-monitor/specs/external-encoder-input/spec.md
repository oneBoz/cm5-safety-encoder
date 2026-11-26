# Spec Delta

## Purpose

Receive the external encoder's pitch and yaw angles, which it publishes over ZeroMQ. The yaw angle gives the safety cycle a second, independent measurement of the monitored axis. The channel is marked invalid as soon as messages stop, the connection drops, or a message cannot be parsed.

## ADDED Requirements

### Requirement: ZeroMQ subscription
The system SHALL connect as a ZeroMQ SUB socket, using ZMTP 3.x over TCP with the NULL security mechanism, to the external encoder's PUB socket at `tcp://EXT_HOST:EXT_PORT`. It SHALL subscribe to all messages (empty topic). The connection SHALL use the network interface assigned to the external encoder.

#### Scenario: Connect to publisher
- **WHEN** the external encoder's PUB socket is bound at `EXT_HOST:EXT_PORT` and the CM5 starts
- **THEN** the CM5 connects, completes the ZMTP handshake as a SUB peer, sends an all-topics subscription, and starts receiving messages

#### Scenario: Publisher not reachable
- **WHEN** nothing is listening at `EXT_HOST:EXT_PORT`
- **THEN** the external channel stays invalid with reason `ext-disconnected`, and the CM5 retries the connection every 1 s

#### Scenario: Connection lost
- **WHEN** an established connection is closed or reset
- **THEN** the external channel becomes invalid with reason `ext-disconnected` in the next safety cycle, and reconnection attempts start within 1 s

### Requirement: Message format
The system SHALL take the last frame of each received ZeroMQ message as a UTF-8 JSON object of at most 256 bytes. It SHALL contain the numeric members `pitch` and `yaw`, in radians. Other members SHALL be ignored. Topic frames before the last frame SHALL be ignored.

#### Scenario: Valid message
- **WHEN** a message with body `{"pitch": 0.125, "yaw": -1.5708}` is received
- **THEN** it is accepted with pitch 0.125 rad and yaw −1.5708 rad

#### Scenario: Extra members ignored
- **WHEN** a message with body `{"t": 1712, "yaw": 0.5, "pitch": 0.1, "src": "imu"}` is received
- **THEN** it is accepted with yaw 0.5 rad and pitch 0.1 rad

### Requirement: Message validation
The system SHALL reject a message, without changing the last accepted values, in these cases:
- body over 256 bytes → `size`
- not a JSON object → `format`
- `pitch` or `yaw` missing or not a number → `format`
- a value that is not finite, or whose magnitude exceeds 2π → `range`

Each reason SHALL have a counter.

#### Scenario: Missing yaw
- **WHEN** a message with body `{"pitch": 0.1}` is received
- **THEN** it is rejected with reason `format`, and counted

#### Scenario: Garbage body
- **WHEN** a message with body `hello` is received
- **THEN** it is rejected with reason `format`

#### Scenario: Out of range
- **WHEN** a message with body `{"pitch": 0.0, "yaw": 7.0}` is received
- **THEN** it is rejected with reason `range`

#### Scenario: Oversized body
- **WHEN** a message with a 300-byte body is received
- **THEN** it is rejected with reason `size`

### Requirement: External channel timeout
The safety cycle SHALL treat the external channel as invalid, with reason `ext-timeout`, whenever more than 50 ms have passed since the last accepted message while connected. Before the first accepted message after a (re)connection, the channel is invalid.

#### Scenario: Publisher stalls
- **WHEN** the publisher stops sending, but keeps the TCP connection open
- **THEN** the channel becomes invalid with reason `ext-timeout`, no later than 51 ms after the last accepted message

#### Scenario: First message after reconnect
- **WHEN** the connection has just been re-established and no message has been accepted yet
- **THEN** the channel is invalid until the first valid message arrives

### Requirement: Pitch is reported only
The system SHALL make the last accepted pitch value available to the status interface and the console status line. It SHALL NOT use pitch for any trip or acknowledgement decision.

#### Scenario: Pitch changes
- **WHEN** pitch varies between −3 and 3 rad while yaw tracks the SSI axis
- **THEN** no trip occurs because of pitch, and the status reports the latest pitch

### Requirement: Rejection counters
The system SHALL count accepted messages and rejections by reason (`size`, `format`, `range`), and connection losses. It SHALL make the total rejections available to the status interface and the console status line.

#### Scenario: Counters exposed
- **WHEN** 3 messages were rejected for `format` and 1 for `range`
- **THEN** the status interface reports 4 rejected external messages
