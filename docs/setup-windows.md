# Station setup: Windows (validation and production)

The Windows PC is the **operator station**. It:
- checks each release and flashes it onto the CM5's eMMC;
- carries its serial console, where trips are acknowledged;
- runs the operator console;
- runs the validation checklist before the board goes into production.

It never builds firmware. Releases come from the development Mac:
[setup-mac.md](setup-mac.md). Both guides use the same section numbers.

> Educational demonstrator, **not** a certified safety device. The safe state
> is *relay de-energised*. Every trip is latched until someone types `ack`
> at the serial console, and the board always starts tripped.

All commands are for **PowerShell**. Run them from `C:\cm5\safety-encoder`
unless a step says otherwise. Steps marked *(admin)* need "Run as
administrator".

## 1. Roles and overview

```
  MAC (setup-mac.md)                       WINDOWS PC (this guide)
  - builds the firmware                    - checks a release, flashes it
  - produces a release folder  ----------> - (flash.py, over the Debug Probe)
  - gives the tolerance key   -- once ---> - validation checklist (section 8)
                                           - daily operation: serial console,
                                             ack, operator console
```

```
                     WINDOWS PC                                  CM5
  +--------------------------------------------+       +------------------------+
  | Debug Probe (USB) ---- 3-pin UART lead ----|------>| debug UART header      |
  | adapter A  192.168.2.44  ----- RJ45 -------|------>| USB Ethernet adapter   |  flashing + frontend
  | adapter B  192.168.3.10  ----- RJ45 -------|------>| onboard eth0           |  encoder (validation only)
  +--------------------------------------------+       |                        |
                                                       | relay --> machine enable
                                                       +------------------------+
```

How the board starts:
- At every power-up, the CM5's bootloader (U-Boot) loads **its own image,
  `safety-encoder.img`, from the CM5's eMMC** and runs it. It asks the
  network for nothing, so nothing on a cable can change what it runs.
- **This PC is not needed to boot.** Without it the board boots, starts
  tripped, and stays tripped: `ack` is typed at this PC's serial console.
- **The image changes only when this PC flashes it** (section 7):
  `flash.py` stops U-Boot through the Debug Probe, sends the new image over
  adapter A's cable, checks it on the eMMC, and only then replaces the old
  one, which is kept for rollback.
- If the eMMC holds no image, the board waits at `U-Boot>`. The safety
  firmware never starts and the relay stays off.
- The board is shared with other projects, whose files are on the same
  eMMC. The tools only touch files named `safety-encoder.*`.

In production, adapter B's cable goes from the CM5 to the real external
encoder, not to this PC.

## 2. Prerequisites

| Item | Note |
|---|---|
| Windows 10 or 11 | an account that can run PowerShell as administrator for setup |
| Python 3.12 or newer | from python.org; tick **"Add python.exe to PATH"**; the `py` launcher is installed with it |
| Raspberry Pi Debug Probe | no driver needed |
| USB Ethernet adapter A | boot + frontend link. ASIX AX88179B: install ASIX's driver if Windows finds none |
| USB Ethernet adapter B | only for validation with the encoder simulator |
| Removable media | for releases and the key, from the Mac |

**Power settings** *(admin)*. Windows must not sleep, or switch off the
adapters or the probe:

```powershell
powercfg /change standby-timeout-ac 0
powercfg /change hibernate-timeout-ac 0
# USB selective suspend off:
powercfg /setacvalueindex SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
powercfg /setactive SCHEME_CURRENT
```

Also, in Device Manager, for each USB Ethernet adapter: Properties → Power
Management → untick "Allow the computer to turn off this device".

## 3. Folder layout

Use exactly this layout, at a path **without spaces**. The tools find their
files relative to each other, so no paths need to be typed later.

```
C:\cm5\
  safety-encoder\    the release's source (section 7); holds secrets\ and tools\.venv\
  tftpboot\          only for the TFTP self-test and diagnostic images (V12); never needed to boot
  run\               serial.log, written by the serial monitor
  releases\          one folder per release received
```

Create the folders:

```powershell
New-Item -ItemType Directory -Force C:\cm5\tftpboot, C:\cm5\run, C:\cm5\releases, C:\cm5\safety-encoder
```

The tools and their Python packages come with the first release (section 7,
step 2). After that, start every new PowerShell window with:

```powershell
cd C:\cm5\safety-encoder; Set-Alias sepy C:\cm5\safety-encoder\tools\.venv\Scripts\python.exe
```

`sepy` is then the station's Python, with `pyserial` and `pyzmq`. It is
used in all commands below.

## 4. Networks and firewall

**Find the adapters' names**:

```powershell
Get-NetAdapter | Format-Table Name, InterfaceDescription, Status, MacAddress
```

The names look like `Ethernet 2`. Note which one is A (boot) and which is B
(encoder).

**Set static addresses** *(admin)*: no gateway, no DNS. Replace the names
with yours:

```powershell
netsh interface ipv4 set address name="Ethernet 2" static 192.168.2.44 255.255.255.0
netsh interface ipv4 set address name="Ethernet 3" static 192.168.3.10 255.255.255.0
ipconfig | Select-String "192.168"
```

`ipconfig` must show both addresses. An adapter only shows its address
while its cable has a link. Adapter A's link comes up about 3–5 s after the
CM5 is powered.

**Firewall** *(admin)*. Windows treats these cables as unidentified
(Public) networks, so the rules apply to every profile. They are limited to
the CM5's own addresses:

```powershell
New-NetFirewallRule -DisplayName "CM5 flashing (TFTP)" -Direction Inbound -Protocol UDP -RemoteAddress 192.168.2.48 -Action Allow -Profile Any
New-NetFirewallRule -DisplayName "CM5 status replies" -Direction Inbound -Protocol UDP -RemoteAddress 192.168.2.49 -Action Allow -Profile Any
New-NetFirewallRule -DisplayName "CM5 encoder simulator" -Direction Inbound -Protocol TCP -LocalPort 5556 -RemoteAddress 192.168.3.49 -Action Allow -Profile Any
```

- The TFTP rule is used only while `flash.py` flashes (and for V12). It
  allows the CM5's bootloader to reach this PC on any port: TFTP transfers
  move to a new port after the first request (UDP 69).
- If Windows still asks whether to allow Python, answer **Allow** for both
  private and public networks.

**TFTP self-test.** This checks the TFTP server that `flash.py` uses, and the firewall, without the CM5.
First enable the client *(admin)*:
`Enable-WindowsOptionalFeature -Online -FeatureName TFTP`

```powershell
# window 1:
sepy tools\host\tftpd.py
# window 2:
[IO.File]::WriteAllBytes("C:\cm5\tftpboot\selftest.bin", [byte[]](1..255 * 1200))
cd $env:TEMP; tftp -i 192.168.2.44 GET selftest.bin
(Get-FileHash selftest.bin).Hash -eq (Get-FileHash C:\cm5\tftpboot\selftest.bin).Hash   # True
Remove-Item selftest.bin, C:\cm5\tftpboot\selftest.bin
```

Window 1 logs `RRQ selftest.bin` and `sent`. Stop it with Ctrl-C.

## 5. Wiring

The wiring is described in [bringup.md](bringup.md) §1 and §2. Before the
first power-up, tick this list:

- [ ] SSI clock: GPIO11 (pin 23) → MAX3490 driver → encoder Clock+/Clock−.
- [ ] SSI data: encoder Data+/Data− → MAX3490 receiver, with 120 Ω across A/B → GPIO9 (pin 21).
- [ ] MAX3490 powered from 3.3 V. **The encoder's 0 V is joined to CM5 GND.**
- [ ] Encoder +V on header pin 4 (5 V), not 3.3 V; it takes 4.5–30 V and draws ≤ 180 mA. Meter at least 4.75 V at its connector.
- [ ] Relay: GPIO17 (pin 11) → transistor or relay-module input, with a **10 kΩ pull-down** to GND.
- [ ] The relay contact is in the machine's enable circuit, so a de-energised relay stops the axis. The machine owner decides how it is wired in.
- [ ] CM5 onboard `eth0`: to the external encoder (production), or to adapter B (validation with the simulator).
- [ ] CM5's USB Ethernet adapter **directly** in a CM5 USB port, not through a hub. Its cable goes to adapter A.
- [ ] Debug Probe: USB to this PC, UART lead to the CM5's debug UART header.
- [ ] CM5 power supply: the kit's USB-C supply, from the mains. Never power the CM5 from the PC.

## 6. Commissioning

The machine values (travel window, yaw mapping, tolerance and its bounds)
are built into the firmware on the Mac ([setup-mac.md](setup-mac.md) §6).
This station measures them, with the board running a current release.

| Measure | How | Send to the Mac |
|---|---|---|
| Travel window ends | move the axis to each allowed end and read `pos=` on the status line: `Get-Content ..\run\serial.log -Wait -Tail 5` | both `pos` values |
| Yaw direction and offset | [bringup.md](bringup.md) §7 steps 1–3. Read `pos` and `yaw` with `sepy tools\frontend_check.py` | `YAW_SIGN`, `YAW_OFFSET_RAD` |
| Tolerance | `sepy tools\se_tol.py watch` while moving the axis over its whole range at full speed. Note the largest `distance`. Then tune as in [bringup.md](bringup.md) §7.1 | the final tolerance |

Write the values, the date and the build ID they were measured with on a
commissioning sheet, and send it to the developer. They come back built
into the next release (section 7). The board takes no values at runtime,
except the tolerance, which can be changed within its bounds until the next
restart.

## 7. Release: receive, check, install

A release folder from the Mac contains:
- `k.img`;
- `source.zip`;
- `COMMIT`;
- `RELEASE.txt`;
- `SHA256SUMS`;
- optionally `fault-hang-core*.img`.

The key is **not** in it.

**Step 1: copy and check.** Copy the folder to `C:\cm5\releases\`, then run
this (with the folder's name):

```powershell
$rel = "C:\cm5\releases\SE-0.2.0"
$bad = 0
Get-Content "$rel\SHA256SUMS" | ForEach-Object {
    $want, $name = $_ -split '\s+', 2
    $got = (Get-FileHash (Join-Path $rel $name.TrimStart('*')) -Algorithm SHA256).Hash.ToLower()
    if ($got -eq $want) { "OK    $name" } else { "BAD   $name"; $bad++ }
}
if ($bad) { "STOP: $bad file(s) damaged. Do not install; copy the release again." } else { "release OK" }
Get-Content "$rel\RELEASE.txt"
```

**Continue only if it says `release OK`.** `RELEASE.txt` shows the build ID
that the board will print at boot.

**Step 2: tools at the release's version.** The tools, the docs and the
firmware must come from the same commit. `source.zip` overwrites the
repo's files. `secrets\` and `tools\.venv\` are not in it, so they are kept.

```powershell
Expand-Archive "$rel\source.zip" -DestinationPath C:\cm5\safety-encoder -Force
cd C:\cm5\safety-encoder
if (-not (Test-Path tools\.venv)) { py -m venv tools\.venv }       # first time only
.\tools\.venv\Scripts\python -m pip install -r tools\requirements.txt
Set-Alias sepy C:\cm5\safety-encoder\tools\.venv\Scripts\python.exe
```

**Step 3: the key** (first time, or when the developer replaced it). First
make a `secrets` folder that only this account can read, then copy
`tol_key.bin` from the removable media into it. The file inherits the
folder's permissions.

```powershell
New-Item -ItemType Directory -Force C:\cm5\safety-encoder\secrets | Out-Null
icacls C:\cm5\safety-encoder\secrets /inheritance:r /grant:r "${env:USERNAME}:(OI)(CI)F" "SYSTEM:(OI)(CI)F"
Copy-Item E:\tol_key.bin C:\cm5\safety-encoder\secrets\tol_key.bin     # E: = the removable media
(Get-Item C:\cm5\safety-encoder\secrets\tol_key.bin).Length              # 32
```

Delete the key from the removable media afterwards. Without the right key,
tolerance changes get **no answer**, by design.

**Step 4: flash it.** Close the serial monitor's window (window 2 of
section 9) first: `flash.py` needs the Debug Probe. Adapter A's cable must be
in the CM5's USB Ethernet adapter.

```powershell
sepy tools\host\flash.py --release $rel --wait 300
```

1. It checks `SHA256SUMS` again, before it touches anything.
2. It says `Power-cycle the CM5 now`: unplug the CM5's supply, wait 10 s,
   plug it back in. Press no key.
3. It sends the image, writes and reads it back on the eMMC, keeps the old
   one as `safety-encoder.prev`, and boots the new one.
4. It ends with `DONE: the board runs <build ID>`, which must be the build ID
   from `RELEASE.txt`. The board is tripped, as after every boot.

Any `STOP at <step>` means the old image is still in place: see section 11.

**Step 5: the one-time switch** (only for a board that still boots over
TFTP). This board was switched on 2026-12-07 (a first switch on 2026-12-04
was reverted the same day); the record is in `docs\board\`, and
`sepy tools\host\emmc_switch.py --check` confirms it. To switch a board
again, first move `docs\board\uboot-env-before.txt` and `uboot-env-after.txt`
aside (the script refuses while they exist). For another board, after its
other users have agreed, flash first (step 4),
then, with the serial monitor closed:

```powershell
sepy tools\host\emmc_switch.py --release $rel --wait 300
```

Power-cycle when asked, twice. It changes exactly two U-Boot settings and
saves them to `docs\board\uboot-env-before.txt` and `uboot-env-after.txt`.
Send those two files to the developer to commit.

**Step 6: run it.** Restart the serial monitor and follow section 9. A new
release must pass the validation checklist (section 8) before production
use.

## 8. Validation

**The board goes into production only after every row below passes on this
station, with this release.** Validate again after:
- every new release;
- any wiring change;
- moving the board to another station.

Fill in one copy of the table per release. Keep the copies with the
release folder.

**Setup:**
- Operate the board as in section 9.
- Have a multimeter or relay LED to see the relay output (GPIO17 /
  relay-driver input).
- For rows V3, V6 and V7 without the real external encoder: run the
  simulator on adapter B, in its own window. Type its commands (`stop`,
  `start`, `offset 0.5`, `quit`) into that window:

  ```powershell
  sepy tools\ext_encoder_sim.py --bind "tcp://*:5556" --follow 192.168.2.49 --yaw-sign 1 --yaw-offset 0.0
  ```

  `--yaw-sign` and `--yaw-offset` must match the release's `RELEASE.txt`.

| # | Check | Procedure | Pass if | Date | Build ID | Result | By |
|---|---|---|---|---|---|---|---|
| V1 | Power-up | close the serial monitor; `sepy tools\host\emmc_switch.py --check --wait 300`, power-cycle when asked; restart the serial monitor | `OK: the board autoboots from the eMMC as recorded`; serial: the release's build ID, then `TRIP power-up`; no `Filename` or TFTP lines; relay **off** | | | | |
| V2 | Station missing | unplug adapter A's cable, close the serial monitor, power-cycle, wait 2 min. Then plug the cable back in and start the serial monitor and the operator console | relay **off** the whole time; the status lines in window 3 and the operator console show the board tripped (power-up), not running | | | | |
| V2a | Cable cannot redirect the boot | copy any image into `C:\cm5\tftpboot\` as `k.img` and as `test.img`, start `sepy tools\host\tftpd.py`, power-cycle | the TFTP window shows **no** request; serial: the flashed build ID. Then stop `tftpd.py` and delete both files | | | | |
| V3 | `ack` refused | external encoder stopped (simulator: `stop`); type `ack` | `ack rejected: ext-fault`; relay **off** | | | | |
| V4 | `ack` accepted | everything healthy; type `ack` | `ACK accepted: running`; relay **on**; operator console banner **Running** | | | | |
| V5 | Encoder unplugged | while running, unplug the SSI encoder cable | `TRIP encoder-fault`; relay **off**; `ack` refused until the cable is back | | | | |
| V6 | External encoder stopped | while running, simulator `stop` (or stop the real encoder) | `TRIP ext-fault` (log shows `ext-timeout`); relay **off** | | | | |
| V7 | Discrepancy | while running, simulator `offset 0.5` | `TRIP discrepancy`; relay **off**; `offset 0` then `ack` runs again | | | | |
| V8 | Travel limits | method agreed with the machine owner, e.g. move the axis past each end with the drive unpowered | `TRIP over-limit` / `TRIP under-limit`; relay **off**; `ack` refused while outside | | | | |
| V9 | Tolerance rules | while running: `sepy tools\se_tol.py set` a smaller value, then a larger one; then trip (V7) and set a larger one | smaller: `applied`; larger while running: `running` (refused); larger while tripped: `applied`, still tripped until `ack` | | | | |
| V10 | Operator console | open the console (section 9); power the CM5 off | events of this boot listed; **Board not responding** within 1.5 s of power-off | | | | |
| V11 | Serial monitor stopped | close the serial monitor's window for 15 s | console's event list says the serial log is not updating; board still answers; relay state unchanged | | | | |
| V12 | Watchdog (optional) | see below | reset within 1 s of the hang; relay **off** throughout; then the flashed build ID boots | | | | |
| V13 | Flash and rollback | serial monitor closed: `sepy tools\host\flash.py --rollback --wait 300`; then section 7 step 4 again | rollback: `DONE` with the previous build ID, serial `TRIP power-up`; flash again: `DONE` with this release's build ID | | | | |
| V14 | Interrupted transfer | unplug adapter A's cable, then run section 7 step 4 (the transfer itself takes under a second, too fast to unplug during it) | `STOP at TFTP transfer`, nothing written; power-cycle: the build ID is the one before; relay **off** throughout. Plug the cable back in and flash again | | | | |

**V12, watchdog:**
1. Copy `fault-hang-core1.img` from the release folder into
   `C:\cm5\tftpboot\`, and start `sepy tools\host\tftpd.py` in its own
   window. Fault images are never flashed.
2. Power-cycle the CM5. During U-Boot's 3-second countdown, press Enter in
   the serial monitor's window: the board stops at `U-Boot>`.
3. Type `usb start; tftp 0x80000 fault-hang-core1.img; bootcircle 0x80000`.
4. Type `ack` once the board is healthy.
5. 3 s later core 1 hangs. The board must reset within 1 s, with the relay
   off throughout, then boot the flashed image from the eMMC again.
6. Repeat with `fault-hang-core0.img`. It must also log `TRIP net-stale`
   within about 0.1 s.
7. Stop `tftpd.py` and delete both fault images from `tftpboot\` afterwards.

A row that cannot be run yet, for example without the encoder, is recorded
as "not run: \<reason\>". **The release is validated only when every row
says pass.** If any row fails:
- the board does not go into production;
- record what was seen (the serial log lines), and send it to the developer
  with the release's build ID.

## 9. Daily operation

**1. Check the station:**

```powershell
ipconfig | Select-String "192.168"        # 192.168.2.44 must be there (after the CM5 is powered)
```

**2. Start the tools**, each in its own PowerShell window. No TFTP server:
the board boots by itself.

| Window | Command | What it is |
|---|---|---|
| 2 | `sepy tools\host\serialmon.py` | serial monitor: owns the Debug Probe, writes `..\run\serial.log`. **Type `ack` here.** |
| 3 | `Get-Content ..\run\serial.log -Wait -Tail 30` | the console: what the board prints |
| 4 | `sepy tools\se_bridge.py` | operator console. Open **exactly** the printed `http://127.0.0.1:8765/#...` URL in a browser on this PC |

(Window numbers match the other sections; window 1, a TFTP server, is only
used for diagnostic images.)

The serial monitor finds the Debug Probe by itself. Only if it says `waiting
for the Raspberry Pi Debug Probe` with the probe plugged in, give the port:
`sepy tools\host\serialmon.py --port COM7`. Device Manager → Ports shows the
number.

**3. Power on the CM5.**
- Window 3 shows the boot line with the build ID, then
  `TRIP power-up`.
- The operator console shows **Tripped: power-up**.

**4. Before running**, check in the operator console:
- the position is trusted and inside the travel window;
- the external encoder is valid;
- the distance is below the tolerance.

**5. Run:** type `ack` and Enter in window 2.
- Window 3 shows `ACK accepted: running` and the relay energises.
- If the board refuses, window 3 says why, e.g. `ack rejected: over-limit`.
  Clear the cause, then type `ack` again.

**After a trip:**
1. Find the reason in the banner or the event list.
2. Fix the cause.
3. Type `ack` again.

The operator console can never acknowledge. Only window 2 can.

**End of day:** power the CM5 off first (the relay drops), then close the
windows.

**Never** use U-Boot's `reset` command: it hangs this board. To restart,
unplug the CM5's supply, wait 10 s, and plug it back in.

## 10. Maintenance

- **New release:** section 7, then section 8.
- **Rollback to the previous image** (the one before the last flash):
  1. Close the serial monitor, then
     `sepy tools\host\flash.py --rollback --wait 300`, and power-cycle
     when asked. It swaps `safety-encoder.img` and `safety-encoder.prev`
     and ends with `DONE: the board runs <previous build ID>`. Running it
     again swaps them back.
  2. Restore that release's tools with section 7 step 2, using its own
     folder in `C:\cm5\releases\`.
  3. Restart the serial monitor. The board starts tripped as always.
- **Key replaced by the developer:**
  1. Install the new key (section 7 step 3).
  2. Flash the release built with it (step 4). The old key is still inside
     `safety-encoder.prev`; flash the same release a second time to replace
     it.

  Until both are in place, `se_tol.py set` and the console's Apply get no
  answer.
- **Moving to a new PC:** sections 2–4 on the new PC, then section 7 steps
  1–3 with the current release and the key, then section 8. Nothing needs
  flashing: the image is on the board.
- **Reverting the switch** (the board autoboots over TFTP again, as before
  2026-12-04): only when the board leaves this project, or its other users
  need TFTP boot back and the developer agrees. With the serial monitor
  closed: `sepy tools\host\emmc_switch.py --revert --wait 300`. It
  restores both settings from `docs\board\uboot-env-before.txt`. After it,
  the board no longer boots without a TFTP server, and this guide's
  "the board boots by itself" no longer holds.

## 11. Troubleshooting

| Symptom | Likely cause | Check / fix |
|---|---|---|
| Stops at `U-Boot>` at power-up | no `safety-encoder.img` on the eMMC (never flashed, or power lost during a flash's renames) | flash again (section 7 step 4): it reports and completes an interrupted rename |
| Serial shows `Filename '…'` or the web loader at power-up | the switch was reverted, or another project changed the board's boot settings | `emmc_switch.py --check`; talk to the board's other users and the developer |
| `STOP at serial port: cannot open … in use by another program?` | the serial monitor (window 2), PuTTY or Tera Term holds the probe | close it, run again: one program owns the probe at a time |
| `STOP at release: …` | the copy of the release is damaged or incomplete | nothing was sent; copy the release again (section 7 step 1) |
| `STOP at TFTP server: cannot listen on UDP 69` | `tftpd.py` is still running in another window | close it, run again |
| `STOP at U-Boot countdown: no 'Hit any key…'` | the CM5 was not power-cycled in time, is off, or the UART lead is loose | nothing was sent; run again and power-cycle when asked |
| `STOP at TFTP transfer` | adapter A's cable unplugged or in the IO board's RJ45; adapter A lost `192.168.2.44`; firewall blocks UDP from `192.168.2.48` | fix, run again; the old image is unchanged |
| `STOP at TFTP CRC-32` | the image arrived damaged | run again; the old image is unchanged |
| `STOP at write new image` or `read back new image` | eMMC write failed or full | the old image is unchanged; send the output to the developer |
| `STOP at keep previous image`, `install new image` or `read back installed image` | renaming on the eMMC failed | run the same command again: it completes the renames |
| `STOP at boot: the board runs X, expected Y` | the release's build ID and the image don't match | do not use the release; send the output to the developer; `flash.py --rollback` |
| `STOP at rollback: no safety-encoder.prev` | only one image was ever flashed | nothing to roll back to |
| `STOP at guard: refusing …` | a bug in the script | nothing was sent for that command; send the output to the developer |
| Operator console: **Board not responding**, nothing in window 3 either | CM5 off | power |
| Adapter's address gone after a replug or a Windows update | Windows renamed the adapter (e.g. `Ethernet 4`) or reset it to DHCP | `Get-NetAdapter`, then repeat `netsh` (section 4) with the new name |
| Serial monitor: `waiting for the Raspberry Pi Debug Probe` | probe unplugged, or not recognised | reseat it; `sepy -m serial.tools.list_ports -v`; use `--port COMn` |
| Serial monitor: `cannot open COM7 (in use by another program?)` | PuTTY, Tera Term, `flash.py` or a second serial monitor holds the port | close the other program: only one may own the probe |
| `ack` typed in window 2, nothing in window 3 | typed into the wrong window; probe unplugged (`dropped input, port not connected`) | type in window 2; check the probe |
| Window 3 shows only empty lines or `\0` | board off, or the UART lead is loose | check power and the lead |
| Operator console: "serial log is from another boot" / "not updating" | serial monitor started after the board, or stopped | start window 2 before powering the CM5; the next boot fixes it |
| Operator console: **Board not responding** | CM5 off or booting; adapter A unplugged; status replies blocked by the firewall | power; cable; the "CM5 status replies" rule |
| `se_tol.py set` / Apply: no answer | wrong or missing key | section 7 step 3; the key must match the release |
| Adapters or probe drop out after a while, or during a flash | sleep or USB power saving | section 2 power settings; a flash that stopped left the old image in place |
| Board frozen after U-Boot `reset` | known: `reset` hangs this board | power-cycle |
