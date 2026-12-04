# Spec Delta

## Purpose

The PC attached to the safety monitor, on macOS (development and bench) or Windows (validation and production). It carries the board's serial console and runs the operator tools. It is also the only way to change the image the board boots from its own eMMC: through a verified flash. This spec defines what that station must provide, how a release gets onto the board intact, and what must pass before the board is used in production. The station can view the board and flash it. Losing it must never energise the relay.

## ADDED Requirements

### Requirement: Board boots its own stored image
After the one-time switch, the board SHALL autoboot only `safety-encoder.img` from the first FAT partition of its eMMC (`mmc 0:1`), with no station present. It SHALL start tripped (`power-up`) with the relay de-energised. If the stored image cannot be loaded, it SHALL stop at `U-Boot>` with the relay de-energised.

#### Scenario: Power-up with no station
- **WHEN** the CM5 is power-cycled with the boot cable unplugged and no serial monitor running
- **THEN** the safety firmware starts from eMMC, and the serial log, once the monitor is started, shows the flashed build ID and `TRIP power-up` within 30 s of power-on; the relay is de-energised throughout

#### Scenario: Stored image missing or unreadable
- **WHEN** `safety-encoder.img` is absent from `mmc 0:1`, or `fatload` fails on it, at power-up
- **THEN** the board stops at `U-Boot>` within 10 s of power-on, the safety firmware does not start, and the relay stays de-energised

#### Scenario: Stored image panics at start
- **WHEN** the stored image panics or hangs during start-up
- **THEN** the watchdog resets the board into U-Boot within 1 s, U-Boot boots the same image again, and the relay stays de-energised in every cycle until `flash.py --rollback` or a new flash

### Requirement: Boot cannot be redirected from the cable
At power-up the board SHALL make no TFTP or web loader request, so no file served on the boot cable can change which image runs.

#### Scenario: Files on the boot cable are ignored
- **WHEN** a host at `192.168.2.44` serves both `k.img` and `test.img`, and the CM5 is power-cycled
- **THEN** the host's TFTP log shows no request from `192.168.2.48`, and the board runs the flashed build ID

#### Scenario: Station plugged in but idle
- **WHEN** the station is on the boot cable with no TFTP server running, and the CM5 is power-cycled
- **THEN** the board boots the flashed build ID within 30 s, with no delay waiting for a server

### Requirement: One-time switch recorded from the repo
The switch to eMMC autoboot SHALL be made only by the repo's switch script. It SHALL change exactly `bootcmd` (to load and start `safety-encoder.img` from `mmc 0:1`) and `web_enable` (to `0`), and record the full `printenv` before and after under `docs/board/`. It SHALL save nothing unless the stored `safety-encoder.img` matches the given release. It SHALL never send `reset`. Its revert mode SHALL restore both settings from the "before" record.

#### Scenario: Switch on a flashed board
- **WHEN** the switch script runs against a board whose `safety-encoder.img` matches the given release
- **THEN** `uboot-env-before.txt` and `uboot-env-after.txt` are written; they differ in exactly `bootcmd` and `web_enable`; and after the operator's power cycle the board logs the release's build ID without a TFTP request

#### Scenario: Unflashed or mismatched image
- **WHEN** `safety-encoder.img` is absent, or its CRC-32 differs from the given release's
- **THEN** the script exits non-zero before any `setenv`, and directs the operator to flash first

#### Scenario: Unexpected setting changed
- **WHEN** the "after" `printenv` differs from the "before" in any setting other than `bootcmd` and `web_enable`
- **THEN** the script reports a failure naming that setting, and the guide directs the operator to run the revert before using the board

#### Scenario: Another project changed the boot command
- **WHEN** the check mode runs and the board's `bootcmd` or `web_enable` differs from `uboot-env-after.txt`
- **THEN** the check exits non-zero naming the setting and both values, sends no `setenv` or `saveenv`, and the validation result is "not validated"

### Requirement: Other projects' files are never touched
The board's boot partition is shared with other projects. The flash and switch scripts SHALL write, rename or remove only files whose names start with `safety-encoder.`, and SHALL change no U-Boot setting other than `bootcmd` and `web_enable`.

#### Scenario: Flash next to other projects' files
- **WHEN** a release is flashed onto a board whose `mmc 0:1` also holds `kernel_2712.img`, `k.img` and other files
- **THEN** after the flash every file without the `safety-encoder.` prefix has the same size and CRC-32 as before

#### Scenario: Request for another file name
- **WHEN** the flash script would be asked, by an option or a bug, to write a file without the `safety-encoder.` prefix
- **THEN** it exits non-zero before sending the command, and the board is not written

### Requirement: Verified flash with rollback
The board's stored image SHALL change only through the repo's flash script. It SHALL check the SHA-256 first, then the size and CRC-32 of the image in RAM (never at `0x80000`). It SHALL write `safety-encoder.new` and verify it by read-back before it replaces `safety-encoder.img`, which is kept as `safety-encoder.prev`. It SHALL then boot it and confirm the build ID and `TRIP power-up` within 30 s. A mismatch SHALL stop it, naming the step.

#### Scenario: Release flashed
- **WHEN** the operator runs the flash script with a verified release and power-cycles the board when asked
- **THEN** the script reports each step as passed, the previous image is on the eMMC as `safety-encoder.prev`, and the serial log shows the release's build ID and `TRIP power-up`

#### Scenario: Corrupted release file
- **WHEN** the release's `k.img` has a SHA-256 different from `SHA256SUMS`
- **THEN** the script exits non-zero before opening the serial port or the TFTP server, and the board is not touched

#### Scenario: Transfer damaged or interrupted
- **WHEN** the TFTP transfer to the board is cut off, or the CRC-32 that U-Boot reports for the loaded image differs from the station's
- **THEN** the script stops before any `fatwrite`, names the step, and the next power-up boots the previously stored build ID

#### Scenario: Read-back mismatch
- **WHEN** the CRC-32 of `safety-encoder.new` read back from the eMMC differs from the station's
- **THEN** the script removes `safety-encoder.new`, exits non-zero, does not boot the new image, and `safety-encoder.img` is unchanged

#### Scenario: Power lost during a write
- **WHEN** the CM5 loses power while the script writes to the eMMC
- **THEN** the script reports the lost connection and exits non-zero; at the next power-up the board either boots the previous image or stops at `U-Boot>`; the next run of the flash script reports a leftover `safety-encoder.new` or a missing `safety-encoder.img` before doing anything else; the relay stays de-energised in every case until a verified flash and `ack`

### Requirement: Rollback to the previous image
The flash script's rollback SHALL swap `safety-encoder.prev` and `safety-encoder.img`, read the new `safety-encoder.img` back, then boot it and report the build ID it sees.

#### Scenario: Rollback
- **WHEN** the operator runs the rollback and power-cycles the board when asked
- **THEN** the board boots the previous build ID, starts tripped with `power-up`, and needs `ack` to run

#### Scenario: No previous image
- **WHEN** the rollback runs and `safety-encoder.prev` is absent from `mmc 0:1`
- **THEN** the script exits non-zero saying so, and `safety-encoder.img` is left unchanged

### Requirement: Flash and switch scripts touch only what they must
The flash and switch scripts SHALL open the Debug Probe only when no other program holds it, and append their traffic to the serial log. They SHALL send a key only after seeing the autoboot countdown, and otherwise only their fixed U-Boot commands. They SHALL never send `ack` or `reset`. The flash script SHALL never send `setenv` or `saveenv`. Its TFTP server SHALL serve one file, never named `k.img` or `test.img`, only while it runs.

#### Scenario: Countdown not seen
- **WHEN** no autoboot countdown appears in the serial output within 60 s of the script asking for a power cycle
- **THEN** the script exits non-zero without having sent any byte to the board, and stops its TFTP server

#### Scenario: Probe held by the serial monitor
- **WHEN** the flash script starts while the serial monitor or another program holds the Debug Probe
- **THEN** it exits non-zero saying the port is in use, before starting its TFTP server, and sends nothing

#### Scenario: Running firmware not typed into
- **WHEN** the flash script is started while the board's safety firmware is running, and the operator does not power-cycle
- **THEN** the script sends no byte to the board before the countdown line appears, so the running firmware receives no input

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
Each release SHALL carry `k.img` with its SHA-256, the build ID it reports and the git commit it was built from. The station SHALL check the SHA-256 before flashing. The station SHALL install a release onto the board only through the verified flash.

#### Scenario: Image corrupted in transfer to the station
- **WHEN** the `k.img` received on the station has a SHA-256 different from the release's
- **THEN** the documented install step and the flash script both stop, and the board's stored image is left unchanged

#### Scenario: Running image matches the release
- **WHEN** the board boots after a flash
- **THEN** the serial log's first line shows the build ID recorded in the release's `RELEASE.txt`

### Requirement: Validation before production use
A board and station SHALL be used in production only after the station's validation checklist has passed on that station with that release. The checklist SHALL cover:
- every trip reason that can be caused from outside the board;
- the `ack` refusal rules;
- booting with no station;
- that files on the boot cable cannot redirect the boot;
- a flash followed by a rollback. The checklist SHALL record date, build ID and result per check.

#### Scenario: Encoder unplugged during validation
- **WHEN** the SSI encoder cable is unplugged while running
- **THEN** the board trips `encoder-fault` within 3 ms, the relay de-energises, and the check is recorded as passed only if both are seen

#### Scenario: Failed check blocks production
- **WHEN** any checklist item fails
- **THEN** the checklist result is "not validated", and the guide directs the operator not to put the board into production until a fixed release passes the whole checklist

#### Scenario: Acknowledge refused
- **WHEN** `ack` is typed while the external encoder is stopped
- **THEN** the board stays tripped, and the log says why (`ack rejected: ext-fault`)

#### Scenario: Station missing during validation
- **WHEN** the board is power-cycled with the boot cable unplugged and no serial monitor running
- **THEN** the relay stays de-energised (meter), and the check is recorded as passed only if the restarted monitor then shows the flashed build ID and `TRIP power-up`
