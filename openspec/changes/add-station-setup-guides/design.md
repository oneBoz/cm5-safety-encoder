# Design

## Context

See proposal.md for the motivation; the requirements are in `specs/operator-station/spec.md`.

What exists and constrains the approach:
- **U-Boot is fixed.** It uses `serverip=192.168.2.44`, `ipaddr=192.168.2.48` and `netdev=eth1` (the CM5's USB Ethernet adapter), and its `bootcmd` fetches `k.img` over TFTP. It is not to be changed, so whatever machine boots the board must take `192.168.2.44` on that cable.
- **That cable also carries the frontend network** (board `192.168.2.49`, UDP 5002). The station that boots the board is therefore also the one that polls it and changes its tolerance.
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
- The Windows station needs only:
  - Python 3, `pyserial`, and `pyzmq` (for validation only);
  - a checkout of the repo at the release commit;
  - the release folder;
  - the key.
- The Mac and Windows guides can be read side by side: same section numbers and titles, with each platform's commands in its own guide.
- On the Mac, the serial monitor behaves exactly as before for anything that already uses it, such as `echo ... > ../run/serial.in` and running it in the background with `&`.

**Non-Goals:**
- Scripted, non-interactive console input on Windows. The operator types into the monitor's window.
- Automating the release with a new script. The handoff is a short documented procedure (D4).
- Writing new reference material. Wiring tables, message formats and calibration theory stay in `docs/bringup.md`, and the guides link to them.

## Decisions

### D1. The Mac builds, the Windows PC runs

The Mac keeps the whole build chain: `deploy.sh`, Circle and the toolchain. The Windows station never builds.

*Alternative considered:* building on Windows (Git Bash or WSL plus the Windows-hosted toolchain). Rejected, for four reasons:
- it doubles the build environments to keep in step;
- `deploy.sh` and the Makefiles are POSIX shell;
- the workspace path issues are already documented;
- WSL 2 cannot serve TFTP to the board from behind its NAT.

Validation on Windows tests the release the Mac produced, which is what production will run.

### D2. The station uses the same folder layout as the Mac

The station uses the same sibling layout as the Mac, at a path without spaces:

```
C:\cm5\
  safety-encoder\    git checkout (or zip export) at the release commit
  tftpboot\          k.img (installed), k.img.prev (rollback)
  run\               serial.log, written by serialmon.py
  releases\          one folder per received release
```

With this layout every tool's default path works unchanged, so the Windows guide passes no path flags. The checkout is pinned to the release's commit, so `se_protocol.py`, `se_bridge.py` and the firmware's status version always match.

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

### D4. The release handoff is documented, not scripted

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
4. Check that `tftpboot\test.img` does not exist.
5. Copy the current `k.img` to `k.img.prev`.
6. Copy the new image to `k.img.new`, then `Move-Item -Force k.img.new k.img`. A rename on the same volume replaces the file in one step.

The guide gives these as a copy-and-paste block, each step with its expected output.

*Alternative considered:* `scripts/release.sh` on the Mac and `install.ps1` on Windows. Deferred. With releases expected to be rare, a clear procedure costs less than two more scripts to test. If releases become frequent, these commands are the script.

### D5. The key moves once, by hand

`secrets/tol_key.bin` goes to `C:\cm5\safety-encoder\secrets\` on removable media, never by email, chat or cloud storage. Access to it is restricted to the operator account with `icacls`.

A key rotation means a new release plus copying the new key at the same time. Old tools stop working until both are in place. Releases do not carry the key, so the release folder can be stored and copied less carefully. It is still sensitive, because the key is inside `k.img` (residual risk, `docs/bringup.md` 4.1).

### D6. The two guides share their section structure

| § | Section | Mac (`setup-mac.md`) | Windows (`setup-windows.md`) |
|---|---|---|---|
| 1 | Roles and overview | development + release, bench station | operator station: validation + production |
| 2 | Prerequisites | toolchain, Circle, Python, venv | Python, venv, adapters, Debug Probe |
| 3 | Folder layout | `CM5/` siblings | `C:\cm5\` (D2) |
| 4 | Networks and firewall | `networksetup` | `netsh`/Settings, firewall rules (UDP 69 + Python program, TCP 5556) |
| 5 | Wiring | link to `bringup.md` §1, checklist | same checklist |
| 6 | Commissioning | measure, write `config.h`, rebuild | run the measuring tools, send the values to the Mac |
| 7 | Release | produce (D4) | receive, verify, install (D4) |
| 8 | Validation | bench run | **the checklist (D7)**, recorded per release |
| 9 | Daily operation | bench use | power-up, `TRIP power-up`, checks, `ack`, operator console |
| 10 | Maintenance | rotate key, new release | update, rollback, key update |
| 11 | Troubleshooting | from `mac-cm5-connections.md` §11 | the same plus Windows-specific causes |

A section that doesn't apply to a platform stays in place with one line saying so, so the numbers stay aligned.

### D7. Validation checklist

Each row records the date, build ID, result and who did it. It is run on the Windows station with the release being validated.

| # | Check | Expected |
|---|---|---|
| V1 | Power-up | `RRQ k.img` in the TFTP log; the first serial line shows the release's build ID; `TRIP power-up`; relay off (meter) |
| V2 | Station missing | TFTP server stopped, power-cycle: stops at `U-Boot>`, relay off |
| V3 | `ack` refused | external encoder stopped, `ack` gives `ack rejected: ext-fault`, relay off |
| V4 | `ack` accepted | all healthy: `ack` runs, relay on (meter), console banner says Running |
| V5 | Encoder unplugged | `encoder-fault`, relay off |
| V6 | External encoder stopped | `ext-fault` (`ext-timeout`), relay off |
| V7 | Discrepancy | simulator `offset 0.5`, or real encoder misaligned: `discrepancy` after about 20 ms, relay off |
| V8 | Travel limits | position past `LIMIT_MAX` / below `LIMIT_MIN` gives `over-limit` / `under-limit` (method: Open Questions) |
| V9 | Tolerance rules | tightening while running is applied; loosening while running is refused (`running`); loosening while tripped is applied but stays tripped |
| V10 | Operator console | events of the current boot shown; board power off gives "Board not responding" within 1.5 s |
| V11 | Serial monitor stopped | event list says not updating within 10 s; the board keeps protecting |
| V12 | Watchdog (optional) | `fault-hang-core1.img` from the U-Boot prompt: reset within 1 s, relay off throughout; then reinstall `k.img` |

V12 needs the operator to stop autoboot by typing a key into the serial monitor within 3 s. The terminal input from D3 makes that possible on Windows.

## Risks / Trade-offs

- **[Serial monitor on POSIX started in the background tries to read the terminal and is stopped]** → Read standard input only when it is a terminal and the process owns the foreground (D3). Host test: run it detached with standard input redirected, and check that it keeps logging.
- **[Windows keeps the log locked while the monitor writes it, so the bridge cannot read it]** → CPython opens files with shared read/write access on Windows, so this is expected to work. It is still checked on the station (task 1.4), because the event list depends on it.
- **[Another program (PuTTY, a second monitor) holds the COM port]** → The monitor logs that it could not open the port and keeps retrying. The guide's troubleshooting says one program owns the probe.
- **[Windows sleep or USB power saving drops the adapters or the probe]** → The Windows guide sets a power plan with sleep off and USB selective suspend off. Losing the boot adapter after boot never energises the relay, but loses the operator's view.
- **[After a replug or update, Windows renames the adapter ("Ethernet 3") or drops its static IP]** → The guide checks the address with `ipconfig` in daily operation step 1. The failure is safe: the board doesn't boot.
- **[Station tools from another commit than the firmware]** → Checking out the release commit is part of the install. Older firmware is shown by the console as "limits unavailable" (status v2).
- **[The release folder contains the key, inside `k.img`]** → Same residual risk as today. The guides say to treat `releases\` and `tftpboot\` as sensitive and to keep the boot cable isolated.
- **[The checklist is long and may be skipped]** → It is a table in the guide with a result column, and a release is "validated" only when every row has a passing result. This is a procedure, not enforced by software.

## Migration Plan

1. Land the serial monitor change. Existing Mac usage (`&`, the named pipe, `--port` globs) keeps working, and the README's Mac commands are unchanged.
2. Write both guides and link them from `README.md` and `docs/bringup.md`.
3. Set up the Windows station from its guide, then run the validation checklist with the current release. Corrections found while following the guide go back into it.

Rollback: revert `serialmon.py`. The guides can stay; only their Windows serial console steps would no longer apply.

## Open Questions

- **The Debug Probe's exact USB product ID.** It is read from the hardware in task 1.1. If it can't be matched reliably, the monitor falls back to `--port COMn`, which the guide documents anyway.
- **How to cause the travel-limit trips (V8) safely on the real machine.** Options include moving the axis past the limit by hand with the drive unpowered, or a validation release with a deliberately narrowed window. This is decided with whoever owns the machine; only the method text of V8 changes.
- **Who runs the production station**, a lab technician or the developer. This only changes how much the Windows guide explains, not its steps.
