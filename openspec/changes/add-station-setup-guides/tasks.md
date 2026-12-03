# Tasks

## 1. Portable serial monitor

- [ ] 1.1 Find the port by USB ID in `tools/host/serialmon.py` (design D3.1):
  - with no `--port`, pick the first port matching the Debug Probe's VID/PID through `serial.tools.list_ports`;
  - `--port` still accepts a name, a path or a glob.

  Read the probe's VID/PID from `list_ports` on the Mac and record it in the code comment. Verify with:
  - a host unit test with stubbed port lists: probe found among other ports, absent, given explicitly as `COM7`, given as a glob;
  - on the Mac with no flags, the log shows `connected /dev/cu.usbmodem…` (manual hardware check).
- [x] 1.2 Add terminal input (design D3.2). Read lines from standard input only when it is a terminal and, on POSIX, the process is in the foreground. Send them with the existing pacing (1 character per 2 ms, then CR). Drop and log `dropped input, port not connected` while the port is down. Verify with:
  - a host unit test against a virtual serial port (pty pair, or pyserial's `loop://`): typed `ack` arrives as `ack\r` with at least 2 ms between bytes, and input while disconnected is dropped and logged;
  - a host test that starts the monitor detached with standard input redirected: it keeps logging and is not stopped.
- [ ] 1.3 Create and read the named pipe only where `os.mkfifo` exists (design D3.3). Keep its behaviour unchanged on macOS. The monitor opens no socket. Verify with:
  - a host unit test with `mkfifo` patched out: the monitor starts and terminal input still works;
  - on the Mac, `echo ack > ../run/serial.in` still reaches the board as `console: ack requested` (on-target serial log check);
  - `lsof -p <pid> -i` shows no socket (manual check).
- [x] 1.4 Add the serial monitor tests to `make -C tests pytools`, and update the serial monitor commands in `docs/bringup.md` and `README.md`. Verify that `make -C tests pytools` passes on the Mac, and that each documented command runs as written (host test script).

## 2. Mac guide

- [x] 2.1 Write `docs/setup-mac.md` with the eleven sections of design D6. Sections 1–5 cover roles, prerequisites, layout, networks and wiring, and link to `docs/bringup.md` and `../docs/mac-cm5-connections.md` instead of copying them. Verify by following §2–§4 on the Mac from a fresh clone into a scratch folder, up to `make -C tests` and the fake board running with the operator console (manual check, notes kept in the PR).
- [ ] 2.2 Write §6 Commissioning: which `core/config.h` values are placeholders, how each is measured (yaw sign and offset by `bringup.md` §7, tolerance by §7.1, limits and relay GPIO from the machine owner), and that `BUILD_ID` changes per release. Verify by building with the placeholder values changed in a scratch branch: `make -C tests` passes, and an invalid `YAW_SIGN` fails the build (host test script).
- [x] 2.3 Write §7 Release, the producing side of design D4: clean tree, `BUILD_ID`, `DEPLOY_DIR` build, `SHA256SUMS`, `COMMIT`, `RELEASE.txt`, optional fault images. Verify by producing a real release folder by following the section word for word, and checking that `shasum -c SHA256SUMS` passes (manual check).
- [x] 2.4 Write §8–§11 for the Mac: bench validation, bench operation, key rotation and new releases, troubleshooting. Verify by reading each command against the scripts and tools it names: every flag exists in `--help` (host test script, or a manual check listed in the PR).

## 3. Windows guide

- [ ] 3.1 Write `docs/setup-windows.md` §1–§4:
  - roles;
  - prerequisites: Python 3 from python.org, `py -m venv`, `pip install -r tools\requirements.txt`, two USB Ethernet adapters, the Debug Probe;
  - the `C:\cm5\` layout;
  - adapter IPs `192.168.2.44` and `192.168.3.10` with `netsh`;
  - firewall rules for UDP 69, the Python program and TCP 5556;
  - power plan with sleep and USB selective suspend off.

  Verify on the Windows PC by following the sections word for word, until:
  - the TFTP self-test passes;
  - `ipconfig` shows both addresses (manual check).
- [ ] 3.2 Write §5–§7 for Windows:
  - the wiring checklist;
  - commissioning: running `se_tol.py watch` and `frontend_check.py` and sending the values to the Mac;
  - receiving a release (design D4): copy the folder, check out `COMMIT`, `Get-FileHash` against `SHA256SUMS`, `test.img` check, `k.img.prev`, then `Move-Item`;
  - copying the key once and restricting it with `icacls` (design D5).

  Verify on the Windows PC:
  - a release from task 2.3 installs;
  - a deliberately corrupted copy stops at the hash step and leaves `k.img` unchanged (manual check).
- [ ] 3.3 Write §9 Daily operation for Windows:
  - check the addresses;
  - start `tftpd.py`, `serialmon.py` (in its own window, where `ack` is typed) and `se_bridge.py`;
  - power on, see `TRIP power-up`, run the checks, type `ack`.

  Verify on the Windows PC with the board:
  - the serial monitor finds the probe without `--port`;
  - typing `ack` in its window logs `console: ack requested`;
  - the operator console shows the current boot's events (on-target serial log check).
- [ ] 3.4 Write §10–§11 for Windows: update, rollback to `k.img.prev`, key update, and troubleshooting. Troubleshooting covers the Mac's table plus the probe held by another program, a renamed adapter or lost IP, sleep, and the firewall blocking TFTP data ports. Verify the rollback on the board: restore `k.img.prev`, power-cycle, the serial log shows the previous build ID and `TRIP power-up` (on-target serial log check).
- [ ] 3.5 Write §8 Validation: the checklist of design D7 as a table with date, build ID, result and initials columns, and the procedure for each row. V8's method is filled in once agreed with the machine owner (design Open Questions). Verify by running every row on the Windows station with the encoder wired, and recording the results in the guide's example table. If the encoder is not yet available, V4–V9 are marked "needs the encoder", as in `docs/bringup.md` §8 (on-target serial log checks and manual hardware checks).

## 4. Links and final check

- [x] 4.1 Link both guides from `README.md` (a "Setting up a station" line under the layout table) and from `docs/bringup.md` (top paragraph). Verify that every relative link in the three files resolves to an existing file (host check script, or a manual check listed in the PR).
- [ ] 4.2 Final integration check:
  1. Build `k.img` on the Mac by following `setup-mac.md` §7.
  2. Install it on the Windows station by following `setup-windows.md` §7.
  3. Power-cycle the CM5.

  Verify over serial on the Windows station:
  - the first line shows the release's build ID;
  - `TRIP power-up` appears;
  - `ack` typed in the serial monitor's window is answered (accepted, or rejected with its reason);
  - `make -C tests` and `make -C tests pytools` still pass on the Mac

  (on-target serial log check).

## Workflow follow-up

- When `add-operator-console` is archived, change "the serial console log written on the Mac" in its main spec to "on the operator station" (proposal, Modified Capabilities).
- Archive this change once the checklist (task 3.5) has a full set of results with the real encoder.
