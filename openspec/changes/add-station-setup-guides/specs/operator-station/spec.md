# Spec Delta

## Purpose

The PC attached to the safety monitor, which boots it over TFTP, carries its serial console and runs the operator tools, on macOS (development and bench) or Windows (validation and production). It defines what that station must provide, how a release gets onto it intact, and what must pass on it before the board is used in production. The station can only view and boot the board: losing it must never energise the relay.

## ADDED Requirements

### Requirement: Boot service at the fixed address
The station SHALL serve `k.img` over TFTP (UDP 69) at `192.168.2.44/24`, on the cable to the CM5's USB Ethernet adapter, the address and interface fixed in U-Boot. The boot folder SHALL contain no `test.img`. The board SHALL start the safety firmware only from an image this service delivers.

#### Scenario: Normal boot
- **WHEN** the station serves `k.img` and the CM5 is power-cycled
- **THEN** the TFTP log shows `RRQ k.img` from `192.168.2.48`, and the serial log shows `TRIP power-up` within 30 s of power-on

#### Scenario: Station off or cable out
- **WHEN** the CM5 is powered with no TFTP server reachable at `192.168.2.44`
- **THEN** the board stops at `U-Boot>`, the safety firmware does not start, and the relay output stays de-energised

#### Scenario: Leftover test image
- **WHEN** `test.img` is present in the boot folder at power-up
- **THEN** the installation steps for a release fail their check and name the file, before the operator power-cycles

### Requirement: Serial console log on macOS and Windows
The serial monitor SHALL run unchanged on macOS and Windows. With no port given, it SHALL find the Raspberry Pi Debug Probe by USB ID, open it at 115200 8N1, and append every received byte unaltered to `run/serial.log`. When the probe disappears it SHALL log that, and reconnect within 2 s of the probe returning.

#### Scenario: Windows, probe on any COM port
- **WHEN** the serial monitor is started on Windows with no `--port` and the Debug Probe is on `COM7`
- **THEN** the log shows `connected COM7`, and the board's lines appear in `run/serial.log` byte for byte as received

#### Scenario: Probe unplugged and replugged
- **WHEN** the Debug Probe is unplugged and plugged back in while the monitor runs
- **THEN** the log shows `disconnected`, then `connected` within 2 s of the probe returning, and the monitor keeps running

#### Scenario: No probe present
- **WHEN** the monitor starts with no Debug Probe attached
- **THEN** it logs `waiting for` the probe once, keeps waiting, and does not exit

### Requirement: Event list fed on both platforms
The operator console bridge SHALL read the serial monitor's log on Windows exactly as on macOS: while the monitor holds the log open for writing, the bridge SHALL be able to read it, and the same board output SHALL produce the same event list on both platforms.

#### Scenario: Trip shown on Windows
- **WHEN** on the Windows station the board logs `TRIP over-limit` while the serial monitor and bridge run
- **THEN** the event appears in the operator console's list within 1 s, as it does on macOS

#### Scenario: Monitor not running on Windows
- **WHEN** the serial monitor is stopped on the Windows station for 10 s while the board answers
- **THEN** the event list says the serial log is not updating, and shows no stale events as current

### Requirement: Console input stays on the station
The serial monitor SHALL send a line to the board only when it is typed into the monitor's own terminal, or, on macOS and Linux, written to the local named pipe `run/serial.in`. It SHALL open no network socket. Each line SHALL be sent at most one character per 2 ms, followed by a carriage return.

#### Scenario: Operator acknowledges on Windows
- **WHEN** the operator types `ack` and Enter in the serial monitor's window
- **THEN** the board receives `ack` followed by a carriage return, and the log shows `console: ack requested`

#### Scenario: Scripted input on macOS
- **WHEN** `echo ack > ../run/serial.in` is run on the Mac while the monitor runs
- **THEN** the board receives `ack`, as before this change

#### Scenario: Network attempt
- **WHEN** another host on either network tries to connect to the station to send console input
- **THEN** no listening port of the serial monitor exists, and the board receives nothing

#### Scenario: Input with the probe unplugged
- **WHEN** a line is typed while the Debug Probe is disconnected
- **THEN** the line is not sent later, and the log records `dropped input, port not connected`

### Requirement: Release integrity on install
Each release SHALL carry `k.img` with its SHA-256, the build ID it reports and the git commit it was built from. The station SHALL install an image only after its SHA-256 matches the release's, SHALL keep the previously installed image for rollback, and SHALL replace `k.img` in one step.

#### Scenario: Image corrupted in transfer
- **WHEN** the `k.img` received on the station has a SHA-256 different from the release's
- **THEN** the install step stops, and the installed `k.img` is left unchanged

#### Scenario: Running image matches the release
- **WHEN** the board boots after an install
- **THEN** the serial log's first line shows the build ID recorded in the release, and the TFTP log shows the size of the installed file

#### Scenario: Rollback
- **WHEN** the operator restores the previous image as `k.img` and power-cycles
- **THEN** the board boots the previous build ID, starts tripped with `power-up`, and needs `ack` to run

### Requirement: Validation before production use
A board and station SHALL be used in production only after the station's validation checklist has passed on that station with that release. The checklist SHALL cover every trip reason that can be caused from outside the board, the `ack` refusal rules, and the station-missing case. The checklist SHALL record date, build ID and result per check.

#### Scenario: Encoder unplugged during validation
- **WHEN** the SSI encoder cable is unplugged while running
- **THEN** the board trips `encoder-fault` within 3 ms, the relay de-energises, and the check is recorded as passed only if both are seen

#### Scenario: Failed check blocks production
- **WHEN** any checklist item fails
- **THEN** the checklist result is "not validated", and the guide directs the operator not to put the board into production until a fixed release passes the whole checklist

#### Scenario: Acknowledge refused
- **WHEN** `ack` is typed while the external encoder is stopped
- **THEN** the board stays tripped, and the log says why (`ack rejected: ext-fault`)
