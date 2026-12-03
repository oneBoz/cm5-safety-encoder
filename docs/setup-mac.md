# Station setup: Mac (development and release)

The Mac builds the firmware and produces releases. For bench work it can
also act as the operator station.

Validation and production run on the Windows operator station:
[setup-windows.md](setup-windows.md). Both guides use the same section
numbers, so the same step can be compared side by side.

> Educational demonstrator, **not** a certified safety device. The safe state
> is *relay de-energised*; every trip is latched; the board starts tripped.

Reference material stays where it is:
- wiring tables, message formats, calibration theory and bring-up results:
  [bringup.md](bringup.md);
- the Mac and CM5 links in detail (serial, TFTP, U-Boot settings):
  `../docs/mac-cm5-connections.md` in the workspace.

## 1. Roles and overview

```
  MAC (this guide)                         WINDOWS PC (setup-windows.md)
  - edit core/config.h, specs, code        - never builds
  - host tests, firmware build             - boots the CM5 over TFTP
  - produces a release folder  ----------> - checks and installs the release
  - holds the tolerance key   -- once ---> - runs the validation checklist
  - bench station (optional)               - production: serial console, ack,
                                             operator console
```

The CM5's U-Boot fetches `k.img` over TFTP from **`192.168.2.44`**, on the
cable plugged into the CM5's USB Ethernet adapter. Its settings are fixed
and never changed. Whichever station has that address and cable boots the
board, so **only one station may be on the boot cable at a time**.

If no station is serving `k.img`, the board stops in U-Boot. The safety
firmware never starts, so the relay is never energised.

## 2. Prerequisites

| Item | Version / note |
|---|---|
| Xcode command-line tools | `clang++`, `make`: host tests |
| Arm GNU Toolchain | 15.2.Rel1 `aarch64-none-elf`, macOS arm64, in `~/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/` (or set `TOOLCHAIN=<bin dir>`) |
| Circle | in `../circle`, built multicore: see [README.md](../README.md) §2 |
| Python 3 | with a venv in `tools/.venv` (below) |
| Raspberry Pi Debug Probe | its UART lead goes to the CM5's 3-pin debug UART header |
| USB Ethernet adapter | for the boot and frontend link, `192.168.2.44` |
| Second USB Ethernet adapter | optional: only to act as the external encoder (`192.168.3.10`) with the simulator |

Set up the Python tools:

```sh
cd safety-encoder
python3 -m venv tools/.venv
tools/.venv/bin/pip install -r tools/requirements.txt   # pyserial, pyzmq
scripts/gen_tol_key.sh                                   # once: secrets/tol_key.bin
make -C tests                                            # host unit tests + config checks
```

## 3. Folder layout

The tools find their files relative to the repo, so the workspace
must look like this:

```
CM5/
  circle/          Circle, multicore build
  safety-encoder/  this repo (secrets/tol_key.bin is git-ignored)
  tftpboot/        what the TFTP server serves; k.img when the Mac is the station
  run/             serial.log and serial.in, written by the serial monitor
  releases/        one folder per release (section 7)
```

## 4. Networks and firewall

| Link | Mac adapter | Mac address | CM5 side |
|---|---|---|---|
| Boot + frontend | USB Ethernet to the CM5's **USB** adapter (not the IO board's RJ45) | `192.168.2.44/24`, no gateway | U-Boot `192.168.2.48`, firmware `192.168.2.49` |
| Encoder (optional) | second adapter to the CM5's onboard `eth0` | `192.168.3.10/24` | firmware `192.168.3.49` |

```sh
networksetup -listallnetworkservices                     # find the adapter's service name
networksetup -setmanual "AX88179B" 192.168.2.44 255.255.255.0
ifconfig en7 | grep -E "inet |status"                    # expect inet 192.168.2.44, status active
```

If the macOS firewall is on, allow incoming connections for Python when
asked. That covers TFTP (UDP 69) and the simulator (TCP 5556).

## 5. Wiring

Wire from [bringup.md](bringup.md) §1 and §2, then tick this list before the
first power-up:

- [ ] SSI clock: GPIO11 (pin 23) → MAX3490 driver → encoder Clock+/Clock−.
- [ ] SSI data: encoder Data+/Data− → MAX3490 receiver, with 120 Ω across A/B → GPIO9 (pin 21).
- [ ] MAX3490 powered from 3.3 V. **The encoder supply's 0 V is joined to CM5 GND.**
- [ ] Encoder powered from its own 10–30 V DC supply (≤ 180 mA).
- [ ] Relay: GPIO17 (pin 11) → transistor or relay-module input, with a **10 kΩ pull-down** to GND. High means energised, which means the axis may run.
- [ ] The relay contact is in the machine's enable circuit, so a de-energised relay stops the axis. How it is wired in is decided by the machine owner.
- [ ] External encoder (or the simulator's adapter) on the CM5's onboard `eth0`.
- [ ] USB Ethernet adapter **directly** in a CM5 USB port, not through a hub. The station's boot cable goes to this adapter.
- [ ] Debug Probe UART lead on the debug UART header.

## 6. Commissioning

Every value below is built into the firmware. Nothing on the board can be
edited at runtime. The values marked PLACEHOLDER in
[core/config.h](../core/config.h) must be measured or decided for the real
machine before a production release.

| Value | What it is | How it is set |
|---|---|---|
| `CFG_LIMIT_MIN`, `CFG_LIMIT_MAX` | travel window in encoder counts, inclusive | from the machine owner: the allowed travel, read as `pos=` on the status line at each end |
| `CFG_YAW_SIGN`, `CFG_YAW_OFFSET_RAD` | maps the external yaw onto the SSI angle | measure: [bringup.md](bringup.md) §7 steps 1–3 |
| `CFG_CROSS_TOL_RAD` | cross-check tolerance at every start | tune at runtime ([bringup.md](bringup.md) §7.1), then write the value in |
| `CFG_CROSS_TOL_MIN_RAD`, `CFG_CROSS_TOL_MAX_RAD` | bounds for runtime tolerance changes | decide with the machine owner |
| `GPIO_RELAY` | relay output pin | from the relay driver circuit |
| `EXT_TIMEOUT_US` | external encoder silence before `ext-fault` | from the external encoder's publish rate (≥ 100 Hz assumed) |
| `ENC_NET_IP`, `EXT_HOST`, `EXT_PORT` | encoder network: board address, publisher address and port | from the external encoder's network |
| `FE_NET_IP` | board's frontend address | keep it on `192.168.2.0/24` while the station is `192.168.2.44` |
| `BUILD_ID` | 8 characters shown in the boot line and the status | **change it for every release**, e.g. `SE-0.2.0` |

The station can do the measuring: [setup-windows.md](setup-windows.md) §6
says what to send back. Then edit `core/config.h` and run the host tests:

```sh
make -C tests          # includes the build-time checks: e.g. YAW_SIGN must be +1 or -1,
                       # LIMIT_MIN < LIMIT_MAX, the default tolerance within its bounds
```

A value that breaks a rule fails the build, which `tests/config_check.sh`
proves for each rule. Commit the change; a release is always built from a
commit.

> **Known issue (open):** several host tests (`test_limit_monitor.cpp`,
> `test_monitor.cpp`, `test_status_v3.cpp`) assert against the placeholder
> window 10000/200000 instead of the configured one. With other limits,
> `make -C tests` fails, so `deploy.sh` refuses to build. Until the tests
> are fixed, a release with commissioned limits cannot be produced.

## 7. Release

A release is a folder that holds everything the station needs except the
key:

| File | Content |
|---|---|
| `k.img` | the firmware image |
| `source.zip` | the repo at the release commit: tools, docs, specs (no secrets) |
| `COMMIT` | the git commit it was built from |
| `SHA256SUMS` | SHA-256 of every file above, and of any fault images |
| `RELEASE.txt` | build ID, date, commit, the commissioned `config.h` values |
| `fault-hang-core1.img`, `fault-hang-core0.img` | optional: watchdog tests (validation V12) |

Produce it from the repo root:

**Step 1: checks.** Continue only if both lines say `OK`:

```sh
VER=$(sed -n 's/.*BUILD_ID\[9\] = "\(.*\)";/\1/p' core/config.h); REL=../releases/$VER
test -z "$(git status --porcelain)" && echo "OK tree clean" || echo "STOP: commit or stash your changes first"
test ! -e "$REL" && echo "OK new release $VER" || echo "STOP: $REL already exists: change BUILD_ID"
```

**Steps 2–5: build and package:**

```sh
# 2. Tests, build, image: deploy.sh refuses on any failure.
mkdir -p "$REL" && DEPLOY_DIR="$REL" scripts/deploy.sh

# 3. Source, commit, release notes.
git archive --format=zip -o "$REL/source.zip" HEAD
git rev-parse HEAD > "$REL/COMMIT"
{ echo "build id: $VER"; echo "built:    $(date '+%Y-%m-%d %H:%M')"; echo "commit:   $(cat "$REL/COMMIT")"
  echo "config.h:"; grep -E '#define CFG_|GPIO_RELAY|_NET_IP|EXT_HOST|EXT_PORT|EXT_TIMEOUT_US|BUILD_ID' core/config.h
} > "$REL/RELEASE.txt"

# 4. Optional: fault-injection images for the watchdog check. Never name them k.img.
export PATH=~/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/bin:$PATH
make -C firmware clean && make -C firmware FAULT=hang-core1 && cp firmware/kernel_2712.img "$REL/fault-hang-core1.img"
make -C firmware clean && make -C firmware FAULT=hang-core0 && cp firmware/kernel_2712.img "$REL/fault-hang-core0.img"
make -C firmware clean

# 5. Checksums last, over everything in the folder.
(cd "$REL" && rm -f SHA256SUMS && shasum -a 256 $(ls) > SHA256SUMS && shasum -c SHA256SUMS)
```

The last command must print `OK` for every file. Hand the folder to the
station on a USB stick or another direct copy. [setup-windows.md](setup-windows.md)
§7 installs it.

- **The key is not in the folder.** Copy `secrets/tol_key.bin` separately,
  and only when the station has no key yet or the key was replaced (§10).
- **The key is inside `k.img`**, so treat the release folder as sensitive
  ([bringup.md](bringup.md) §4.1).

**Using the Mac as the station** for a release: copy `k.img` into
`../tftpboot/` as `k.img.new`, then `mv -f ../tftpboot/k.img.new ../tftpboot/k.img`.
`scripts/deploy.sh` without `DEPLOY_DIR` does exactly this for day-to-day
development.

## 8. Validation

The full validation checklist runs on the Windows station, with the
release being validated ([setup-windows.md](setup-windows.md) §8). Before
handing a release over, run a short bench check on the Mac, so a broken
release never reaches the station:

1. `make -C tests`, `make -C tests pytools`, `make -C tests interop` and
   `make -C tests stress` all pass.
2. Boot the release on the bench (§9) and check these rows of the
   checklist:
   - **V1**: build ID in the boot line, `TRIP power-up`;
   - **V3**: `ack` refused with the external encoder stopped;
   - **V10**: the operator console shows this boot's events.

## 9. Operation (bench)

As in [README.md](../README.md) §3:

```sh
python3 tools/host/tftpd.py                       # terminal 1: serves ../tftpboot
tools/.venv/bin/python tools/host/serialmon.py    # terminal 2: type `ack` here
tail -f ../run/serial.log                         # terminal 3: the console
tools/se_bridge.py                                # terminal 4: open the printed URL
```

The serial monitor finds the Debug Probe by its USB ID. Give `--port` only if
there are several probes. Running it in the background (`... serialmon.py &`)
also works. Input then goes through the named pipe:
`echo ack > ../run/serial.in`.

Power-cycle the CM5. Never use U-Boot `reset`: it hangs this board.

## 10. Maintenance

- **New release:** change `BUILD_ID`, commit, then follow §7. The station
  keeps the previous image for rollback.
- **Replacing the tolerance key:**
  1. Run `scripts/gen_tol_key.sh --force`.
  2. Make a new release (§7). The old image still holds the old key.
  3. Give the station the new key together with that release. Until both
     are installed, the station's tools get no answer to tolerance changes:
     unsigned requests are ignored by design.
- **Toolchain or Circle update:** rebuild Circle (`./makeall clean && ./makeall`),
  then run the full §8 bench check before the next release.

## 11. Troubleshooting

| Symptom | Likely cause | Check / fix |
|---|---|---|
| No `RRQ k.img` in the TFTP log | cable in the IO board's RJ45 instead of the CM5's USB adapter; Mac not at `.44`; another station on the boot cable | move the cable; `ifconfig`; only one station on the cable |
| Board stops at `U-Boot>` | no `k.img` in `../tftpboot/`, or the TFTP server isn't running | start `tftpd.py`; check the folder; `run circle_boot_tftp` at the prompt |
| U-Boot web loader starts instead | `test.img` in `../tftpboot/` | remove it, power-cycle |
| Serial log shows `waiting for the Raspberry Pi Debug Probe` | probe unplugged | `tools/.venv/bin/python -m serial.tools.list_ports -v`; reseat the USB cable |
| Serial log shows `cannot open … (in use by another program?)` | `screen` or a second monitor holds the port | close it: only one program may own the probe |
| Only `\0` bytes in the log | board off, or the UART lead is loose | check power and the lead |
| `ack` typed, nothing in the log | monitor started in the background: terminal input is off | use `echo ack > ../run/serial.in`, or run it in the foreground |
| Board frozen after `reset` | known: `reset` hangs this board | power-cycle instead |
| Operator console: "serial log is from another boot" | monitor started after the board's boot line | normal after restarting the monitor; the next boot fixes it |
| `deploy: REFUSED` | a test, the build, the key or the multicore check failed | the line above says which; nothing was deployed |
