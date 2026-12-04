# Tasks

## 1. Portable serial monitor

- [x] 1.1 Find the port by USB ID in `tools/host/serialmon.py` (design D3.1):
  - with no `--port`, pick the first port matching the Debug Probe's VID/PID through `serial.tools.list_ports`;
  - `--port` still accepts a name, a path or a glob.

  Read the probe's VID/PID from `list_ports` on the Mac and record it in the code comment. Verify with:
  - a host unit test with stubbed port lists: probe found among other ports, absent, given explicitly as `COM7`, given as a glob;
  - on the Mac with no flags, the log shows `connected /dev/cu.usbmodem…` (manual hardware check).
- [x] 1.2 Add terminal input (design D3.2). Read lines from standard input only when it is a terminal and, on POSIX, the process is in the foreground. Send them with the existing pacing (1 character per 2 ms, then CR). Drop and log `dropped input, port not connected` while the port is down. Verify with:
  - a host unit test against a virtual serial port (pty pair, or pyserial's `loop://`): typed `ack` arrives as `ack\r` with at least 2 ms between bytes, and input while disconnected is dropped and logged;
  - a host test that starts the monitor detached with standard input redirected: it keeps logging and is not stopped.
- [x] 1.3 Create and read the named pipe only where `os.mkfifo` exists (design D3.3). Keep its behaviour unchanged on macOS. The monitor opens no socket. Verify with:
  - a host unit test with `mkfifo` patched out: the monitor starts and terminal input still works;
  - on the Mac, `echo ack > ../run/serial.in` still reaches the board as `console: ack requested` (on-target serial log check);
  - `lsof -p <pid> -i` shows no socket (manual check).
- [x] 1.4 Add the serial monitor tests to `make -C tests pytools`, and update the serial monitor commands in `docs/bringup.md` and `README.md`. Verify that `make -C tests pytools` passes on the Mac, and that each documented command runs as written (host test script).

## 2. Mac guide

- [x] 2.1 Write `docs/setup-mac.md` with the eleven sections of design D6. Sections 1–5 cover roles, prerequisites, layout, networks and wiring, and link to `docs/bringup.md` and `../docs/mac-cm5-connections.md` instead of copying them. Verify by following §2–§4 on the Mac from a fresh clone into a scratch folder, up to `make -C tests` and the fake board running with the operator console (manual check, notes kept in the PR).
- [x] 2.2 Write §6 Commissioning: which `core/config.h` values are placeholders, how each is measured (yaw sign and offset by `bringup.md` §7, tolerance by §7.1, limits and relay GPIO from the machine owner), and that `BUILD_ID` changes per release. Verify that an invalid `YAW_SIGN` fails the build (host test script). *Narrowed 2026-12-04 (agreed with the user): "`make -C tests` passes with the placeholder values changed" moved to a separate change, because tests hard-code the placeholder limits; §6 keeps a known-issue note until it lands.*
- [x] 2.3 Write §7 Release, the producing side of design D4: clean tree, `BUILD_ID`, `DEPLOY_DIR` build, `SHA256SUMS`, `COMMIT`, `RELEASE.txt`, optional fault images. Verify by producing a real release folder by following the section word for word, and checking that `shasum -c SHA256SUMS` passes (manual check).
- [x] 2.4 Write §8–§11 for the Mac: bench validation, bench operation, key rotation and new releases, troubleshooting. *Reopened: first written for TFTP autoboot.* Revise for eMMC boot (design D8–D10):
  - bench operation flashes with `flash.py --image ../tftpboot/k.img --build-id …` instead of power-cycling onto TFTP;
  - diagnostic images run from the prompt by hand (`tftp 0x80000 diag.img; bootcircle 0x80000`);
  - rollback is `flash.py --rollback`;
  - reverting the switch on a bench board (`emmc_switch.py --revert`);
  - troubleshooting adds each STOP that `flash.py` can print, and what to do.

  Verify by reading each command against the scripts and tools it names: every flag exists in `--help` (host test script, or a manual check listed in the PR).
- [x] 2.5 Add flashing for bench work to Mac §7 (after producing the release): stop the serial monitor, `flash.py --release "$REL"`, restart the monitor. Verify by following it word for word against the fake U-Boot from task 4.2 (host test script), and on the board in task 5.2.

## 3. Windows guide

- [ ] 3.1 Write `docs/setup-windows.md` §1–§4:
  - roles;
  - prerequisites: Python 3 from python.org, `py -m venv`, `pip install -r tools\requirements.txt`, two USB Ethernet adapters, the Debug Probe;
  - the `C:\cm5\` layout;
  - adapter IPs `192.168.2.44` and `192.168.3.10` with `netsh`;
  - firewall rules for UDP 69 (used only while flashing, limited to `192.168.2.48`), the Python program and TCP 5556;
  - power plan with sleep and USB selective suspend off.

  Verify on the Windows PC by following the sections word for word, until:
  - the TFTP self-test passes (`tftpd.py` with the Windows TFTP client, the check `flash.py` relies on while flashing);
  - `ipconfig` shows both addresses (manual check).
- [ ] 3.2 Write §5–§7 for Windows:
  - the wiring checklist;
  - commissioning: running `se_tol.py watch` and `frontend_check.py` and sending the values to the Mac;
  - receiving a release (design D4): copy the folder, check out `COMMIT`, `Get-FileHash` against `SHA256SUMS`, stop the serial monitor, `flash.py --release …`, power-cycle when asked, restart the monitor;
  - the one-time switch, for a board still on TFTP autoboot (design D9): flash first, then `emmc_switch.py --release …`, commit `docs/board/`;
  - copying the key once and restricting it with `icacls` (design D5).

  *Revised: the install was a `Move-Item` into `tftpboot\` for TFTP autoboot.* Verify on the Windows PC with the board:
  - a release from task 2.3 flashes, and the serial log shows its build ID;
  - a deliberately corrupted copy stops at the hash step, before the port is opened, and the next boot shows the old build ID (on-target serial log check).
- [ ] 3.3 Write §9 Daily operation for Windows:
  - check the addresses;
  - start `serialmon.py` (in its own window, where `ack` is typed) and `se_bridge.py`; no TFTP server;
  - power on, see the build ID and `TRIP power-up`, run the checks, type `ack`.

  Verify on the Windows PC with the board:
  - the serial monitor finds the probe without `--port`;
  - typing `ack` in its window logs `console: ack requested`;
  - the operator console shows the current boot's events (on-target serial log check).
- [ ] 3.4 Write §10–§11 for Windows:
  - flashing an update;
  - rollback with `flash.py --rollback`;
  - key update;
  - reverting the switch (`emmc_switch.py --revert`), and when that is appropriate;
  - troubleshooting: the Mac's table, plus the probe held by another program, a renamed adapter or lost IP, sleep, the firewall blocking TFTP data ports during a flash, each `flash.py` STOP, and "stops at `U-Boot>` at power-up" (no stored image: flash again).

  Verify the rollback on the board: `flash.py --rollback`, power-cycle when asked, the serial log shows the previous build ID and `TRIP power-up` (on-target serial log check).
- [ ] 3.5 Write §8 Validation: the checklist of design D7 (including V2a, V13 and V14) as a table with date, build ID, result and initials columns, and the procedure for each row. V8's method is filled in once agreed with the machine owner (design Open Questions). Verify by running every row on the Windows station with the encoder wired, and recording the results in the guide's example table. If the encoder is not yet available, V4–V9 are marked "needs the encoder", as in `docs/bringup.md` §8 (on-target serial log checks and manual hardware checks).

## 4. Boot from eMMC

- [x] 4.1 Read the board's U-Boot before writing anything (design Open Questions). At the `U-Boot>` prompt, over the serial FIFO on the Mac, run:
  - `printenv`;
  - `help fatwrite`, `help crc32`, `help mv` and `help rm`;
  - `mmc list`, `fatinfo mmc 0:1`, `fatls mmc 0:1` and `part list mmc 0`;
  - loads from the eMMC to `0x1000000` and `0x4000000`, then `crc32` of each.

  Update design D8–D10 where the board differs from the source. Verify: each item answered, with the serial log excerpt (manual hardware check).
  *Done 2026-12-04.* `circle_boot` had been redefined to TFTP, and `bootfs` is shared with other projects' files. This led to the dedicated `safety-encoder.*` files and an explicit `bootcmd` (design D8, D10). The Debug Probe is `0x2E8A:0x000C` (task 1.1).
- [x] 4.1b Finish the board checks that need the boot network and one scratch write (design Open Questions):
  - fix the boot link: the board reported `unable to connect` and `Rx: failed to receive: -5`, and the Mac's `en7` received 0 packets on 2026-12-04;
  - `tftp 0x1000000` of a random test file, with `crc32` equal to the Mac's;
  - `fatwrite` of `safety-encoder.test`, `mv` onto an existing name (does it refuse?), `mv` to a free name, then `rm`, and `fatls` showing it gone;
  - `fatls` before and after shows every other file unchanged.

  Verify with the serial log excerpt (manual hardware check). If `mv` overwrites or fails differently, update design D10 step 8.
  *Done 2026-12-04.* The cable had been in the IO board's `eth0`; moved to the Realtek adapter, the link came up at 1 Gbps. The TFTP CRC-32 matched. `mv` overwrites silently, so D10 step 8 now has no `rm` and checks return codes. The scratch files were removed, and `fatls` matches the earlier listing.
- [x] 4.2 Write a fake U-Boot for host tests, `tests/tools/fake_uboot.py`. It speaks over a pty pair or pyserial's `loop://`, with a folder standing in for `mmc 0:1`. It needs:
  - the countdown line and the prompt;
  - `tftp` as a real TFTP client against the station's server;
  - `crc32`, `fatload`, `fatwrite` and `fatls`;
  - `printenv`, `setenv` and `saveenv`;
  - `mv` (replaces an existing target silently) and `rm`, each returning 0 or 1 to `echo rc=$?` as on the board (task 4.1b);
  - `if fatload ...; then bootcircle ...; fi`, printing a banner with the build ID found in the image;
  - a folder pre-filled with other projects' files (`kernel_2712.img`, `k.img`, `u-boot.bin`).

  *As built:* an in-process stand-in for the serial port (pyserial's `read`/`write`) instead of a pty pair, so the same tests run on Windows.
  Fault injection: the transfer cut off, a corrupted byte in RAM, a `fatwrite` error, a wrong read-back, power lost mid-write, no countdown. It records every line it received. Verify with its own unit tests: each command against a known folder, each fault visible (host unit test).
- [x] 4.3 Write `tools/host/flash.py` (design D10, D11). Verify with host tests against the fake U-Boot:
  - a release flashes: the steps run in order, `safety-encoder.prev` holds the old image, and the banner's build ID is checked;
  - every file without the `safety-encoder.` prefix is unchanged, byte for byte;
  - a name without the prefix is refused before anything is sent;
  - an interrupted rename (only `.new`, or only `.prev`) is reported at start and completed;
  - a bad SHA-256 stops before the port or server opens;
  - a cut or corrupted transfer stops before `fatwrite`;
  - a read-back mismatch removes `safety-encoder.new`, leaves `safety-encoder.img` unchanged and does not boot;
  - no countdown within 60 s: no byte is sent;
  - port busy: exits before the TFTP server starts;
  - a first flash with no current image skips the backup;
  - the received-lines record never contains `ack`, `reset`, `setenv` or `saveenv`, and nothing before the countdown line;
  - the TFTP server refuses any other filename, and is closed when the script exits.

  Then on the board with the current release: the serial log shows the build ID and `TRIP power-up` after the flash (on-target serial log check).
- [x] 4.4 Add `flash.py --rollback`. Verify against the fake U-Boot: rollback swaps `.img` and `.prev` with read-back, a second rollback swaps them back, and it refuses with no `safety-encoder.prev` (host unit test). Then on the board: flash a second build ID, roll back, and the serial log shows the first one (on-target serial log check).
- [x] 4.5 Write `tools/host/emmc_switch.py` with `--revert` and `--check` (design D9). Verify against the fake U-Boot:
  - the "before" and "after" files differ in exactly `bootcmd` and `web_enable`;
  - a missing `fatwrite`, `crc32`, `mv` or `rm` stops before `setenv`;
  - `--check` reports a changed `bootcmd` and sends no `setenv`;
  - an image that doesn't match the release stops before `setenv`;
  - an extra changed setting is reported;
  - `--revert` restores both values from the "before" file;
  - `reset` is never sent;
  - no saved line contains `key`.

  Then on the board, **only after the board's other users (including the external encoder project) have agreed to the change of autoboot** (record who and when in the PR): run the switch, commit `docs/board/uboot-env-before.txt` and `uboot-env-after.txt`, unplug the boot cable, power-cycle, and the serial log shows the build ID and `TRIP power-up` with no TFTP request (on-target serial log check).
- [x] 4.6 Add the fake U-Boot, flash and switch tests to `make -C tests pytools`. Update `README.md` §2–§3 and `docs/bringup.md` (deploy, rollback and diagnostic image steps) from "copy `k.img` and power-cycle" to "flash", keeping that `deploy.sh` stages `../tftpboot/k.img`. Verify that `make -C tests pytools` passes, and that every relative link and documented command in the two files exists (host check script).

## 5. Links and final check

- [x] 5.1 Link both guides from `README.md` (a "Setting up a station" line under the layout table) and from `docs/bringup.md` (top paragraph). Verify that every relative link in the three files resolves to an existing file (host check script, or a manual check listed in the PR).
- [ ] 5.2 Final integration check:
  1. Build `k.img` on the Mac by following `setup-mac.md` §7.
  2. Flash it from the Windows station by following `setup-windows.md` §7.
  3. Stop the station's tools, unplug the boot cable, power-cycle the CM5, then restart the serial monitor.

  Verify over serial on the Windows station:
  - the first line shows the release's build ID, and no TFTP request was made;
  - `TRIP power-up` appears;
  - `ack` typed in the serial monitor's window is answered (accepted, or rejected with its reason);
  - `make -C tests` and `make -C tests pytools` still pass on the Mac

  (on-target serial log check).

## Workflow follow-up

- After this change lands, update the two places outside the change that still describe TFTP autoboot: `../docs/mac-cm5-connections.md` §5 and §7 (workspace, not this repo), and the "deployed as k.img over TFTP" line in `openspec/config.yaml`.
- When `add-operator-console` is archived, change "the serial console log written on the Mac" in its main spec to "on the operator station" (proposal, Modified Capabilities).
- Archive this change once the checklist (task 3.5) has a full set of results with the real encoder.
