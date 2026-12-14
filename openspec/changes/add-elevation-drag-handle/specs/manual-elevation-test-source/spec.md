# Spec Delta

## ADDED Requirements

### Requirement: Console elevation drag handle
Whenever the test elevation field is shown and enabled, the zone map panel SHALL show a drag handle on the map's elevation axis, with a target line across the map at the handle's elevation. While dragged, the line SHALL follow the pointer, snapped to 0.1° and held inside the elevation travel. The cursor SHALL keep showing the board's reported elevation.

#### Scenario: Drag the handle
- **GIVEN** a manual build at +45.0° with the panel showing the badge
- **WHEN** the operator drags the handle down to +20.0° and releases
- **THEN** the line follows the pointer in 0.1° steps, the last reply is "applied" with target +20.000, and the cursor follows the board's reported elevation to +20.0°

#### Scenario: Drag past the travel
- **WHEN** the operator drags the handle above the top of the map on a board with travel 0°…90°
- **THEN** the handle and line stop at +90.0°, and no request above 90000 mdeg is sent

#### Scenario: Handle absent on a normal build
- **WHEN** the board's status has flag `0x10` clear, or the board is not responding, or the bridge runs in serial-only mode
- **THEN** there is no usable handle and no request can be sent from it

### Requirement: Cancelling a drag
Esc during a drag SHALL end it with no further request sent, and return the line to the board's last confirmed target.

#### Scenario: Esc cancels a drag
- **WHEN** the operator presses Esc during a drag, before the next request is due
- **THEN** no further request is sent, and the line returns to the board's last confirmed target

#### Scenario: Esc with no drag
- **WHEN** the operator presses Esc while not dragging
- **THEN** nothing is sent and the line does not move

### Requirement: Keyboard operation of the handle
The handle SHALL take keyboard focus. Arrow Up/Down SHALL move it by 0.1° and Page Up/Down by 5°, held inside the elevation travel, with requests sent under the same limit as a drag.

#### Scenario: Keyboard
- **WHEN** the handle has focus at +45.0° and the operator presses Page Down twice
- **THEN** the handle reads +35.0°, and the board's target becomes +35.000 within 1 s of the last key press

#### Scenario: Key at the end of the travel
- **WHEN** the handle is at +90.0° and the operator presses Arrow Up
- **THEN** the handle stays at +90.0° and no request is sent

### Requirement: Drag handle send limit
While the handle moves, the console SHALL send its latest value at most 4 times a second (at least 250 ms between requests) and only when it changed. It SHALL send the final value within 1 s after the movement ends, unless the board already has it. Each request SHALL be one signed set request through the bridge, like the Set button.

#### Scenario: Rate stays inside the board's limit
- **WHEN** the operator drags the handle continuously for 2 s and releases
- **THEN** at most 9 requests are sent (4 a second plus the release), and the board's rate-limited counter does not increase

#### Scenario: Holding still sends nothing more
- **WHEN** the operator holds the handle still for 2 s during a drag, after its value was sent
- **THEN** no request is sent in those 2 s

### Requirement: Drag handle without a reply
When a request from the handle gets no authenticated reply, the panel SHALL say it was not applied within 1 s of the failure, and return the line to the board's last confirmed target.

#### Scenario: Board does not answer during a drag
- **WHEN** the board stops answering while the handle is being dragged
- **THEN** within 1 s of the failed request the panel says the request was not applied, the line returns to the last confirmed target, and the cursor keeps showing the board's last reported elevation as stale
