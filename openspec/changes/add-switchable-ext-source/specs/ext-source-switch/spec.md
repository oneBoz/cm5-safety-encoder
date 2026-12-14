# Spec Delta

## Purpose

Let the operator switch the external encoder of a bench build between the real encoder and the simulator at runtime, without a new image, while the cross-check stays fully active on whichever source is selected.

## ADDED Requirements

### Requirement: Switchable bench build only
Only a build made with `EXT_SWITCH=1` SHALL contain two external encoder endpoints: the real encoder at 192.168.3.10:5556 on eth0 and the simulator at 192.168.2.44:5556 on the frontend network. It SHALL boot on the real encoder, or on the simulator with `DIAG=extfe`, and log `BENCH BUILD: external encoder switchable`. Every other build SHALL answer parameter 3 with `bad-parameter` and change nothing.

#### Scenario: Boot source
- **WHEN** a build made with `EXT_SWITCH=1 DIAG=extfe` boots
- **THEN** the boot log contains `BENCH BUILD: external encoder switchable (boot source sim)` and the board subscribes to 192.168.2.44:5556

#### Scenario: Production build refuses the parameter
- **WHEN** a build without `EXT_SWITCH=1` receives a correctly signed XSET with parameter 3
- **THEN** the reply is `bad-parameter`, the board stays subscribed to its one endpoint, and nothing else changes

#### Scenario: Single NIC
- **WHEN** `make EXT_SWITCH=1 SINGLE_NIC=1` is run
- **THEN** the build fails with an error naming both flags

### Requirement: Switch only while tripped
A switchable build SHALL accept a correctly signed XSET with parameter 3 (value 0 real, 1 simulator) only while the monitor is tripped, decided by the safety core in the cycle that reads the request. While running it SHALL reply `running` and change nothing. A value other than 0 or 1 SHALL get `out-of-bounds`. The XSAK SHALL carry the source in force and a switch count, within 5 ms.

#### Scenario: Switch while tripped
- **WHEN** the board is tripped on the real encoder and a signed request for value 1 arrives
- **THEN** the reply is `applied` with source 1, the log shows `EXTSRC source=sim`, and the board subscribes to 192.168.2.44:5556

#### Scenario: Refused while running
- **WHEN** the board is running and a signed request for value 1 arrives
- **THEN** the reply is `running` with the current source, the source does not change, the output stays energised, and the log shows `EXTSRC refused: running`

#### Scenario: Bad value or signature
- **WHEN** a request carries value 2, or a wrong HMAC, or a replayed counter
- **THEN** value 2 is answered `out-of-bounds`, the wrong HMAC gets no reply and is counted as `bad HMAC`, the replay is answered `replay`, and the source does not change

### Requirement: No samples carried across a switch
When a switch is applied, the external channel SHALL become invalid (`ext-fault`, `ext-disconnected`) in the same 1 ms safety cycle. No sample received before the switch SHALL be used after it. The channel SHALL become valid only after a sample is accepted from a connection to the new endpoint. The output SHALL stay de-energised and the trip latched.

#### Scenario: Old samples ignored
- **WHEN** a switch to the simulator is applied while the old connection still delivers samples
- **THEN** those samples are not accepted for the cross-check, and the status shows the channel invalid until the first sample from 192.168.2.44 arrives

#### Scenario: New endpoint absent
- **WHEN** the board is switched to the real encoder and nothing answers at 192.168.3.10:5556
- **THEN** the channel stays invalid (`ext-disconnected`), a reconnect is tried every 1000 ms, the output stays de-energised, and an ack is refused with `ext-fault`

### Requirement: Acknowledge on the new source
After a switch, an ack SHALL clear the trip only when every check passes on the new source: the channel is valid and the cross-check distance is within the tolerance. Otherwise the ack SHALL be refused with the reason, as for any trip.

#### Scenario: Ack after switching
- **WHEN** the board was switched to the simulator, the simulator follows the azimuth, and the operator acks
- **THEN** the board runs and the output is energised

#### Scenario: Ack with a mismatched source
- **WHEN** the board was switched to a source whose yaw differs from the SSI angle by more than the tolerance, and the operator acks
- **THEN** the ack is refused with `discrepancy` and the output stays de-energised

### Requirement: Source reported
A switchable build SHALL set status v4 flag 0x20 and, while the simulator is selected, flag 0x40. Every STATUS line SHALL end with `ext_src=sim` or `ext_src=real`. Every switch and refusal SHALL be logged as one `EXTSRC` line with the requester's address. Other builds SHALL leave both flags clear and print no `ext_src`.

#### Scenario: Flags follow the switch
- **WHEN** a switchable build is switched from the real encoder to the simulator
- **THEN** the next status reply has flags 0x20 and 0x40 set, and the next STATUS line ends with `ext_src=sim`

#### Scenario: Normal build
- **WHEN** a build without `EXT_SWITCH=1` answers a status v4 request
- **THEN** flags 0x20 and 0x40 are clear and the STATUS lines carry no `ext_src`

### Requirement: Console source switch
In a switchable build, the console SHALL show a Simulator | Real encoder switch on the External encoder card, set from the board's flag 0x40. It SHALL be enabled only while the board is tripped and the bridge is not serial-only, and otherwise SHALL say why it is not. It SHALL show the result within 1 s, and a BENCH: simulator badge while the simulator is the source.

#### Scenario: Switch from the console
- **WHEN** the board is tripped and the operator picks Simulator
- **THEN** within 1 s the switch shows Simulator, the badge appears, and the events list shows the switch

#### Scenario: Running board
- **WHEN** the board is running
- **THEN** the switch is disabled with the text "Switch only while tripped", and no request is sent

#### Scenario: Hidden on a normal build
- **WHEN** the board does not report flag 0x20
- **THEN** no switch and no badge are shown

### Requirement: Bridge refuses on a normal build
`POST /api/ext-source` SHALL accept only `{"source": "sim"}` or `{"source": "real"}` and SHALL return 409 without sending anything when the bridge is serial-only, has no status yet, or the latest status lacks flag 0x20. Otherwise it SHALL return the board's result and source.

#### Scenario: Normal build
- **WHEN** the latest status has flag 0x20 clear and the console posts `{"source": "sim"}`
- **THEN** the bridge answers 409 and no XSET reaches the board

#### Scenario: Bad body
- **WHEN** the body is `{"source": "both"}`
- **THEN** the bridge answers 400 and sends nothing
