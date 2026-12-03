# Proposal

## Why

The board's functions will be validated, and then run in production, from a Windows PC. Today the only setup instructions assume the development Mac does everything: build, TFTP boot, serial console and operator tools. One of those tools, the serial console daemon `serialmon.py`, does not run on Windows at all. Without it there is no `ack` path that scripts can use, and the operator console's event list stays empty.

This change splits the roles:
- the Mac builds and releases;
- the Windows PC is the **operator station** that boots, validates and runs the board.

It makes the one Mac-only tool portable and writes a setup guide for each platform.

## What Changes

- **Two setup guides**, with the same sections in the same order, so a step can be compared across them:
  - `docs/setup-mac.md`: the development and release station. It covers building, commissioning the machine values in `core/config.h`, and producing a release. It can also act as the operator station for bench work.
  - `docs/setup-windows.md`: the operator station. It covers installing the tools, network and firewall setup, receiving and checking a release, the validation run, daily operation, rollback and troubleshooting. All commands are given for PowerShell or `cmd`, and no build toolchain is needed.
- **`tools/host/serialmon.py` runs on macOS and Windows:**
  - It finds the Raspberry Pi Debug Probe by its USB ID, so no device name is needed (`COMn` or `/dev/cu.usbmodem*`).
  - It accepts console lines typed into its own terminal, on both platforms, so the operator can type `ack` into the window that shows the log.
  - It keeps the named-pipe input (`../run/serial.in`) on macOS and Linux, so existing scripts keep working.
  - The log file and its format are unchanged, so `se_bridge.py` reads it the same way on both platforms.
- **Release handoff, as a documented procedure:**
  - the Mac produces a release folder: `k.img`, its SHA-256, the build ID, the git commit, and optional fault-injection images;
  - the Windows station checks the hash before installing the image into `tftpboot\`;
  - the previous image is kept for rollback.
- **Station validation checklist** in the Windows guide. Its board checks, such as the trip reasons and the `ack` rules, must pass on the Windows station before production use.
- `README.md` and `docs/bringup.md` point to the guides. `docs/bringup.md` stays the reference for wiring details, message formats and bring-up results.

**Effect on the safe state and fault reaction.** None. No firmware, U-Boot or protocol change.
- If the station is off, disconnected or has no `k.img`, the board stops at the `U-Boot>` prompt and the safety firmware never starts. The relay stays de-energised, held low by its external pull-down. The guides state this as the expected "station missing" behaviour.
- The serial monitor port adds no new way to send `ack`. Console input still comes only from the station itself: its own terminal, or a local named pipe on macOS and Linux. Nothing on the network can acknowledge a trip.
- Losing the serial monitor loses the log and the event list, never protection. This is unchanged.

## Capabilities

### New Capabilities
- `operator-station`: what the PC attached to the board must provide, and how it is checked. It covers:
  - TFTP boot service at the address fixed in U-Boot;
  - the serial console log and local console input, on macOS and Windows;
  - release integrity on install, and rollback;
  - the validation the station must pass before production use.

### Modified Capabilities
- None. `openspec/specs/` holds no archived capabilities yet.
- The `operator-console` requirement in `add-operator-console` speaks of "the serial console log written on the Mac". That log is now written by the serial monitor on whichever station runs it. The requirement's behaviour is unchanged, so this change adds no delta. When that change is archived, the wording should say "operator station".

## Out of Scope

- Booting the board from its own eMMC or SD card. U-Boot settings stay untouched, and the board keeps booting `k.img` over TFTP from `192.168.2.44`.
- Building firmware on Windows: no Windows toolchain, Circle build or `deploy.sh` port.
- Any firmware, protocol, limit or tolerance change, and resolving the placeholder values in `core/config.h`. The guides say where and how to commission them, but do not choose them.
- A network path for `ack`, or remote access to the station.
- A Windows service or installer for the tools. They run from a terminal.
- Linux as a documented station platform, beyond keeping the named pipe working.
- Securing the TFTP transfer. The key inside `k.img` stays an accepted residual risk. The guides require a dedicated, isolated cable on the boot link.

## Impact

- **tools/host/serialmon.py:** port detection by USB ID, terminal input, and the named pipe only where supported.
- **tests/tools/:** a host test for the serial monitor's input handling and log writing against a virtual serial port. Added to `make -C tests pytools`.
- **docs/:**
  - new `setup-mac.md` and `setup-windows.md`;
  - `bringup.md` links to them and its serial monitor commands are updated;
  - `README.md` links to them.
- **No change to** `core/`, `firmware/`, `scripts/` or the protocols.
- **Hardware for validation:** a second USB Ethernet adapter on the Windows PC (at `192.168.3.10`) if the simulator stands in for the external encoder.
- **Depends on:** none for the tools and guides. Steps that need the real encoder, such as the "while running" checks, are written as validation checks. They inherit the open on-board tasks of `add-ssi-position-limit-monitor`, `add-runtime-cross-tolerance` and `add-operator-console`.
