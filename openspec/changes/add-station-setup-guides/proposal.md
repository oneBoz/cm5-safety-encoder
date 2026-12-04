# Proposal

## Why

The board's functions will be validated, and then run in production, from a Windows PC. Today the only setup instructions assume the development Mac does everything: build, TFTP boot, serial console and operator tools. One of those tools, the serial console daemon `serialmon.py`, does not run on Windows at all. Without it there is no `ack` path that scripts can use, and the operator console's event list stays empty.

The board also cannot start without a station: U-Boot fetches `k.img` over TFTP from `192.168.2.44` at every power-up. Whatever file that station serves is what runs, and the tolerance key inside `k.img` crosses the cable at every boot. For production, the board should boot its own stored image, and the station should change that image only through a checked, deliberate update.

This change:
- splits the roles: the Mac builds and releases; the Windows PC is the **operator station** that flashes, validates and runs the board;
- makes the board boot from its own eMMC, with a verified flash procedure and rollback;
- makes the one Mac-only tool portable, and writes a setup guide for each platform.

## What Changes

- **The board boots from its eMMC.** U-Boot's boot command loads this project's own file, `safety-encoder.img`, from the eMMC's FAT partition (`mmc 0:1`) and starts it with `bootcircle`. The web loader's `test.img` check is turned off as well, so nothing on the boot cable decides what runs at power-up.
  - **The board is shared with other projects** (among them the external encoder's), and so is its boot partition. This project writes only `safety-encoder.*` files and changes only `bootcmd` and `web_enable`. It depends on no shared U-Boot variable: on this board `circle_boot` had already been redefined by someone else. The switch is made only after agreement with the board's other users, because it changes how the board autoboots for them too.
  - **One-time switch, from the repo** (`tools/host/emmc_switch.py`). It records `printenv` before and after under `docs/board/`. It changes exactly two settings, `bootcmd` and `web_enable`, and can revert them from the recorded "before" file. This is the one deliberate exception to "U-Boot settings are never changed". The board is still configured only from the repo.
  - **Verified flash** (`tools/host/flash.py`) on macOS and Windows:
    - it checks the release's SHA-256;
    - it catches the U-Boot countdown after the operator power-cycles the board;
    - it serves the image over TFTP only for the length of the flash;
    - it loads the image into RAM away from the run address and checks its CRC-32;
    - it writes the new image as `safety-encoder.new` and reads it back, and only then renames it to `safety-encoder.img`, keeping the old one as `safety-encoder.prev`;
    - it boots the image and confirms the release's build ID on the serial console.

    Any mismatch before the rename stops the flash with `safety-encoder.img` untouched. `flash.py --rollback` swaps `.img` and `.prev`.
  - `circle_boot_tftp` stays in U-Boot's settings, so a developer can still stop at the prompt and run a diagnostic image over TFTP by hand. Autoboot never does.
- **Two setup guides**, with the same sections in the same order, so a step can be compared across them:
  - `docs/setup-mac.md`: the development and release station. It covers building, commissioning the machine values in `core/config.h`, producing a release, and flashing for bench work.
  - `docs/setup-windows.md`: the operator station. It covers installing the tools, network and firewall setup, receiving, checking and flashing a release, the validation run, daily operation, rollback and troubleshooting. All commands are given for PowerShell, and no build toolchain is needed.
- **`tools/host/serialmon.py` runs on macOS and Windows:**
  - It finds the Raspberry Pi Debug Probe by its USB ID, so no device name is needed (`COMn` or `/dev/cu.usbmodem*`).
  - It accepts console lines typed into its own terminal, on both platforms, so the operator can type `ack` into the window that shows the log.
  - It keeps the named-pipe input (`../run/serial.in`) on macOS and Linux, so existing scripts keep working.
  - The log file and its format are unchanged, so `se_bridge.py` reads it the same way on both platforms. The flash and switch scripts append to the same log while they own the port.
- **Release handoff:**
  - the Mac produces a release folder: `k.img`, its SHA-256, the build ID, the git commit, and optional fault-injection images;
  - the Windows station checks the hash, then flashes the image;
  - the previous image is kept on the eMMC for rollback.
- **Station validation checklist** in the Windows guide. Its board checks must pass on the Windows station before production use. They include the trip reasons, the `ack` rules, booting without a station, and a flash followed by a rollback.
- `README.md` and `docs/bringup.md` point to the guides, and their "copy `k.img` and power-cycle" steps become "flash". `docs/bringup.md` stays the reference for wiring details, message formats and bring-up results.

**Effect on the safe state and fault reaction.**
- **No firmware or protocol change.** The board still starts tripped (`power-up`). Its relay is energised only after `ack` arrives on the serial console, and only the station can send that.
- **Without a station**, the board now boots the safety firmware from eMMC instead of stopping at `U-Boot>`. It stays tripped with the relay de-energised: nothing can acknowledge it. The guides describe this as the new "station missing" behaviour.
- **A missing or unreadable image on the eMMC:** the boot command's `fatload` fails, the board stops at `U-Boot>`, and the relay stays de-energised by its external pull-down.
- **An image that panics or hangs:** the existing watchdog resets the board into U-Boot, which boots the same image again. The relay stays de-energised throughout. The repair is `flash.py --rollback`.
- **Power lost during a flash:** at worst, between the two renames, there is no `safety-encoder.img`, or the FAT is damaged. Either fails as described above, with the relay de-energised. The repair is to flash again from the prompt, which first finishes or undoes the interrupted renames. If U-Boot itself no longer starts, the recovery needs USB boot mode, which is out of scope.
- **A stale image** (the board was never flashed with the latest release) is detectable: the build ID is shown on the first serial line and checked in validation row V1.
- **The flash and switch scripts never send `ack`, `reset`, or any command outside their fixed list.** Only the switch script sends `setenv` and `saveenv`, and only for the two settings it names. The serial monitor adds no new way to send `ack`. Nothing on the network can acknowledge a trip.
- Losing the serial monitor loses the log and the event list, never protection. This is unchanged.

## Capabilities

### New Capabilities
- `operator-station`: what the PC attached to the board must provide, and how it is checked. It covers:
  - the board booting its own stored image, and the one-time switch that sets this up;
  - the verified flash and rollback;
  - the serial console log and local console input, on macOS and Windows;
  - release integrity;
  - the validation the station must pass before production use.

### Modified Capabilities
- None. `openspec/specs/` holds no archived capabilities yet.
- The `operator-console` requirement in `add-operator-console` speaks of "the serial console log written on the Mac". That log is now written by the serial monitor on whichever station runs it. The requirement's behaviour is unchanged, so this change adds no delta. When that change is archived, the wording should say "operator station".

## Out of Scope

- **Changing the U-Boot binary**, `config.txt` or the EEPROM boot order. Only two U-Boot settings change (`bootcmd`, `web_enable`).
- **Arranging the board between projects** (for example a boot menu or one board per project). This change only records the agreement it needs.
- **Checking the stored image's integrity at every boot** (a CRC or signature check in U-Boot before `bootcircle`). The flash verifies the image when it is written, and the build ID is checked in validation.
- **Recovering a board whose U-Boot no longer starts**, for example with USB boot mode (`rpiboot`).
- **Running without a station**: a local acknowledge input, such as a physical button. `ack` stays serial-only.
- Building firmware on Windows: no Windows toolchain, Circle build or `deploy.sh` port.
- Any firmware, protocol, limit or tolerance change, and resolving the placeholder values in `core/config.h`. The guides say where and how to commission them, but do not choose them. Making the tests independent of the placeholder limits (so `make -C tests` passes with commissioned values) is a separate follow-up change.
- A network path for `ack`, or remote access to the station.
- A Windows service or installer for the tools. They run from a terminal.
- Linux as a documented station platform, beyond keeping the named pipe working.
- **Securing the key at rest on the board.** Anyone with physical access to the eMMC can read `safety-encoder.img`, and with it the key. The board is shared, so this includes the other projects' users. This replaces today's exposure on the cable at every boot. The image now crosses the cable only during a flash.

## Impact

- **New tools in `tools/host/`:** `flash.py` (flash and rollback) and `emmc_switch.py` (one-time switch, revert, and a read-only check). Both reuse the serial monitor's port handling and log writing, and the existing TFTP server.
- **tools/host/serialmon.py:** port detection by USB ID, terminal input, and the named pipe only where supported.
- **tests/tools/:**
  - a host test for the serial monitor's input handling and log writing against a virtual serial port;
  - a fake U-Boot (prompt, countdown, `tftp`, `crc32`, `fatload`, `fatwrite`, `setenv`/`saveenv`, with fault injection) for the flash and switch scripts;
  - all of these added to `make -C tests pytools`.
- **docs/:**
  - new `setup-mac.md` and `setup-windows.md`;
  - new `docs/board/`, holding U-Boot's settings before and after the switch;
  - `bringup.md` links to the guides, and its serial monitor, deploy and rollback steps are updated;
  - `README.md` links to the guides and its "Run on the board" steps are updated.
- **The board:** `bootcmd` and `web_enable` change once, by `emmc_switch.py`. `safety-encoder.img` and `safety-encoder.prev` are written on the eMMC's first FAT partition, next to the other projects' files, which are left untouched.
- **The other projects on the board:** after the switch, autoboot no longer fetches `k.img` over TFTP or runs the web loader. They can still use the prompt by hand, or the switch can be reverted. Agreed with them before the switch.
- **No change to** `core/`, `firmware/`, `scripts/` or the protocols. `deploy.sh` still writes `../tftpboot/k.img`. That file is now a staged image to flash, not what boots.
- **Outside this repo (follow-up):**
  - `../docs/mac-cm5-connections.md` §5 and §7 describe TFTP autoboot;
  - `openspec/config.yaml` says the image is "deployed as k.img over TFTP".

  Both need a one-line update after this change lands. Workflow configuration is not edited as part of this change.
- **Hardware for validation:** a second USB Ethernet adapter on the Windows PC (at `192.168.3.10`) if the simulator stands in for the external encoder.
- **Depends on:** none for the tools and guides. Steps that need the real encoder, such as the "while running" checks, are written as validation checks. They inherit the open on-board tasks of `add-ssi-position-limit-monitor`, `add-runtime-cross-tolerance` and `add-operator-console`.
