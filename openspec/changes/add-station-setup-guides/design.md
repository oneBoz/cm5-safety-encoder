# Design

## Context

See proposal.md for the motivation; the requirements are in `specs/operator-station/spec.md`.

What exists and constrains the approach:
- **U-Boot today** (read from the board's serial log and `../uboot`):
  - It runs a build of the `../uboot` branch (`29ac9eb0`, dirty) from the eMMC's first FAT partition, and loads its settings from `uboot.env` on that same partition ("Loading Environment from FAT... OK").
  - Its network settings are `serverip=192.168.2.44`, `ipaddr=192.168.2.48` and `netdev=eth1` (the CM5's USB Ethernet adapter).
  - The saved `bootcmd` is `run circle_boot_tftp`, which fetches `k.img` over TFTP. Before that, a preboot web loader asks `192.168.2.44` for `test.img`.
  - U-Boot's built-in default (`rpi5_circle_net_defconfig`, `include/configs/rpi.h`) is `bootcmd=run circle_boot`, where `circle_boot` loads `kernel_2712.img` from `mmc 0:1`. **On this board that is no longer true**: the saved `circle_boot` was redefined to the TFTP loader. The eMMC loader survives as `circle_load` (read on 2026-12-04, task 4.1).
  - Its settings were treated as fixed until this change. This change alters exactly two of them, once (D9).
- **The board is shared with other projects**, among them the external encoder's. Its eMMC (`mmc 0`, 29 GiB) has a 512 MiB FAT32 boot partition (`0:1`, `bootfs`) and a Raspberry Pi OS root partition. Read on 2026-12-04, `bootfs` holds:
  - the Pi firmware, `u-boot.bin` and `uboot.env`;
  - a `config.txt` whose `[pi5]` section loads `u-boot.bin`;
  - files that belong to other projects: a 1.1 MB `kernel_2712.img` and a 737 KB `k.img` that match no image from this repo, `soem1.img`, `doom/` and `yolov9-qat.zip`.

  The board's U-Boot has `fatwrite`, `crc32`, `mv`, `rm` and `mkdir`, but no `cat` or `hash`. Loads at `0x1000000` and `0x4000000` work.
- **That cable also carries the frontend network** (board `192.168.2.49`, UDP 5002). The station that flashes the board is therefore also the one that polls it and changes its tolerance.
- **A healthy running firmware cannot be restarted remotely**, and U-Boot `reset` hangs this board. Reaching the `U-Boot>` prompt needs a power cycle by the operator, then a key within the 3 s countdown.
- **`ack` reaches the board only through the debug UART** (uart10, 115200 8N1, through the Raspberry Pi Debug Probe).
- **The Mac-side tools** (`tools/`, `tools/host/`) use only the standard library plus `pyserial` and `pyzmq`. Their default paths are relative to the repo (`../run/serial.log`, `../tftpboot`, `secrets/tol_key.bin`).
- **`tools/host/serialmon.py` is the only tool that cannot run on Windows.** It calls `os.mkfifo` for its input, and its default port is the glob `/dev/cu.usbmodem*`.
- **`se_bridge.py` builds its event list from the serial monitor's log** (spec `operator-console`, "Event list from the serial console log"). Without a working monitor on Windows, the operator console loses its events.
- **The existing documentation is Mac-only:**
  - `docs/bringup.md` (wiring, formats, results);
  - `../docs/mac-cm5-connections.md` in the workspace (Windows notes, but not a procedure);
  - `README.md` (Mac quick start).

## Goals / Non-Goals

**Goals:**
- The board boots its own stored image without any station. Only a deliberate, verified flash changes that image.
- The Windows station needs only:
  - Python 3, `pyserial`, and `pyzmq` (for validation only);
  - a checkout of the repo at the release commit;
  - the release folder;
  - the key.
- The Mac and Windows guides can be read side by side: same section numbers and titles, with each platform's commands in its own guide.
- On the Mac, the serial monitor behaves exactly as before for anything that already uses it, such as `echo ... > ../run/serial.in` and running it in the background with `&`.

**Non-Goals:**
- Scripted, non-interactive console input on Windows. The operator types into the monitor's window.
- Automating the release build with a new script. Producing a release stays a short documented procedure (D4). Flashing is scripted, because it drives U-Boot over serial (D10).
- Writing new reference material. Wiring tables, message formats and calibration theory stay in `docs/bringup.md`, and the guides link to them.

## Decisions

### D1. The Mac builds, the Windows PC runs

The Mac keeps the whole build chain: `deploy.sh`, Circle and the toolchain. The Windows station never builds.

*Alternative considered:* building on Windows (Git Bash or WSL plus the Windows-hosted toolchain). Rejected, for four reasons:
- it doubles the build environments to keep in step;
- `deploy.sh` and the Makefiles are POSIX shell;
- the workspace path issues are already documented;
- WSL 2 cannot serve TFTP to the board (needed while flashing) from behind its NAT.

Validation on Windows tests the release the Mac produced, which is what production will run.

### D2. The station uses the same folder layout as the Mac

The station uses the same sibling layout as the Mac, at a path without spaces:

```
C:\cm5\
  safety-encoder\    git checkout (or zip export) at the release commit
  run\               serial.log, written by serialmon.py, flash.py and emmc_switch.py
  releases\          one folder per received release (flash.py reads k.img from here)
```

With this layout every tool's default path works unchanged, so the Windows guide passes no path flags apart from the release folder given to `flash.py`. The station keeps no `tftpboot\`: the installed image lives on the board (D8), and `flash.py` serves only the image being flashed (D10). On the Mac, `../tftpboot/` stays for development: `deploy.sh` stages `k.img` there, and diagnostic images are served from it by hand. The checkout is pinned to the release's commit, so `se_protocol.py`, `se_bridge.py` and the firmware's status version always match.

*Alternative considered:* a trimmed "station bundle" without the repo. Rejected. It would be a second packaging format to keep correct, and the tools resolve the key and the log relative to the repo anyway.

### D3. The serial monitor becomes portable

`serialmon.py` changes in three ways. The log writing is unchanged: the file is opened in binary append mode, and bytes go in exactly as received.

1. **Finding the port.** With no `--port`, the monitor uses `serial.tools.list_ports` and picks the first port whose USB vendor/product ID is the Raspberry Pi Debug Probe's (VID `0x2E8A`; the PID is checked on the hardware in task 1.1). This works on macOS and Windows without device names. `--port` still accepts a device name (`COM7`), a path, or a glob, as before.
2. **Terminal input.** A thread reads lines from the monitor's own standard input and sends them with the existing pacing: one character per 2 ms, then CR. It runs only when standard input is an interactive terminal, and on POSIX only when the process is the terminal's foreground process. Started as `serialmon.py &` on the Mac, it therefore never reads the terminal. Without that check, a background job reading the terminal would be stopped by the system (SIGTTIN).
3. **The named pipe.** `run/serial.in` is created and read only where `os.mkfifo` exists, that is on macOS and Linux. Windows has no named pipe input.

Alternatives considered for Windows input:
- **A loopback TCP port.** Rejected. It adds a listening socket that any local process can use to send `ack`, and the spec requires the monitor to open none.
- **Windows named pipes.** Rejected. They need `pywin32`, an extra dependency for one feature.
- **An "inbox" file the monitor polls.** Rejected. Its races (partial writes, a line sent twice) are a poor fit for the one input that clears trips.

### D4. Producing a release is documented, flashing it is scripted

**On the Mac:**

```sh
# 1. Set BUILD_ID in core/config.h (8 characters, new per release), commit
#    (the tree must be clean so the commit identifies the build).
# 2. Build into a release folder.
REL=../releases/SE-0.2.0
mkdir -p "$REL" && DEPLOY_DIR="$REL" scripts/deploy.sh
# 3. Write the checksum file and the release notes.
(cd "$REL" && shasum -a 256 k.img > SHA256SUMS)
git rev-parse HEAD > "$REL/COMMIT"
# RELEASE.txt: BUILD_ID, date, commit, the commissioned config.h values
```

Fault-injection images (`FAULT=hang-core0`, `FAULT=hang-core1`) can be added to the same folder as `fault-hang-core0.img` and `fault-hang-core1.img`, with their hashes in `SHA256SUMS`. They are never named `k.img`.

**On Windows** (PowerShell):
1. Copy the folder to `C:\cm5\releases\`.
2. Check out `COMMIT` in `safety-encoder\`.
3. Compare `Get-FileHash k.img -Algorithm SHA256` with `SHA256SUMS`. Stop if they differ.
4. Stop the serial monitor, then run `flash.py --release C:\cm5\releases\SE-0.2.0` (D10). It checks the hash again itself, reads the build ID from `RELEASE.txt`, and tells the operator when to power-cycle.
5. Restart the serial monitor.

The guide gives these as a copy-and-paste block, each step with its expected output.

*Alternative considered:* `scripts/release.sh` on the Mac. Deferred. With releases expected to be rare, a clear procedure costs less than another script to test. Flashing is different: typing `tftp`, `crc32` and `fatwrite` by hand within a few seconds of a countdown, and comparing CRCs by eye, is error-prone in exactly the step that decides what the safety board runs.

### D5. The key moves once, by hand

`secrets/tol_key.bin` goes to `C:\cm5\safety-encoder\secrets\` on removable media, never by email, chat or cloud storage. Access to it is restricted to the operator account with `icacls`.

A key rotation means a new release, flashed, plus copying the new key at the same time. Old tools stop working until both are in place. Releases do not carry the key as a file, but it is inside `k.img`, so the release folder is still sensitive (residual risk, `docs/bringup.md` 4.1). With eMMC boot the key also rests on the board, and crosses the cable only during a flash.

### D6. The two guides share their section structure

| § | Section | Mac (`setup-mac.md`) | Windows (`setup-windows.md`) |
|---|---|---|---|
| 1 | Roles and overview | development + release, bench station | operator station: validation + production |
| 2 | Prerequisites | toolchain, Circle, Python, venv | Python, venv, adapters, Debug Probe |
| 3 | Folder layout | `CM5/` siblings | `C:\cm5\` (D2) |
| 4 | Networks and firewall | `networksetup` | `netsh`/Settings, firewall rules (UDP 69 + Python program, used while flashing; TCP 5556) |
| 5 | Wiring | link to `bringup.md` §1, checklist | same checklist |
| 6 | Commissioning | measure, write `config.h`, rebuild | run the measuring tools, send the values to the Mac |
| 7 | Release | produce (D4); flash for bench work (D10) | receive, verify, flash (D4, D10); one-time switch (D9) |
| 8 | Validation | bench run | **the checklist (D7)**, recorded per release |
| 9 | Daily operation | bench use | power-up, `TRIP power-up`, checks, `ack`, operator console (no TFTP server) |
| 10 | Maintenance | rotate key, new release | flash an update, `flash.py --rollback`, key update, reverting the switch |
| 11 | Troubleshooting | from `mac-cm5-connections.md` §11 | the same plus Windows-specific causes |

A section that doesn't apply to a platform stays in place with one line saying so, so the numbers stay aligned.

### D7. Validation checklist

Each row records the date, build ID, result and who did it. It is run on the Windows station with the release being validated.

| # | Check | Expected |
|---|---|---|
| V1 | Power-up | no TFTP request; the first serial line shows the release's build ID; `TRIP power-up`; relay off (meter); `emmc_switch.py --check` reports no difference |
| V2 | Station missing | boot cable unplugged and serial monitor stopped, power-cycle: the board boots from eMMC; when the monitor is restarted the log shows `TRIP power-up`; relay off (meter) throughout |
| V2a | Cable cannot redirect the boot | station serves `k.img` and `test.img` on the boot cable, power-cycle: no TFTP request for either, the build ID is the flashed one |
| V3 | `ack` refused | external encoder stopped, `ack` gives `ack rejected: ext-fault`, relay off |
| V4 | `ack` accepted | all healthy: `ack` runs, relay on (meter), console banner says Running |
| V5 | Encoder unplugged | `encoder-fault`, relay off |
| V6 | External encoder stopped | `ext-fault` (`ext-timeout`), relay off |
| V7 | Discrepancy | simulator `offset 0.5`, or real encoder misaligned: `discrepancy` after about 20 ms, relay off |
| V8 | Travel limits | position past `LIMIT_MAX` / below `LIMIT_MIN` gives `over-limit` / `under-limit` (method: Open Questions) |
| V9 | Tolerance rules | tightening while running is applied; loosening while running is refused (`running`); loosening while tripped is applied but stays tripped |
| V10 | Operator console | events of the current boot shown; board power off gives "Board not responding" within 1.5 s |
| V11 | Serial monitor stopped | event list says not updating within 10 s; the board keeps protecting |
| V12 | Watchdog (optional) | `fault-hang-core1.img` from the U-Boot prompt (`tftp`, then `bootcircle`, by hand): reset within 1 s, relay off throughout; the board then autoboots the flashed image from eMMC |
| V13 | Flash and rollback | flash the release, then `flash.py --rollback`: the previous build ID boots, `TRIP power-up`; flash the release again: its build ID boots |
| V14 | Interrupted transfer | boot cable unplugged when `flash.py` reaches its TFTP step (unplugged before starting: the transfer takes under a second, measured 2026-12-04): the flash stops with the step named, `safety-encoder.img` is unchanged (the next boot shows the old build ID), relay off throughout |

V12 needs the operator to stop autoboot by typing a key into the serial monitor within 3 s. The terminal input from D3 makes that possible on Windows.

### D8. The board boots only from its eMMC, from this project's own file

`bootcmd` becomes an explicit command that names this project's file:

```
if fatload mmc 0:1 0x80000 safety-encoder.img; then bootcircle 0x80000; fi
```

The web loader is turned off (`web_enable=0`), so no file on the boot cable can change what runs at power-up. If the file is missing or unreadable, the `if` fails, U-Boot stops at its prompt, and the relay stays de-energised.

Every file this project writes on `bootfs` starts with `safety-encoder.`:
- `safety-encoder.img`, the image that boots;
- `safety-encoder.prev`, the rollback copy;
- `safety-encoder.new`, used only during a flash.

No other file on the partition is written, renamed or removed. This includes `kernel_2712.img`, `k.img` and `u-boot.bin`. No other U-Boot setting changes: `circle_boot`, `circle_load` and `circle_kernel` stay as other projects left them.

*Alternative considered:* `bootcmd=run circle_boot`, U-Boot's built-in default. Rejected after reading the board: its `circle_boot` is the TFTP loader. Reusing `circle_load` would boot `kernel_2712.img`, which belongs to another project. Both choices also depend on variables that other projects may redefine.

*Alternative considered:* TFTP first, eMMC as fallback (`if tftp ... dev.img; then bootcircle ...; else <eMMC>; fi`). Rejected. It keeps development fast, but any host on the boot cable that serves the file decides what the safety board runs. Development keeps a manual path instead: stop at the prompt and run `circle_boot_tftp`, or a `tftp` + `bootcircle` by hand, as for diagnostic images today. Autoboot never fetches from the network.

*Alternative considered:* skipping U-Boot, with `config.txt` pointing the Pi firmware at our image. Rejected. It loses the prompt that flashing, diagnostics and recovery all rely on, and `config.txt` is shared with the other projects.

**Effect on the other projects.** The switch changes how this shared board autoboots for everyone. Afterwards it no longer fetches `k.img` over TFTP and no longer runs the web loader. Another project can still:
- stop at the prompt and run `circle_boot_tftp` or its own commands by hand;
- run `emmc_switch.py --revert`.

The switch is therefore made only after agreement with the board's other users (task 4.5), and the guides say so. If another project later changes `bootcmd`, `emmc_switch.py --check` and validation V1 detect it (D9).

### D9. The one-time switch is a script that records the board's settings

`tools/host/emmc_switch.py`, with the serial monitor stopped:
1. Catches the countdown after a power cycle (as in D10), then runs `printenv` and saves the output as `docs/board/uboot-env-before.txt`.
2. Refuses to continue, changing nothing, unless all of these hold:
   - `fatwrite`, `crc32`, `mv` and `rm` are available (`help`);
   - `safety-encoder.img` is on `mmc 0:1` and its CRC-32 matches a release given with `--release`, so the switch only happens after a verified flash.
3. Puts `filesize` and `fileaddr` back to their recorded values. U-Boot sets them on every load, including step 2's image check, and they are already in the board's saved settings, so `saveenv` would otherwise store new values. Then sends `setenv bootcmd 'if fatload mmc 0:1 0x80000 safety-encoder.img; then bootcircle 0x80000; fi'`, `setenv web_enable 0` and `saveenv`.
4. Runs `printenv` again into `docs/board/uboot-env-after.txt`. The two files must differ in exactly `bootcmd` and `web_enable`. Otherwise the script reports a failure.
5. Asks the operator to power-cycle (never `reset`). Then it checks that the board boots without the prompt being caught and logs the release's build ID.

The script has two other modes:
- `--revert` restores both values from `uboot-env-before.txt` in the same way.
- `--check` is read-only. It catches the prompt, runs `printenv`, and reports any difference in `bootcmd` or `web_enable` from `uboot-env-after.txt`. Other projects share the board and may change its settings, so this is part of validation (V1) and of troubleshooting.

The two text files are committed, so the board's settings are recorded in the repo. They contain no secret: MAC addresses, IPs, the board serial and boot commands only. The script still checks that no line contains `key`.

*Alternative considered:* a documented list of commands to type at the prompt. Rejected for the same reason as hand flashing (D4): the before/after record and the "exactly two settings changed" check are what make this an auditable exception to "never configure the board by hand".

### D10. Flashing: verify the new file before it replaces the old one

`tools/host/flash.py --release <folder>` (or `--image <file> --build-id <id>` on the Mac for bench work). It runs on macOS and Windows, with the serial monitor stopped. It works the same before and after the switch, because it drives U-Boot from the prompt and boots the image with an explicit command:

```
station (flash.py)                                     U-Boot on the CM5
1. SHA-256 of k.img == SHA256SUMS, or STOP
   CRC-32 and size of k.img computed
2. serve ONLY this file over TFTP, as
   flash-<first 8 hex of sha256>.img, at 192.168.2.44
3. "Power-cycle the board now"
   wait for "Hit any key to stop autoboot", send one space  ->  U-Boot> prompt
4. fatls mmc 0:1                                        -> which safety-encoder.* files exist
5. tftp 0x1000000 flash-xxxxxxxx.img                    -> new image into RAM
   "Bytes transferred" == size; crc32 0x1000000 ${filesize} == CRC, or STOP
6. fatwrite mmc 0:1 0x1000000 safety-encoder.new ${filesize}
7. fatload mmc 0:1 0x4000000 safety-encoder.new         -> read back from eMMC
   crc32 0x4000000 ${filesize} == CRC, or rm safety-encoder.new and STOP
8. mv mmc 0:1 safety-encoder.img safety-encoder.prev    (if present; replaces the old .prev)
   mv mmc 0:1 safety-encoder.new safety-encoder.img
   each checked with "; echo rc=$?" == 0, or STOP
9. fatload mmc 0:1 0x4000000 safety-encoder.img; crc32  == CRC, or STOP
10. if fatload mmc 0:1 0x80000 safety-encoder.img; then bootcircle 0x80000; fi
    wait for the build ID and "TRIP power-up" within 30 s, or STOP
11. stop the TFTP server
```

- **The old image is untouched until the new one is verified on the eMMC.** Steps 5–7 only write `safety-encoder.new`. A failure there leaves `safety-encoder.img` as it was.
- **The renames in step 8 leave a short window with no `safety-encoder.img`.** A power cut in that window makes the next boot stop at `U-Boot>`, with the relay de-energised. A power cut while overwriting a file in place could instead leave a half-written image that U-Boot would try to run. At its start, `flash.py` recognises a `.new` or `.prev` file without a `.img`, reports it, and the flash or rollback completes the renames. On this board's U-Boot, `mv` onto an existing name replaces it without a message, and `mv`, `rm` and `fatload` return 0 or 1 reliably (checked on 2026-12-04, task 4.1b). That is why no `rm` is needed, and why each command's return code is checked rather than its output.
- **Never at `0x80000` until verified.** The new image is loaded at `0x1000000` and read back at `0x4000000`. Only step 10 loads `0x80000`, from the eMMC, after both checks passed.
- **Fixed command list and file names.** The script sends only the commands above, plus `help` for its checks. Every file name it writes, renames or removes starts with `safety-encoder.`, and the script refuses any other. It never sends `ack`, `reset`, `setenv` or `saveenv`. It sends a key only after it has seen the countdown line, never blind, so it cannot type into a running firmware.
- **TFTP only while flashing**, serving one file under a name that is never `k.img` or `test.img`. The station needs no TFTP server in daily operation.
- **A STOP** prints the failed step and the last lines from U-Boot, and exits non-zero. The board is left at the prompt with `safety-encoder.img` unchanged, or, after step 8, in the state the start-up check repairs.
- **`--rollback`** catches the prompt, then swaps the two files: `.img` → `.new`, `.prev` → `.img`, `.new` → `.prev`. It reads `.img` back, boots it, and reports the build ID it sees. A second rollback swaps them back.
- **Catching the countdown:** U-Boot prints the countdown without a newline, so the script matches the bytes as they arrive, not by line. This was found on the board: a line-based watcher only matched after autoboot had started.

*Alternative considered:* typing the steps by hand from the guide. Rejected (D4). *Alternative considered:* U-Boot's web loader (`test.img` + `httpd`). Rejected: what it writes, and how it verifies, is not known from the source on hand, and D8 turns it off.

### D11. One program owns the Debug Probe at a time

On Windows the serial monitor has no scripted input (D3), so the flash and switch scripts open the probe themselves. They use the serial monitor's port finding and send pacing, and append what they send and receive to the same `run/serial.log` under a `flash:` or `switch:` note. The serial monitor must be stopped first. If the port is busy, the script says so and exits without touching the board. The operator console's event list shows "serial log not updating" during that time, which is accurate.

*Alternative considered:* making the serial monitor accept commands from the flash script. Rejected. It needs a local socket or a Windows named pipe, the same channel D3 rejected because anything that can use it can also send `ack`.

## Risks / Trade-offs

- **[Serial monitor on POSIX started in the background tries to read the terminal and is stopped]** → Read standard input only when it is a terminal and the process owns the foreground (D3). Host test: run it detached with standard input redirected, and check that it keeps logging.
- **[Windows keeps the log locked while the monitor writes it, so the bridge cannot read it]** → CPython opens files with shared read/write access on Windows, so this is expected to work. It is still checked on the station (task 1.4), because the event list depends on it.
- **[Another program (PuTTY, a second monitor) holds the COM port]** → The monitor logs that it could not open the port and keeps retrying. The guide's troubleshooting says one program owns the probe.
- **[Windows sleep or USB power saving drops the adapters or the probe]** → The Windows guide sets a power plan with sleep off and USB selective suspend off. Losing an adapter never energises the relay, but loses the operator's view. During a flash it stops the flash (D10).
- **[After a replug or update, Windows renames the adapter ("Ethernet 3") or drops its static IP]** → The guide checks the address with `ipconfig` in daily operation step 1. The failure is safe: the operator console shows "board not responding", and a flash stops at its TFTP step.
- **[Station tools from another commit than the firmware]** → Checking out the release commit is part of the install. Older firmware is shown by the console as "limits unavailable" (status v2).
- **[The release folder contains the key, inside `k.img`]** → Same residual risk as today. The guides say to treat `releases\` (and `tftpboot/` on the Mac) as sensitive and to keep the boot cable isolated.
- **[Power lost during a flash]** → Before step 8 only `safety-encoder.new` can be damaged. During step 8 the board may have no `safety-encoder.img`; U-Boot's `bootcmd` then fails and the board stays at the prompt. A damaged FAT can also make the firmware never start. Either way the relay stays de-energised. Repair: flash again. If the damage reaches `u-boot.bin` or `uboot.env` on the same partition, U-Boot itself may not start; recovery then needs USB boot mode, which is out of scope. The guide says not to power off during a flash, and the flash takes a few seconds.
- **[The stored image decays or is changed on the board]** → Nothing checks it at boot (out of scope). The first serial line shows the build ID, and validation V1 checks it. A corrupt image fails as a bad image does.
- **[A bad image boots and panics in a loop]** → The watchdog resets into U-Boot, which boots the same image again. The relay stays de-energised throughout. Repair: `flash.py --rollback`, which only needs the countdown line, so it still works while the loop runs.
- **[The key now rests on the board's eMMC]** → Physical access to the CM5 exposes it. In exchange the image no longer crosses the cable at every boot. This is accepted and stated in the guides.
- **[Development on the Mac is slower]** → Every change to the running image is a flash plus a power cycle. Diagnostic images still run from the prompt over TFTP, without flashing. If this becomes painful, a developer can revert the switch on a bench board (`emmc_switch.py --revert`); a production board stays switched.
- **[The saved settings differ from the source]** → Found on the board: `circle_boot` had been redefined. The design therefore depends on no shared variable. `bootcmd` names its file directly, and the scripts check the commands they use with `help`.
- **[The boot cable in the wrong socket]** → Found on 2026-12-04: the Mac's cable was in the IO board's RJ45 (`eth0`, the external encoder's network). The Mac showed a link, but U-Boot's adapter reported `unable to connect`. On a shared board this can recur. The guides' wiring checklist and troubleshooting name both sockets and this symptom.
- **[Another project changes `bootcmd` or the boot files]** → The board is shared. The switch is agreed with its other users first. `emmc_switch.py --check` (V1) detects a changed `bootcmd`, and the build ID on the first serial line detects a different image. Our files all start with `safety-encoder.`, and no other project's file is touched.
- **[Another project relied on TFTP autoboot or the web loader]** → After the switch they no longer happen automatically. Another project can still use the prompt by hand, or the switch can be reverted. Both are named in the guides and agreed before the switch.
- **[The checklist is long and may be skipped]** → It is a table in the guide with a result column, and a release is "validated" only when every row has a passing result. This is a procedure, not enforced by software.

## Migration Plan

1. Land the serial monitor change. Existing Mac usage (`&`, the named pipe, `--port` globs) keeps working, and the README's Mac commands are unchanged.
2. On the board, read the settings and check the commands (task 4.1). Until then nothing is written to the eMMC.
3. Land `flash.py` and the fake U-Boot. Flash the current release. This works while `bootcmd` is still TFTP: the flash runs entirely from the prompt. The board keeps booting over TFTP until step 4.
4. Run `emmc_switch.py`. Commit `docs/board/uboot-env-before.txt` and `uboot-env-after.txt`.
5. Write both guides and link them from `README.md` and `docs/bringup.md`.
6. Set up the Windows station from its guide, then run the validation checklist with the current release. Corrections found while following the guide go back into it.

Rollback:
- the boot: `emmc_switch.py --revert` restores TFTP autoboot from the recorded settings;
- the image: `flash.py --rollback`;
- the serial monitor: revert `serialmon.py`.

## Open Questions

- **The Debug Probe's exact USB product ID.** It is read from the hardware in task 1.1. If it can't be matched reliably, the monitor falls back to `--port COMn`, which the guide documents anyway.
- **How to cause the travel-limit trips (V8) safely on the real machine.** Options include moving the axis past the limit by hand with the drive unpowered, or a validation release with a deliberately narrowed window. This is decided with whoever owns the machine; only the method text of V8 changes.
- **Answered on the board, 2026-12-04 (task 4.1):**
  - `circle_boot` is redefined to TFTP, which led to the dedicated `bootcmd` (D8);
  - `fatwrite`, `crc32`, `mv` and `rm` exist;
  - `mmc 0` is the eMMC, and `0:1` is a 512 MiB FAT32 partition with ample space;
  - `web_enable=0` makes the web loader step a no-op (from its text);
  - loads at `0x1000000` and `0x4000000` work.
- **Answered on the board, 2026-12-04 (task 4.1b):**
  - a TFTP transfer of 200000 bytes to `0x1000000` matched the Mac's CRC-32 (`78c97697`);
  - `fatwrite` and read-back of `safety-encoder.test` matched;
  - `mv` onto an existing name replaces it silently (`rc=0`), and `mv` of a missing file gives `rc=1`;
  - `rm` gives `rc=0`, or `rc=1` with "doesn't exist";
  - `if fatload ... safety-encoder.img` takes the `else` branch when the file is absent;
  - afterwards `fatls` matched the earlier listing.
- **Still to check:** that `web_enable=0` really suppresses the `test.img` request after a power cycle (during the switch, V2a).
- **Agreement from the board's other users** before the switch (task 4.5).
- **Who runs the production station**, a lab technician or the developer. This only changes how much the Windows guide explains, not its steps.
