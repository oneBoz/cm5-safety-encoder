# Spec Delta

## Purpose

A local web page on the operator's Mac that shows the safety monitor's whole state, its recent events and the cross-check tolerance, and lets the operator change the tolerance within the board's rules. The page never controls the safety function: it can only view, and request tolerance changes that the board decides.

## ADDED Requirements

### Requirement: Local-only access
The console bridge SHALL listen on 127.0.0.1 only. Every API request SHALL carry the 128-bit token printed at start, and SHALL have `Host` exactly `127.0.0.1:<port>`. A request that changes something SHALL also have `Origin` `http://127.0.0.1:<port>`. Any other request SHALL get HTTP 403 immediately, and nothing SHALL be sent to the board for it. The tolerance key SHALL stay in the bridge and never be sent to the page.

#### Scenario: Request from another website
- **WHEN** a page from another origin, open in the same browser, POSTs a tolerance change to the bridge
- **THEN** the bridge answers 403, and the board receives nothing

#### Scenario: Request from the network
- **WHEN** another machine connects to the Mac's LAN address on the bridge port
- **THEN** the connection is refused

#### Scenario: Page source
- **WHEN** the page is loaded
- **THEN** neither its HTML nor any API response contains the tolerance key

### Requirement: Board state display
The page SHALL poll status version 3 at 10 Hz, and show one of three states:
- running;
- tripped, with the latched reason;
- board not responding.

A reply that fails the SHA-256 check or has the wrong request id SHALL count as no reply. After 2 s without a valid reply, the page SHALL show "board not responding" and blank every board value, rather than the last ones.

#### Scenario: Tripped on discrepancy
- **WHEN** the board reports state tripped with reason `discrepancy`
- **THEN** the banner shows "Tripped: discrepancy" within 200 ms

#### Scenario: Board switched off
- **WHEN** the board stops answering at time t
- **THEN** by t + 2 s the page shows "board not responding", the position, yaw, pitch, distance and tolerance show "—", and tolerance changes are disabled

#### Scenario: Corrupted reply
- **WHEN** every reply for 3 s fails the hash check
- **THEN** the page shows "board not responding", and no value from those replies is displayed

### Requirement: No acknowledgement from the page
The page SHALL offer no control that clears a trip, acknowledges, or energises the relay. While tripped, it SHALL tell the operator to type `ack` on the serial console once the cause is cleared.

#### Scenario: Tripped system
- **WHEN** the board reports tripped
- **THEN** the page shows the serial-console instruction, and contains no acknowledge or reset control

### Requirement: Position against the travel window
The page SHALL show the SSI position against the travel window, using `LIMIT_MIN` and `LIMIT_MAX` from status version 3. While the position is untrusted, it SHALL show "untrusted" and SHALL NOT draw the position marker.

#### Scenario: Inside the window
- **WHEN** the board reports a trusted position of 150000 with limits 10000 and 200000
- **THEN** the gauge marks 150000 inside the window, labelled with both limits

#### Scenario: Encoder untrusted
- **WHEN** the board reports the SSI position as untrusted
- **THEN** the position reads "untrusted", and no marker is drawn

### Requirement: Cross-check view
The page SHALL show:
- the cross-check distance;
- the active tolerance and its generation;
- the margin (tolerance minus distance);
- a chart of the last 60 s of distance and active tolerance, with tripped periods marked.

While the cross-check is not evaluated, it SHALL show "n/a" for the distance and the margin.

#### Scenario: Negative margin
- **WHEN** the distance is 0.083 rad and the active tolerance 0.050 rad
- **THEN** the margin shows −0.033 and is highlighted as over the tolerance

#### Scenario: External channel invalid
- **WHEN** the board reports the cross-check as not evaluated
- **THEN** the distance and the margin show "n/a", and the chart shows a gap

### Requirement: Tolerance change from the page
The page SHALL accept a new tolerance only within the bounds reported in status version 3, and send it as one signed request through the bridge. It SHALL then show the result from the board's authenticated reply: result, active value and generation. If no authenticated reply arrives, it SHALL say so and leave the displayed tolerance to the next status. While the board is not responding, changes SHALL be disabled.

#### Scenario: Tighten while running
- **WHEN** the system is running, the distance is 0.031 rad, the active tolerance is 0.050, and the operator applies 0.040
- **THEN** the page shows "applied", active 0.040 rad, and the next generation

#### Scenario: Loosen while running
- **WHEN** the system is running and the operator applies 0.080 with active 0.050
- **THEN** the page shows the board's refusal `running`, and the active tolerance stays 0.050

#### Scenario: Outside the bounds
- **WHEN** the board reports bounds 0.010 to 0.500 rad and the operator enters 0.6
- **THEN** the page does not send the request, and explains the bounds

### Requirement: Confirmation before tightening below the distance
While the system is running, a requested tolerance below the current distance SHALL first ask for confirmation. The alert SHALL state the current distance and that the system will trip on `discrepancy`. The only choices SHALL be "Tighten and Trip" (destructive) and "Cancel", with Cancel the default. Cancel SHALL send nothing.

#### Scenario: Operator cancels
- **WHEN** the system is running with distance 0.031 rad, the operator applies 0.020, and then chooses Cancel
- **THEN** no request is sent, and the active tolerance is unchanged

#### Scenario: Operator confirms
- **WHEN** the operator chooses "Tighten and Trip" in that alert
- **THEN** the request is sent, the board applies it, and the page shows the `discrepancy` trip once the board reports it

### Requirement: Event list from the serial console log
The bridge SHALL read the board's events from the serial console log written on the Mac: trips, further faults, acknowledgements, tolerance changes and external-channel changes. It SHALL list only lines after the log's most recent boot-id line, and only if that boot id matches the board's. Otherwise it SHALL say the log is missing or from another boot, and show no events. The page SHALL show the newest 50, refreshed at least once per second.

#### Scenario: New trip appears
- **WHEN** the board logs `TRIP discrepancy` on the serial console
- **THEN** the event appears at the top of the page's list within 1 s

#### Scenario: Log from an earlier boot
- **WHEN** the newest boot id in the log is `257EF03A` but the board reports `7DFC39CA`
- **THEN** the list shows "serial log is from another boot", and no events

#### Scenario: Serial monitor not running
- **WHEN** the log file does not exist or has not changed for 10 s while the board answers
- **THEN** the list says the serial log is unavailable or not updating, and keeps no stale events on screen as current

### Requirement: Legible in light and dark appearance
The page SHALL follow the system's light or dark appearance. Text SHALL have a contrast of at least 4.5:1 (3:1 at 24 px and above), and controls SHALL be at least 44 × 44 px. States SHALL differ in text and symbol, not in colour alone.

#### Scenario: Dark appearance
- **WHEN** the Mac is set to dark appearance
- **THEN** the page renders in dark colours and every text element still meets 4.5:1

#### Scenario: Colour-blind operator
- **WHEN** the page is viewed in greyscale
- **THEN** running, tripped and not responding are still told apart by their titles and symbols
