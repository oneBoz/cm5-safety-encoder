# test-position-notification Specification

## Purpose

Gives the bench operator a visible, notification-only signal on the serial console and in the operator console when the SSI encoder's trusted position crosses a fixed, build-time test position, without affecting the safety function.

## Requirements

### Requirement: Build-time test position
The firmware SHALL have a test position `TEST_POS` in encoder counts (default 2048) and a hysteresis `TEST_POS_HYST` in counts (default 16), fixed at build time. The build SHALL fail if `TEST_POS` exceeds 16777215 (24 bits) or if `TEST_POS_HYST` exceeds `TEST_POS`. Neither value SHALL be changeable at runtime.

#### Scenario: Default build
- **WHEN** the firmware is built without overrides
- **THEN** `TEST_POS` is 2048 and `TEST_POS_HYST` is 16

#### Scenario: Out-of-range value rejected
- **WHEN** the firmware is built with `TEST_POS=16777216`
- **THEN** the build fails with an error naming `TEST_POS`, and no image is produced

### Requirement: Notify when the position rises above the test position
In the 1 ms cycle where the trusted SSI position first exceeds `TEST_POS`, the board SHALL log `POS above <TEST_POS> pos=<position>` on the serial console. It SHALL log it again only after a "back at or below" event.

#### Scenario: Crossing upwards
- **WHEN** the trusted position goes from 2048 to 2049 with the defaults
- **THEN** that cycle logs `POS above 2048 pos=2049` exactly once

#### Scenario: At the threshold
- **WHEN** the trusted position is exactly 2048
- **THEN** no `POS above` line is logged

### Requirement: Notify when the position falls back
After a `POS above` event, in the 1 ms cycle where the trusted position is first at or below `TEST_POS - TEST_POS_HYST`, the board SHALL log `POS back at or below <TEST_POS - TEST_POS_HYST> pos=<position>`. A position between the two thresholds SHALL log nothing.

#### Scenario: Falling back
- **WHEN** the position was above 2048 and falls to 2032 with the defaults
- **THEN** that cycle logs `POS back at or below 2032 pos=2032`

#### Scenario: Resting on the edge
- **WHEN** after `POS above 2048`, the position moves between 2040 and 2060
- **THEN** no further `POS` line is logged

### Requirement: Untrusted position holds the notification state
The notification SHALL use only trusted SSI positions. While the position is untrusted (encoder fault, unplugged, invalid frames), no `POS` event SHALL be logged, and the last state SHALL be kept.

#### Scenario: Encoder unplugged while above
- **WHEN** the position is above `TEST_POS` and the encoder is unplugged, so every frame fails the monoflop check
- **THEN** no `POS back` line is logged, and the `encoder-fault` trip proceeds as before (within 3 ms, relay de-energised)

### Requirement: Notification never affects the safety function
`POS` events SHALL NOT trip, clear a trip, block or allow an `ack`, or change the relay output. They SHALL be logged whether the board is tripped or running.

#### Scenario: Crossing while running
- **WHEN** the board is running and the trusted position crosses `TEST_POS` inside the travel window
- **THEN** `POS above` is logged, the board stays running and the relay stays energised

#### Scenario: Crossing while tripped
- **WHEN** the board is tripped (e.g. `power-up`, external channel disconnected) and the position crosses `TEST_POS`
- **THEN** `POS above` is logged, and the latched trip reason is unchanged

### Requirement: Shown in the operator console
The operator console's event list SHALL show `POS above` as "Position above <n>" and `POS back at or below` as "Position back at or below <n>", each with the position as detail, styled apart from trips, within 1 s of the line being logged. Lines that do not match exactly SHALL be ignored.

#### Scenario: Event displayed
- **WHEN** the serial log gets `POS above 2048 pos=2049` for the current boot
- **THEN** within 1 s the console lists "Position above 2048" with detail "position 2049"

#### Scenario: Malformed line
- **WHEN** the log has `POS above two pos=x`
- **THEN** no event is shown for that line
