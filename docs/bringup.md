# Safety monitor bring-up

How to wire, build, deploy, run and test the CM5 position-limit monitor
(change `add-ssi-position-limit-monitor`). For the Mac↔CM5 links (serial, TFTP,
U-Boot) see `../docs/mac-cm5-connections.md` in the workspace. To set up a
station step by step, see [setup-mac.md](setup-mac.md) (development and
release) and [setup-windows.md](setup-windows.md) (validation and production).

> Educational demonstrator, **not** a certified safety device. The safe state
> is *relay de-energised*; every trip is latched; the board starts tripped.

New to the board? Start with the [beginner tutorial](tutorial/L0-the-map.md)
(lessons L0 to L7). This page is the reference it points to.

## 1. Wiring

The full diagram, with every wire, the station links and the pre-power-up
checks, is in [wiring.html](wiring.html): open it in a browser.

### SSI encoder (P+F AHM58N-0BAAAR0BN-1212) through the MAX3490

| Signal | CM5 header | MAX3490 (3.3 V) | Encoder (M23) |
|---|---|---|---|
| SSI clock out | GPIO11, pin 23 | DI → Y/Z (driver) | Clock+ / Clock− |
| SSI data in | GPIO9, pin 21 | RO ← A/B (receiver), 120 Ω across A/B | Data+ / Data− |
| 3.3 V | pin 1 or 17 | VCC | – |
| GND | pin 6 (any GND) | GND | **Encoder 0 V** |
| Encoder supply | pin 4 (or 2), 5 V | – (never 5 V into the MAX3490) | +V: the fitted encoder takes 4.5–30 V DC, draws ≤ 180 mA |

- Encoder M23 pin numbers: take them from datasheet t155421 (connector pin
  assignment table) and the wiring diagram used for this board; record them
  here once confirmed: `Clock+ = __, Clock− = __, Data+ = __, Data− = __, +V = __, 0 V = __`.
- **Join the encoder 0 V to the transceiver/CM5 GND.**
- Encoder +V goes to 5 V (pin 4), never to 3.3 V (pin 1 or 17). With the
  encoder connected, meter +V to 0 V at its connector: keep it above about
  4.75 V. The 180 mA comes out of the CM5's USB-C supply, so watch for
  undervoltage warnings at boot.
- Encoder inputs V/R (direction) and PRESET are not used: leave them as the
  datasheet specifies for "unused".
- Unplugged encoder: the MAX3490's fail-safe receiver reads the data line
  high, so every frame fails the monoflop check (`no-monoflop`) and the
  monitor trips `encoder-fault` within 3 ms.

### Relay output

| Signal | CM5 header | Notes |
|---|---|---|
| Relay command | GPIO17, pin 11 (placeholder, `GPIO_RELAY` in `core/config.h`) | High = energised = axis may run |
| Pull-down | 10 kΩ from the relay-driver input to GND | Keeps the relay off while the CM5 boots, loads, crashes or halts |

GPIO17 cannot drive a relay coil directly: use a transistor/MOSFET driver or
a relay module with a logic input. Before the first `ack`, the pin is never
an output-high (the output latch is forced low before the pin is enabled).

### Elevation encoder and inhibit output (zone build only, `make ZONE=1`)

Only for the two-axis zone inhibit (openspec add-az-el-zone-inhibit; zone
files in [zones.md](zones.md)). The azimuth encoder above is unchanged; the
singleturn elevation encoder goes through a **second MAX3490/V0040** (one
chip has one driver and one receiver). Diagram and wire list:
[wiring.html](wiring.html#zone).

| Signal | CM5 header | Notes (`core/config.h`) |
|---|---|---|
| Elevation SSI data | GPIO10, pin 19 | 2nd MAX3490 RO ← A/B, 120 Ω across A/B (`GPIO_EL_SSI_DATA`) |
| Elevation SSI clock | GPIO5, pin 29 | 2nd MAX3490 DI → Y/Z (`GPIO_EL_SSI_CLOCK`); only with `CFG_EL_SSI_SHARED_CLOCK 0` (the default). With `1` the 2nd DI is fed from GPIO11, pin 23, and both encoders are read in one 25-clock burst: only if the elevation encoder sends the same 25-bit frame |
| 2nd MAX3490 supply | pin 17, 3.3 V; GND rail | never 5 V |
| Elevation encoder supply | pin 2, 5 V; 0 V to the GND rail | two encoders draw up to about 360 mA from the 5 V rail |
| Inhibit output | GPIO27, pin 13 (placeholder, `GPIO_INHIBIT`) | High = allowed, low = inhibit. **10 kΩ from the driver input to GND**; read back every cycle |

- The pull-down keeps the inhibit low while the CM5 boots, crashes or halts,
  and under a `ZONE=0` image, which never drives GPIO27. So a board with
  the inhibit wired but running a normal build always inhibits.
- A readback that differs from the command trips
  `output-mismatch on inhibit output` and forces relay and inhibit low.
- An unplugged elevation encoder trips `encoder-fault on el` within 3 ms;
  the inhibit goes low at once (cause `position`).

## 2. Networks

| Network | CM5 interface | CM5 IP | Peer |
|---|---|---|---|
| Encoder | onboard `eth0` (net device 0) | `192.168.3.49/24` | external encoder ZeroMQ PUB `tcp://192.168.3.10:5556` |
| Frontend | USB Ethernet adapter (net device 1, CDC-ECM) | `192.168.2.49/24` | frontend / Mac `192.168.2.44`, UDP 5002 |

All values are placeholders in `core/config.h`. The application has no DHCP.

- **The USB Ethernet adapter must be plugged directly into a CM5 USB root
  port** (Circle does not support USB 3 hubs on the Pi 5), and must expose a
  CDC-ECM configuration (the Realtek RTL815x does).
- The boot log lists every net device with its MAC: the onboard port is
  `2c:cf:67:df:7f:72`, the Realtek adapter `00:e0:4c:68:02:95`. Expect
  device 0 = onboard, device 1 = adapter.
- **Fallback:** if the adapter does not come up under Circle, set
  `CFG_SINGLE_NIC 1` in `core/config.h`: both roles then run on `eth0` at
  `192.168.3.49`, and the frontend must reach that address (e.g. through a
  switch). Record the outcome in §8.

## 3. Circle multicore build (one-time)

The safety cycle runs alone on core 1, so Circle must be built with
multicore support. `circle/Config.mk` contains:

```
PREFIX64 = aarch64-none-elf-
AARCH = 64
RASPPI = 5
DEFINE += -DARM_ALLOW_MULTI_CORE
```

Rebuild all Circle libraries after changing it:

```sh
export PATH=~/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/bin:$PATH
cd circle && ./makeall clean && ./makeall
```

`scripts/deploy.sh` refuses to build if the define is missing.

## 4. Build, test and deploy

```sh
cd safety-encoder
scripts/gen_tol_key.sh     # once per checkout: secrets/tol_key.bin (see 4.1)
make -C tests              # host unit tests + build-time config checks
make -C tests interop      # ZMTP vs real libzmq, XRSP vs Python frontend
make -C tests stress       # 10 s cross-core mailbox/ring/tolerance stress (TSan)
make -C tests pytools      # Mac tools vs golden vectors and the fake board
scripts/deploy.sh          # tests -> firmware -> ../tftpboot/k.img (staged, not yet on the board)
```

`deploy.sh` stops and leaves the old `k.img` untouched on any failure.

**Getting the image onto the board.** The board boots `safety-encoder.img`
from its own eMMC (change `add-station-setup-guides`, design D8). Stop the
serial monitor, then flash, and power-cycle the CM5 when asked:

```sh
tools/.venv/bin/python tools/host/flash.py --image ../tftpboot/k.img --build-id SE-0.1.0
tools/.venv/bin/python tools/host/flash.py --rollback        # back to the previous image
```

`flash.py` checks the transfer and the write by CRC-32 and boots the image.
On any mismatch it stops, and the image already on the board stays.
It only ever touches `safety-encoder.*` files: the eMMC's boot partition is
shared with other projects. Never use U-Boot `reset`: it hangs this board.

U-Boot autoboots `safety-encoder.img` from the eMMC. `tools/host/emmc_switch.py`
set that on 2026-12-07 (after a first switch on 2026-12-04 that was reverted
the same day); the settings it changed are recorded in [board/](board/), the
first switch's in [board/2026-12-04/](board/2026-12-04/), and
[setup-mac.md](setup-mac.md) §10 says how to check or revert it. With the
switch, U-Boot no longer starts USB at power-up (`web_enable=0`), so
`flash.py` runs `usb start` itself before its download, and retries the
download up to 3 times while the new link settles.

### 4.1 The tolerance key

Tolerance set requests (`XSET`) and their replies (`XSAK`) are authenticated
with HMAC-SHA256 and a 32-byte key:

```sh
scripts/gen_tol_key.sh            # writes secrets/tol_key.bin (mode 600), never overwrites
scripts/gen_tol_key.sh --force    # new key: rebuild + redeploy, old tools stop working
```

- `secrets/` is git-ignored. The firmware build embeds the key
  (`firmware/tol_key.inc`, generated, also git-ignored) and **fails** if the
  file is missing, not exactly 32 bytes, or all zero. `deploy.sh` checks for
  it before building.
- The Mac tools read the same file (`--key PATH` to use another).
- **Residual risk:** the key is inside `k.img`, and so inside
  `safety-encoder.img` on the board's eMMC. Anyone who can read `tftpboot/`,
  a release folder or the eMMC, or capture a flash's TFTP transfer, can
  extract it. With the key they
  still cannot make the board less safe while it runs: they can only tighten
  (nuisance `discrepancy` trips); loosening needs a trip **and** a person
  typing `ack` at the serial console. Accepted for this demonstrator.

## 5. Operation

### Boot
The serial console (uart10, 115200 8N1) shows the `kernel:` lines below in
this order. Circle's own lines (`macb:`, `usbdev3:`, `xhciroot:`, `mcore:`)
come in between, the order of the `mcore:` lines varies, and the `zmq:` lines
appear once the external encoder answers:

```
kernel: safety-encoder SE-0.1.0, built ...
kernel: window [10000, 200000] counts, cross tolerance 100000 urad (runtime bounds [10000, 500000]), single NIC: no
kernel: 2 net device(s) registered
kernel:   net device 0: MAC 2C:CF:67:DF:7F:72
kernel:   net device 1: MAC 00:E0:4C:68:02:95
kernel: encoder network: 192.168.3.49 on net device 0
kernel: boot id 1F2D815D (4 hardware random words, 9 samples)
kernel: frontend network: 192.168.2.49 on net device 1
kernel: core1 alive: safety cycle running, watchdog 1s
safety: [    0.000000] TRIP power-up pos=untrusted
status: status interface on UDP port 5002 (XREQ v1/v2, XSET)
zmq: TCP connected to 192.168.3.10:5556, ZMTP handshake
zmq: subscribed (ZMTP SUB, all topics)
safety: [    1.000000] STATUS tripped: power-up pos=150000 yaw=+... pitch=+... ssi_bad=0 ext_rej=0 cyc_max=..us gap_max=..us tol=0.100000
```

A zone build (`make ZONE=1`) adds `kernel: ZONE map ...` and
`kernel: zone inhibit: ...` after the window line. The bench-only manual
elevation build (§7.3) also prints `+manual-el` after the version and a
`TEST BUILD: elevation is manual ...` warning. The boot id changes at
every start.

A status line is printed every second; a `diag:` line every 10 s (dropped
events, torn snapshots, status requests, external message counters).

### Acknowledge
Type `ack` and Enter on the serial console. The trip clears only if, in that
cycle, the SSI position is trusted and inside the window, the external
channel is valid, the two channels agree within `CROSS_TOL_RAD`, and there is
no supervision fault. Otherwise the log says why, e.g.
`ack rejected: over-limit`. The network can never acknowledge.

### Trip reasons
`power-up`, `under-limit`, `over-limit`, `encoder-fault`, `ext-fault`
(sub-reason `ext-disconnected`, `ext-no-data` or `ext-timeout` in the log),
`discrepancy`, `overrun`, `output-mismatch`, `net-stale`. The first reason is
latched until an accepted `ack`; later ones are logged as `also ...`.

### Bench test position (notification only)
To bench-test the SSI encoder alone, the board logs one line each time the
trusted position crosses a fixed position, `TEST_POS` in `core/config.h`:

```text
[   30.004000] POS above 2048 pos=2049
[   31.120000] POS back at or below 2032 pos=2030
```

"Back" needs `TEST_POS - TEST_POS_HYST` or lower (16 counts by default), so a
shaft resting on the edge does not repeat the message. These lines never
trip and never touch the relay, and they appear whether the board is tripped
or running. Untrusted frames leave the state as it is. The operator console
(`tools/se_bridge.py`) shows them in its event list, read from
`../run/serial.log`. Change the position at build time, e.g.
`make -C firmware clean && make -C firmware TEST_POS=3000`
(4096 counts per turn; `TEST_POS_HYST=` sets the band). The position is the raw 24-bit value, so turning
backwards through 0 wraps to 16777215, which counts as above.

## 6. Message formats

- External encoder → CM5: ZeroMQ PUB/SUB (ZMTP 3.0, NULL), one JSON object
  per message, last frame = body, ≤ 256 bytes: `{"pitch": <rad>, "yaw": <rad>}`.
  Spec: `openspec/changes/add-ssi-position-limit-monitor/specs/external-encoder-input/spec.md`.
- Frontend ↔ CM5: UDP 5002, 12-byte `XREQ` → 76-byte `XRSP` with SHA-256 over
  bytes 0–43. Spec:
  `openspec/changes/add-ssi-position-limit-monitor/specs/frontend-status-interface/spec.md`.
  Later versions extend it; each repeats the previous one's bytes with its
  own version number, and the current firmware answers all four:
  - `XREQ` version 2 → 96-byte `XRSP` v2: adds the active tolerance, its
    generation, the boot id, the cross-check distance and the not-applied
    count (SHA-256 over bytes 0–63). Spec:
    `openspec/changes/add-runtime-cross-tolerance/specs/frontend-status-interface/spec.md`.
  - version 3 → 112-byte `XRSP` v3: adds the travel window limits and the
    runtime tolerance bounds from the firmware (SHA-256 over bytes 0–79).
    Spec: `openspec/changes/add-operator-console/specs/frontend-status-interface/spec.md`.
  - version 4 → 156-byte `XRSP` v4: adds the zone block (flags, cause, cell,
    az/el in mdeg, the elevation raw position, the map hash, the azimuth
    window; SHA-256 over bytes 0–123). A single-axis build answers it with
    the zone block zero except the window and flags 0x20/0x40 (switchable
    external encoder, §7.4). Layout: `core/status_codec.h`;
    spec: `openspec/changes/add-az-el-zone-inhibit/specs/zone-inhibit/spec.md`
    ("Zone status fields").
- Tolerance set: 56-byte `XSET` (boot id, counter, value in µrad,
  HMAC-SHA256 over bytes 0–23) → 60-byte `XSAK` (result, active value,
  generation, HMAC over bytes 0–27). Requests with a bad HMAC or format get
  no reply; at most 10 are processed per second. Spec:
  `openspec/changes/add-runtime-cross-tolerance/specs/`. The parameter byte
  selects what is set:
  - 1: the cross-check tolerance;
  - 2: the manual elevation target, signed mdeg (`EL_SOURCE=manual` builds,
    §7.3);
  - 3: the external encoder source, 0 for the real encoder and 1 for the
    simulator (`EXT_SWITCH=1` builds, §7.4). Only accepted while tripped; the
    XSAK value is the source in force and its generation the switch count.

  Every other build answers parameters 2 and 3 with `bad-parameter`.
- Reference implementations: `tools/ext_encoder_sim.py`, `tools/frontend_check.py`,
  `tools/se_protocol.py`.

## 7. Calibration: yaw zero and direction

The cross-check compares θ_ssi = singleturn × 2π/4096 with
θ_ext = `YAW_SIGN` × yaw + `YAW_OFFSET_RAD` (both in `core/config.h`).

1. With the external channel connected, read `pos` and `yaw` from the
   status line (or `frontend_check.py`). θ_ssi = (pos mod 4096) × 2π / 4096.
2. Rotate the axis forward a little. If θ_ssi and yaw change in the same
   direction, `YAW_SIGN = 1`, otherwise `-1`.
3. `YAW_OFFSET_RAD = θ_ssi − YAW_SIGN × yaw`, wrapped to (−π, π].
4. Rebuild and deploy. The build fails if `YAW_SIGN` is not ±1.
5. Tune the tolerance at runtime (section 7.1), then write the value you
   settled on into `CROSS_TOL_RAD` and redeploy: a runtime value is lost at
   every restart.

### 7.1 Tuning the tolerance at runtime

The board keeps an **active** tolerance in RAM. It starts at `CROSS_TOL_RAD`
after every power-up, restart and watchdog reset, and stays within
`[CROSS_TOL_MIN_RAD, CROSS_TOL_MAX_RAD]` (placeholders 0.01 / 0.50 rad, build
fails if the default lies outside). The apply rule, decided on core 1:

| Request | While running | While tripped |
|---|---|---|
| smaller or equal (tighter) | applied | applied |
| larger (looser) | refused: `running` | applied; still tripped until `ack` |
| outside the bounds | refused: `out-of-bounds` | refused: `out-of-bounds` |

A tighter value below the present distance trips `discrepancy` after the
usual 20 ms. Every applied or refused request is logged on the console
(`TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44`), the status line
ends with `tol=`, and the accepted-`ack` line shows the tolerance being
acknowledged.

Procedure (Mac on the frontend network):

1. `tools/se_tol.py watch` and move the axis over its working range at full
   speed. Note the largest `distance`.
2. While running you can only tighten: `tools/se_tol.py set 0.08`, `0.06`, ...
   A `discrepancy` trip shows the value is too tight.
3. To loosen, the system must be tripped (it is after a `discrepancy` trip):
   `tools/se_tol.py set 0.12`, then `ack` at the console.
4. Check with `tools/se_tol.py get --verified`, write the final value into
   `CROSS_TOL_RAD`, redeploy.

### 7.2 Zone build (`make ZONE=1`): zeros, elevation sweep, timing

Before the inhibit output is relied on. The `STATUS` line of a zone build ends
with `az=… el=… cell=c,r inhibit=0|1 cause=… map=…`, so no tool is needed.

1. **Zero calibration at two landmarks.** Point the mount at a landmark of
   known azimuth and elevation (true `az_t`, `el_t`). Read `az=` and `el=` in
   `STATUS` (shown `az_s`, `el_s`). Correct each zero in `core/config.h`:

   `CFG_AZ_ZERO_RAW_new = CFG_AZ_ZERO_RAW_old + round((az_s − az_t) × 4096 × CFG_AZ_RATIO / 360)`

   and the same for `CFG_EL_ZERO_RAW` with `el`. Rebuild with
   `make ZONE=1`, flash, and check that the landmark now reads within 0.2°.
   Then point at a **second** landmark far from the first, at least 90° away in
   azimuth: it must read within 0.5° as well, well inside the zone margin
   (`margin_deg` in `zones/az_el.json`, 2°). If it is out by the
   distance between the landmarks with the sign reversed, the encoder counts
   the other way: set its counting direction with the V/R input (datasheet
   t155421) and start again. The build refuses zeros that put the encoder's
   wrap point inside the travel (`config.h` static_assert naming `AZ_TRAVEL`
   or `EL_TRAVEL`).
2. **Elevation sweep with no jump.** Move slowly from 0° to 90° elevation and
   back. `el=` must change steadily, with no jump of hundreds of degrees, no
   `encoder-fault on el`, and `ssi_bad` must not climb. A jump means the
   encoder's wrap point is inside the travel: turn the encoder on its shaft
   (or move the zero) so that 0–90° lies within one turn, and redo step 1.
3. **Timing (design D3).** Leave the board running for 10 minutes and read
   `cyc_max` in `STATUS`: it must stay ≤ 500 µs (expected ≈ 335 µs with a
   separate clock, ≈ 175 µs shared). Record the figure in the change's
   design.md D3 (task 7.1).
4. **Inhibit pin.** With a meter or an LED on the driver input: low at power-up
   and while tripped; high when running and pointing in an allowed cell; low
   within one cycle of entering a zone (`ZONE inhibit …` in the log), high
   again only after leaving the orange band shown in the operator console
   (`ZONE clear …`).

### 7.3 One-encoder polygon test (`make ZONE=1 EL_SOURCE=manual`, bench only)

This test checks the zone polygons, the inhibit output and the console with
only the azimuth encoder connected. The elevation comes from a number typed in
the operator console instead of an elevation encoder. The design is in
`openspec/changes/add-manual-elevation-test-input/`.

> **Bench only. Never flash this image, and never use it on a mount that can
> move.** In this build the elevation that decides the inhibit is whatever the
> console last sent, not where the mount points. The image is boot-from-RAM
> only (TFTP), so a power cycle brings back the flashed image. You can tell
> it is running from three signs: the boot line reads
> `safety-encoder SE-0.1.0+manual-el`, a `TEST BUILD: elevation is manual`
> warning follows the zone line, and every `STATUS` line ends with
> `el_src=manual`.

**Wiring.** The azimuth encoder stays on GPIO11 (clock) and GPIO9 (data), and
the inhibit output stays on GPIO27, as in §1. Nothing goes on GPIO10 or GPIO5:
this build never configures them.

**Build and boot from RAM.**

```sh
make -C tests                                         # host tests first
make -C firmware clean && make -C firmware ZONE=1 EL_SOURCE=manual
cp firmware/kernel_2712.img ../tftpboot/manual-el.img # never flash it
```

At the `U-Boot>` prompt (stop the countdown with a key in the serial monitor),
type `usb start; tftp 0x80000 manual-el.img; bootcircle 0x80000`. The build
refuses `EL_SOURCE` without `ZONE=1`, any value other than `manual`, and the
shared-clock option `CFG_EL_SSI_SHARED_CLOCK`.

**Satisfy the cross-checks, then acknowledge.** The elevation cross-check
still runs against the external encoder's pitch. Have the simulator copy
both axes from the board: yaw from the azimuth encoder, and pitch from the
manual elevation.

```sh
tools/.venv/bin/python tools/ext_encoder_sim.py --bind tcp://*:5556 \
    --follow 192.168.2.49 --pitch-follow
#   add --yaw-sign/--yaw-offset and --pitch-sign/--pitch-offset matching core/config.h
#   stdin: offsetp 0.2 (pitch fault) | offset 0.5 (yaw fault) | quit
```

Then type `ack` on the serial console as usual.

**Set the elevation in the console.**

```sh
tools/se_bridge.py                       # open exactly the URL it prints
```

The zone panel shows an orange **TEST: manual elevation** badge and a
**Test elevation** field (degrees, 0.1 step, bounded to the elevation travel)
with a **Set** button. To set a value, either:
- type a value and press **Set**,
- click a row of the map: that sets the centre of the clicked row (for
  example 60.5° for the row from 60° to 61°), or
- drag the orange **handle** on the map's left edge (on the elevation axis)
  up or down. A label beside it shows the value, in 0.1° steps, clamped to
  the travel. While you drag, the page sends the value at most 4 times a
  second (at least 260 ms apart, only when it changed), so a slow drag walks
  the elevation through a zone edge one step at a time. The value under the
  pointer when you let go is always sent, within a second. Press **Esc**
  during a drag to cancel it: nothing more is sent, and the line goes back
  to the last target the board confirmed.
- with the handle focused (Tab to it, or after a drag), press **Arrow
  Up/Down** for ±0.1° or **Page Up/Down** for ±5°.

The handle and the field are disabled while the board is not responding, in
serial-only mode, or without the zone file. If a set gets no reply, the
result reads `Not applied: …` and the line returns to the last confirmed
target. The handle is the requested target, not the elevation: the blue
cursor still shows only what the board reports, so it lags a fast drag at
30°/s.

The result appears under the field within a second, for example
`applied: target 30.000° (generation 1)`. A dashed orange line marks the
board's target on the map. The blue cursor always shows the elevation the
board reports, not the typed value, so you see it slew at 30°/s. The events
list shows `Test elevation set to 30°`.

What to expect:
- **Starting angle.** At boot the elevation is 45°, trusted after 2 cycles.
- **Entering a zone.** Move into a zone (for example azimuth 0° by hand,
  then elevation 80°). The inhibit output goes low in the cycle where the
  reported elevation enters the zone's first cell, and one `ZONE inhibit` event
  is logged.
- **Leaving a zone.** Set an elevation outside the zone. The inhibit stays
  low until the elevation has crossed the orange exit band, then goes high,
  and one `ZONE clear` event is logged.
- **Values outside the travel.** A typed value outside 0°–90° is not sent
  ("Not sent: … outside the elevation travel"). If such a value reaches the
  board some other way, the board answers `out-of-bounds` and keeps its
  target.
- **Pitch fault.** `offsetp 0.2` on the simulator's stdin puts pitch 0.2 rad
  off the elevation, more than the 0.10 rad tolerance. Expect
  `TRIP discrepancy on el` after 20 ms and the relay off. Type `offsetp 0`,
  then `ack`.
- **Shared limits.** Requests share the 10-per-second limit and the replay
  counter with tolerance changes, and need the same key
  (`secrets/tol_key.bin`).

Without the board, the same steps run against the fake board:

```sh
make -C tests fake-board
tests/build/fake_board --port 15002 --mode running --zone 0 0 --el-source manual \
    --log tests/build/fake-serial.log
tools/se_bridge.py --board-host 127.0.0.1 --board-port 15002 --log tests/build/fake-serial.log
tools/.venv/bin/python tools/ext_encoder_sim.py --bind tcp://127.0.0.1:5556 \
    --follow 127.0.0.1 --status-port 15002 --pitch-follow
```

The fake board takes the elevation from signed requests in the same way, and
ignores its `el` stdin command in this mode. It does not read the simulator,
so the simulator only shows the pitch it would publish.

A plain `make ZONE=1` build shows no badge and no field. The bridge then
answers `POST /api/test-el` with 409 and sends nothing, and the board itself
answers `bad-parameter` to such a request.

### 7.4 Switching between the simulator and the real external encoder (`make EXT_SWITCH=1`, bench only)

A normal build has one external encoder address, fixed at build time:
- the real encoder at `192.168.3.10:5556` on `eth0`;
- with `DIAG=extfe`, the simulator on the Mac at `192.168.2.44:5556` over the
  frontend cable.

The bench build `make EXT_SWITCH=1` contains both, and the operator console
switches between them without a new image:

| Build | Boots on |
|---|---|
| `make EXT_SWITCH=1` | the real encoder (`eth0`) |
| `make EXT_SWITCH=1 DIAG=extfe` | the simulator (frontend cable) |

It combines with the other bench flags, for example
`make EXT_SWITCH=1 DIAG=extfe ZONE=1 EL_SOURCE=manual`. It cannot be combined
with `SINGLE_NIC=1`: the build stops with an error naming both flags. Boot it
from RAM over TFTP only (§8). Never deploy it as `k.img` or use it on a
mount: the simulator follows the board's own azimuth, so it is not an
independent check.

**What it shows.**
- The boot log prints
  `BENCH BUILD: external encoder switchable (boot source sim)` (or `real`)
  just after the boot id line.
- Every STATUS line ends with `ext_src=sim` or `ext_src=real`.
- Status v4 sets flag 0x20, plus 0x40 while the simulator is selected.
- In the console, the External encoder card shows a **Source** switch,
  **Simulator | Real encoder**, set from the board's status. While the
  simulator is selected, a **BENCH: simulator** badge is shown.

**Switching.**
1. The switch works **only while the board is tripped**. While running, it is
   disabled and says "Switch only while tripped". If a request reaches the
   board anyway, the board answers `running` and changes nothing
   (`EXTSRC refused: running source=sim from …`).
2. To switch during a run, trip the board first. Any trip will do, for
   example `offset 0.5` in the simulator, then `offset 0`.
3. Pick the other source. Within a second the result reads
   `applied: now on the real encoder (switch 1)`. The log shows
   `EXTSRC source=real gen=1 from 192.168.2.44`, then the subscriber's
   `source switched to real (192.168.3.10:5556), generation 1`.
4. From that safety cycle on, nothing from the old connection counts. The
   channel is `ext-disconnected` until the new endpoint delivers a message,
   and the trip stays latched (`Also: ext-fault`).
5. When the channel is valid again and the cross-check agrees, type `ack`.
   If the new source is absent, for example the real encoder with no `eth0`
   cable, the channel stays `ext-disconnected` and the ack is refused with
   `ext-fault`. A reconnect is tried every second. Switch back while still
   tripped.

Every boot starts on the build's boot source; the choice is not stored.

On the Mac without the board:

```sh
make -C tests fake-board
tests/build/fake_board --port 15002 --key secrets/tol_key.bin --mode running \
    --log tests/build/fake-serial.log --ext-switch sim
tools/se_bridge.py --board-host 127.0.0.1 --board-port 15002 --log tests/build/fake-serial.log
```

On the fake board, a switch reconnects after 200 ms. To trip it, type
`distance 0.5` and then `distance 0` on its stdin. `absent sim` or
`absent real` makes that endpoint never answer, and `absent none` undoes it.

### Known limitation: whole-turn blind spot
Yaw carries no turn count, so only the angle **within one revolution** is
cross-checked. An SSI position that is off by exactly a whole number of
turns (n × 4096 counts) is **not** detected by the cross-check. The turn
count is protected only by the SSI channel's own checks (idle, monoflop,
status bit, 300-count plausibility, 2-frame trust) and the travel window.

### Known limitation: frozen sender at standstill
The messages carry no sequence number. A sender that keeps publishing the
same yaw is caught by the cross-check only once the axis moves more than
`CROSS_TOL_RAD`.

## 8. Tests on the board and results

### Mac tools
```sh
tools/.venv/bin/python tools/frontend_check.py --host 192.168.2.49 --count 0 --rate 10
tools/.venv/bin/python tools/frontend_check.py --host 192.168.2.49 --flood 1000
tools/.venv/bin/python tools/ext_encoder_sim.py --bind tcp://*:5556 --follow 192.168.2.49
#   then type on the simulator's stdin: pause 1 | stop | start | offset 0.5 |
#   offsetp 0.2 | bad | range | big | disconnect | quit
```
`--follow` derives yaw from the CM5's own SSI position so the channels agree;
pass `--yaw-sign/--yaw-offset` matching `core/config.h`. In a zone build,
`--pitch-follow` (with `--follow`) also derives pitch from the elevation
position; pass `--pitch-sign/--pitch-offset` to match (see §7.3). The status
is polled at `--follow-rate` (default 20 Hz), not once per message: the CM5
answers at most 100 status requests a second in total, and the operator
console needs its share. The Mac needs an
address on `192.168.3.0/24` to act as the external encoder (second adapter,
or the `SINGLE_NIC` build).

### Tolerance tool (`tools/se_tol.py`, stdlib only)
```sh
tools/se_tol.py get                 # active tolerance, generation, boot id, state (status v2)
tools/se_tol.py get --verified      # the same, confirmed by an HMAC-signed XSAK
tools/se_tol.py set 0.05            # request 0.05 rad; prints applied / running / out-of-bounds ...
tools/se_tol.py watch               # 20 Hz: theta_ssi, raw yaw, distance (board-computed), tolerance, margin
tools/se_tol.py --host 127.0.0.1 --port 15002 get   # against the fake board
```
- `set` reads the boot id from a status reply, sends the signed request with a
  microsecond-time counter, waits 200 ms, and retries up to 3 times with a new
  counter. It warns before tightening below the present distance.
- No reply to `set` means the board ignored the request: almost always a wrong
  key (unauthenticated requests get no reply, by design).
- `get --verified` sends a deliberately out-of-bounds request (value 0); the
  refusal is signed and carries the active value. It shows up on the console
  as a refused request.
- `timeout` means core 1 did not answer within 5 ms; the tool then reads the
  generation from the status to show the outcome.

Fake board, for trying the tools without the CM5 or the encoder (the real
`core/` code, virtual 1 ms cycles, UDP on 127.0.0.1):
```sh
make -C tests fake-board
tests/build/fake_board --port 15002 --mode running --distance 0.03
#   stdin: distance 0.08 | ack | quit      (--mode tripped stays in power-up)
```

### Operator console (`tools/se_bridge.py`, stdlib only)
```sh
tools/se_bridge.py                       # board 192.168.2.49:5002, events from ../run/serial.log, port 8765
#   prints: se_bridge: open http://127.0.0.1:8765/#<32 hex digits>

# without the board: fake board with a serial-style log, bridge reading that log
make -C tests fake-board
tests/build/fake_board --port 15002 --mode running --limits 10000 200000 --pos 150000 \
    --distance 0.03 --log tests/build/fake-serial.log
tools/se_bridge.py --board-host 127.0.0.1 --board-port 15002 --log tests/build/fake-serial.log
#   fake board stdin: distance 0.08 | ack | stop | start | quit
```
Open **exactly the printed URL** in a browser on the same Mac. The page follows
the Mac's light or dark appearance and loads nothing from the internet.

**Serial-only mode** (no Ethernet cable, or no key on this Mac):

```sh
tools/host/serialmon.py &                # must be running: the bridge reads its log
tools/se_bridge.py --serial-only         # status and events from ../run/serial.log only
```

Everything comes from the board's serial console log: no UDP and no tolerance
key. The page's pill reads `Serial log · 1 Hz`. Compared with the normal mode:
- the status is the board's once-a-second `STATUS` line, so it updates at 1 Hz;
- state, reason, position, external-channel state, counters and tolerance
  come from that line; the travel window and tolerance bounds come from the
  boot's `window [...]` line, and the build and boot id from its start-up lines;
- the **cross-check distance is not shown** ("n/a"), because the log doesn't
  carry it;
- **tolerance changes are disabled** (the bridge answers 409), because they
  need the signed UDP exchange;
- *Board not responding* appears when no new `STATUS` line has arrived for
  2.5 s, or the log has stopped growing.

**Zone map panel** (only for a `make ZONE=1` build; openspec
add-az-el-zone-inhibit). The page shows it when the board's status carries the
zone block (status v4), under the banner:

```sh
# without the board: the fake board in zone mode, pointing at az -200, el +40 (an allowed cell)
make -C tests fake-board
tests/build/fake_board --port 15002 --mode running --zone -200 40 --log tests/build/fake-serial.log
tools/se_bridge.py --board-host 127.0.0.1 --board-port 15002 --log tests/build/fake-serial.log
#   fake board stdin, as well as the commands above:
#   az 0 | el 40     slew there at 50 deg/s (az 0, el 40 is inside the example zone)
#   elbad 1 | elbad 0   unplug / plug back the elevation encoder
# a zone file other than zones/az_el.json:
tools/se_bridge.py --zones path/to/zones.json ...
```

| Part | Content |
|---|---|
| Inhibit box | **ALLOWED** or **INHIBIT**, with the cause, exactly as the board reports it: `zone`, `position` (azimuth or elevation not known), `outside` (pointing outside the map), `tripped`. The page never works the inhibit out itself |
| Azimuth, elevation, cell | The board's angles in degrees and its map cell (column, row); "untrusted" while an encoder is not trusted |
| Map | The cells from the zone file at 1° (red: inhibit cells including the margin; faint orange: the band the mount must leave before the inhibit clears), the zone polygons as drawn, and a blue cursor at the board's azimuth and elevation with its cell outlined |
| Map row | Grid size and both hashes: the zone file's (computed by `tools/zone_map.py`, as the firmware build does) and the board's |
| Azimuth window, elevation trusted | The board's azimuth window in degrees (this replaces the count window, so the Position card shows no gauge), and whether the elevation encoder is trusted |

- **Hash mismatch:** if the zone file's hash differs from the board's, a red
  warning names both hashes and the zones are dimmed and marked "Not the
  board's map". The board inhibits by its own built-in map; regenerate
  `firmware/zone_map.h` and reflash ([zones.md](zones.md)), or check out the
  zone file the board was built from.
- **Stale:** when the board's status has not changed for more than 2.5 s (or
  the page shows *Board not responding*), the box and cursor turn grey and
  read "stale": the last reported state, not the current one.
- **Zone file missing:** the panel says `zone file not found: <path>` and
  shows only the board's angles and inhibit state, with no map.
- **Read-only:** `GET /api/zones` is the only zone endpoint; nothing on the
  page or the bridge can change the zones or the inhibit output.

![Operator console, running](img/console-running-light.png)

What each section shows (all from the board, refreshed 10 times a second):

| Section | Content |
|---|---|
| Header | Board address, build id, boot id, uptime; the pill says `Connected · 10 Hz` or how long the board has been silent |
| Banner | **Running**, **Tripped: \<reason\>** (with the instruction to type `ack` on the serial console), or **Board not responding**; relay state and since when |
| Position · SSI encoder | Position against the travel window. `LIMIT_MIN`/`LIMIT_MAX` come from the firmware itself (status v3); "untrusted" and no marker while the encoder is not trusted |
| External encoder | Yaw, pitch, channel valid or not, rejected messages; in the switchable bench build (§7.4) also the Simulator / Real encoder switch and the BENCH: simulator badge |
| Cross-check | Distance, active tolerance and generation, margin (red when negative), 60 s chart with tripped time shaded |
| Tolerance | Active value, new value with −/+ (0.005 rad), Apply, the bounds reported by the firmware, a line saying what the board will do with the value |
| Events | Newest 50 events of the current boot from the serial log: trips, further faults, acknowledgements, tolerance changes and refusals, channel changes; in a zone build also zone inhibit and clear, and trips name the axis (`on az`, `on el`, `on inhibit output`); in the manual elevation test build (§7.3) also the test build line and each test elevation set or refusal; in the switchable bench build (§7.4) also the bench build line and each source switch or refusal |
| Diagnostics | Worst cycle and largest gap (from the log's STATUS line), set requests not applied, round trip, hash check |

Rules the page follows:
- **No acknowledge on the page.** Running again is only possible with `ack` at
  the serial console; the page says so when tripped.
- **Stale values are blanked.** After 1.5 s without a valid reply (bad hashes
  count as none) the banner shows *Board not responding*, every board value
  shows "—" and Apply is disabled. The board keeps protecting the axis anyway.
- **Tightening below the present distance asks first** ("Tighten and Trip" /
  "Cancel"; Cancel is the default and Esc cancels). Values outside the bounds
  are not sent. Every request still goes through the board's apply rule.
- **Events only from the current boot.** The bridge reads the last 512 KiB of
  `../run/serial.log` (written by `tools/host/serialmon.py`) and lists only lines
  after the boot-id line that matches the board's boot id. Otherwise the list
  says why it is empty: log missing, log not updating for 10 s (is
  `serialmon.py` running?), log from another boot, or no boot id yet.
- Older firmware without status v3: the gauge says "Limits unavailable"; the
  rest works on status v2. The bridge asks for v4 first, then v3, then v2,
  and retries the newer versions every 10 s.

Checks: `python3 tests/tools/browser_check.py OUTDIR` drives the page in
headless Chrome against the fake board: single-axis, manual-elevation and plain zone (52 checks, screenshots);
`python3 tests/tools/contrast_check.py` checks every colour pair (WCAG 4.5:1
for text, 3:1 for symbols) in both appearances.

How it is protected:
- The bridge holds the key; the page never sees it. It listens on
  `127.0.0.1` only, so nothing on the network can reach it.
- `#<token>` is a random 128-bit token printed at start. The fragment never
  leaves the browser; the page sends it as `X-SE-Token` on every API call.
  Without it the API answers 403. This stops **other websites open in the
  same browser** from using the bridge: they can send requests to
  `127.0.0.1`, but they cannot know the token.
- `Host` must be exactly `127.0.0.1:PORT`. A hostile site whose DNS name
  re-points to 127.0.0.1 (DNS rebinding) sends its own name as `Host` and is
  refused; `localhost:PORT` is refused too, so use the printed URL.
- A POST must carry `Origin: http://127.0.0.1:PORT`, so a form or script on
  another site cannot submit a change even if it guessed the token.
- None of this replaces the board's own rules: a loosening while running is
  refused by the board (`running`), whatever the page sends.

### Fault-injection builds (task 6.6, never deploy normally)
```sh
make -C firmware clean && make -C firmware FAULT=hang-core1   # core 1 hangs 3 s after running
make -C firmware clean && make -C firmware FAULT=hang-core0   # core 0 hangs 3 s after running
cp firmware/kernel_2712.img ../tftpboot/fault.img             # never flash it
```
At the `U-Boot>` prompt (stop the countdown with a key in the serial monitor):
`usb start; tftp 0x80000 fault.img; bootcircle 0x80000`, then `ack`.
Expected: (a) core 1 hang → the watchdog is no longer retriggered and the
board resets within 1 s, relay off throughout; (b) core 0 hang → `net-stale`
trip within 101 ms (relay off), then no watchdog retrigger → reset within 1 s.
The fault image is never written to the eMMC: after the reset the board
autoboots the flashed image again (once switched; before that, whatever
`k.img` the TFTP server holds, so put the normal build back with
`scripts/deploy.sh`).

### Known Circle issue: core 1 start on the BCM2712 (fixed in the firmware)

Circle's `CleanDataCache()` (circle/lib/synchronize64.cpp) encodes the L3 loop
with cache level 1 (L2) instead of 2, so the BCM2712's 2 MiB L3 is never
cleaned before `CMultiCoreSupport::Initialize()` starts the secondary cores.
A secondary core starts with its MMU and caches off and reads Circle's shared
objects from DRAM, so depending on memory layout it can read stale data and
die before reporting in (`mcore: CPU core 1 did not start`). The firmware
therefore cleans the kernel image, stacks and the first 64 MiB of heap to the
point of coherency by address (`DC CVAC`) just before starting core 1
(`firmware/kernel.cpp`). Worth reporting upstream.

### Bring-up diagnostic builds

| Build | Purpose |
|---|---|
| `make -C firmware DIAG=poll` | synchronous serial output: nothing is lost if the system halts |
| `make -C firmware DIAG=nowd` | watchdog never started |
| `make -C firmware DIAG=psci` | logs core 1's PSCI entry state before Circle starts it. **Core 1 never starts afterwards** (`mcore: CPU core 1 did not start`, `kernel: cannot start core 1`), so the image always ends in the fail-safe reset back to U-Boot. Use it only to read the `PSCI diag:` lines, and don't combine it with other flags in a verification boot (seen with every source, 2026-11-25 and 2026-12-12) |
| `make -C firmware DIAG=idle1` | core 1 idles instead of running the safety cycle |
| `make -C firmware DIAG=extfe` | bench: external encoder expected at 192.168.2.44 on the frontend network |

Load one without touching the board's eMMC or `k.img`, from the `U-Boot>`
prompt: `usb start; tftp 0x80000 diag.img; bootcircle 0x80000`. After a panic the
firmware arms the watchdog, so the board returns to U-Boot on its own.

### Results (fill in during bring-up)

| Check | Date | Result |
|---|---|---|
| `bringup/hello` boots with multicore Circle (task 1.2) | 2026-11-25 | OK: TFTP 79664 B, "Circle 51 started on Compute Module 5 4GB", tick 1..10, halt |
| Net devices: onboard = 0, USB adapter = 1, CDC-ECM; `ping 192.168.2.49` (1.3) | 2026-11-25 | OK: dev 0 = 2C:CF:67:DF:7F:72 (macb), dev 1 = 00:E0:4C:68:02:95 (Realtek RTL8156, "Selecting CDC Ethernet configuration 2"); ping 0 % loss, ~0.7 ms |
| SINGLE_NIC fallback needed? | 2026-11-25 | No |
| SSI positions stable, frame time ≈ 130 µs; 25 falling edges on a scope (6.2) | | |
| Status bit S value on this encoder | | |
| Worst-case cycle < 500 µs, no `overrun` in 10 min (6.3) | 2026-11-25 | OK: 13 min 51 s, `cyc_max=163us`, `gap_max=1000us` in all 835 status lines, no overrun/net-stale/mismatch, including a 1000 req/s XREQ flood (100 answered) |
| Torn snapshots = 0 over 60 s (6.1) | 2026-11-25 | OK: 6000 XREQ at 100/s over 60 s, all hashes valid, `torn snapshots 0`, `events dropped 0` |
| Status interface from the Mac (6.5) | 2026-11-25 | OK: hash, request id, state, yaw +0.500000 / pitch +0.125000 decoded, rtt 0.5–1.9 ms; console `ack` → `ack rejected: encoder-fault`; flood 1000/s → 100 answered |
| External channel, bench build `DIAG=extfe` on the frontend network (6.4 code path; not yet on `eth0`) | 2026-11-25 | OK against libzmq 4.3.5 PUB: subscribed, 200 msg/s accepted, stop → `ext-timeout`, bad/range/299 B → rejected `format`/`range`/`size` (counted, channel stays valid), PUB closed → `ext-disconnected`, reconnect ≈ 1 s after the PUB returned |
| Watchdog restart after a hang: does the board come back, or hang like U-Boot `reset`? (6.6) | 2026-11-25 | Comes back: panic handler armed the watchdog, board reset (`PM_RSTS 00001020`) into U-Boot without a power cycle |
| Boot id differs across restarts (add-runtime-cross-tolerance 3.2) | 2026-11-25 | OK: 5 power cycles → `257EF03A`, `7DFC39CA`, `DC1773B3`, `FA574A79`, `CFBDA4CD`; RNG200 answered every time (4 hardware words + 5 counter samples) |
| Runtime tolerance on the board, tripped (add-runtime-cross-tolerance 6.1) | 2026-11-25 | OK: default 0.100000/gen 0; set 0.05 → applied, gen 1, logged with `from 192.168.2.44`; set 0.20 while tripped → applied, still tripped; 0.6 → `out-of-bounds`; same datagram twice → `replay`; 1000 signed XSET/s → 10 answered, 990 rate-limited, `gap_max` 1000 µs, no overrun; after a power cycle 0.10/gen 0 and the old request → `bad-boot-id`; `frontend_check.py` v1 still valid |
| Runtime tolerance while running: trip below the distance, loosening refused, page = `watch` (6.2) | | needs the encoder |
| Operator console on the board, tripped (add-operator-console 5.1) | 2026-11-25 | OK: status v3 limits 10 000 / 200 000 and bounds 0.010 / 0.500 rad from the firmware; untrusted position without marker; power-up events of the current boot; 0.2 rad from the page applied while tripped, listed after 0.92 s; power cycle → "Board not responding" 1.98 s after the last reply (threshold since lowered to 1.5 s), event list emptied, then the new boot's events. Link-down `OSError` crash found and fixed |
| Operator console while running (add-operator-console 5.2) | | needs the encoder |
