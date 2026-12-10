# safety-encoder

A position-limit safety monitor on a Raspberry Pi CM5. Bare-metal C++17 on
[Circle](https://github.com/rsta2/circle), with no Linux.

The board reads a Pepperl+Fuchs AHM58N multiturn encoder over SSI and
cross-checks it against an external encoder that publishes over ZeroMQ. It
de-energises a relay when the position leaves the travel window, when the two
encoders disagree by more than the tolerance, or when anything cannot be
trusted. Every trip is latched, and the board starts tripped. Only `ack`,
typed at the serial console, lets it run.

> Educational demonstrator. This is **not** a certified safety device.

This page gets you from a fresh clone to a running board. Wiring, message
formats, calibration and test results are in
[docs/bringup.md](docs/bringup.md).

**New to the CM5?** Start with the beginner tutorial at
[docs/tutorial/L0-the-map.md](docs/tutorial/L0-the-map.md): eight short
lessons on the UART, U-Boot, Circle, Ethernet and the eMMC, ending with a tour
of this safety monitor. In a clone, open `docs/tutorial/index.html` in a
browser instead: the illustrated overview, with each lesson as a page
(`L*.html`, generated from the Markdown by `tools/tutorial_html.py`). GitHub
shows those HTML files as source.

## Layout

| Path | Contents |
|---|---|
| `core/` | Platform-independent logic: SSI frames, limit and cross-check monitors, supervisor, protocols. Unit-tested on the Mac. |
| `firmware/` | Circle application: the safety cycle on core 1, network and status server on core 0 |
| `tests/` | Host unit tests, golden vectors, interop and stress tests, the fake board, Python tool tests |
| `tools/` | Mac tools: tolerance CLI `se_tol.py`, operator console `se_bridge.py`, encoder simulator |
| `tools/host/` | Board helpers: serial console daemon `serialmon.py`, `flash.py` (write the image to the board's eMMC, roll back), `emmc_switch.py` (one-time autoboot switch), TFTP server `tftpd.py`; all macOS and Windows |
| `scripts/` | `deploy.sh` (tests, then build, then stage `k.img`), tolerance key generation |
| `openspec/` | Specs and change proposals. The workflow is spec, then code, then host tests, then build, then deploy. |
| `docs/` | Bring-up guide, wiring diagram (`wiring.html`), station setup guides, screenshots |

**Setting up a station:** [docs/setup-mac.md](docs/setup-mac.md) covers the
Mac, which develops, builds and releases. [docs/setup-windows.md](docs/setup-windows.md)
covers the Windows operator station, which validates and runs the board in
production.

## 1. Try it without hardware (about 2 minutes)

You need only Xcode's command-line tools (`clang++`, `make`) and `python3`.

```sh
git clone <this repo> safety-encoder && cd safety-encoder
scripts/gen_tol_key.sh        # once per checkout: secrets/tol_key.bin (git-ignored)
make -C tests                 # host unit tests + build-time config checks
make -C tests fake-board      # the real core/ code in virtual 1 ms cycles, on UDP 127.0.0.1
```

Start the fake board, then the operator console in a second terminal:

```sh
tests/build/fake_board --port 15002 --mode running --limits 10000 200000 --pos 150000 \
    --distance 0.03 --log tests/build/fake-serial.log
tools/se_bridge.py --board-host 127.0.0.1 --board-port 15002 --log tests/build/fake-serial.log
```

Open the **exact** URL the bridge prints (`http://127.0.0.1:8765/#<token>`).
Commands you can type into the fake board's stdin:

| Command | Effect |
|---|---|
| `distance 0.08` | Set the distance between the two encoders |
| `stop` / `start` | Stop or resume answering, to see "board not responding" |
| `ack` | Acknowledge a trip |
| `quit` | Exit |

The tolerance CLI works against the same fake board:

```sh
tools/se_tol.py --host 127.0.0.1 --port 15002 get
tools/se_tol.py --host 127.0.0.1 --port 15002 set 0.02   # tighter than 0.03: trips "discrepancy"
```

![Operator console](docs/img/console-running-light.png)

## 2. Build for the board

The build and the board helpers expect sibling folders next to this repo.
The helpers create `tftpboot/` and `run/` themselves:

```
CM5/
  circle/          Circle, built multicore for the Pi 5 (see below)
  tftpboot/        deploy.sh stages k.img here; flash.py writes it to the board
  run/             serial.log and the serial.in FIFO, written by the serial daemon
  safety-encoder/  this repo
```

The Python helpers need `pyserial` (and `pyzmq` for the interop tests):

```sh
python3 -m venv tools/.venv && tools/.venv/bin/pip install -r tools/requirements.txt
```

**Toolchain.** Arm GNU Toolchain 15.2.Rel1, `aarch64-none-elf`, for macOS
arm64, installed in
`~/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/`.
To install it elsewhere, set `TOOLCHAIN=<its bin dir>`.

**Circle (one-time).** `circle/Config.mk` must contain:

```
PREFIX64 = aarch64-none-elf-
AARCH = 64
RASPPI = 5
DEFINE += -DARM_ALLOW_MULTI_CORE
```

Then build all of Circle's libraries:

```sh
cd ../circle && ./makeall clean && ./makeall
```

**Build and deploy:**

```sh
scripts/deploy.sh             # host tests -> firmware -> ../tftpboot/k.img (staged)
```

`deploy.sh` refuses to deploy and leaves the old `k.img` untouched if any of
these fails:
- a test;
- the build;
- the key check;
- the multicore check.

Optional extra checks:

```sh
make -C tests stress          # 10 s cross-core stress under ThreadSanitizer
make -C tests pytools         # Mac tools against golden vectors and the fake board
make -C tests interop         # ZMTP against real libzmq (needs the venv above)
```

## 3. Run on the board

The board boots `safety-encoder.img` from its own eMMC. Its boot partition
is shared with other projects; the tools only touch `safety-encoder.*` files.

1. **Flash the image** (once per new image). Neither the serial monitor nor
   `tftpd.py` may be running: `flash.py` uses the Debug Probe itself and
   serves the image on UDP 69 only while it runs. Power-cycle the CM5 when
   asked:

   ```sh
   tools/.venv/bin/python tools/host/flash.py --image ../tftpboot/k.img --build-id SE-0.1.0
   ```

   It stops, leaving the board's image unchanged, if anything does not match.
   `flash.py --rollback` goes back to the previous image. The board autoboots
   that image from its eMMC, so no TFTP server is needed to boot. The switch
   was made on 2026-12-04, reverted the same day for development, and made
   again on 2026-12-07; the current record is in [docs/board/](docs/board/)
   (the first one in `docs/board/2026-12-04/`). Check or undo it as in
   [docs/setup-mac.md](docs/setup-mac.md) §10.
2. Start the serial console daemon in its own terminal:

   ```sh
   tools/.venv/bin/python tools/host/serialmon.py  # Debug Probe -> ../run/serial.log
   ```

   It finds the Debug Probe by its USB ID (`--port` to override). Watch the
   console with `tail -f ../run/serial.log`. After a power cycle the board
   boots from its eMMC; no TFTP server is needed. Never use U-Boot `reset`:
   it hangs this board.
3. The console shows `TRIP power-up`. With the encoders wired and agreeing,
   type `ack` and Enter in the serial monitor's window, or from any terminal:
   `echo ack > ../run/serial.in`. If the board refuses, the console says why,
   for example `ack rejected: over-limit`.
4. Open the operator console: `tools/se_bridge.py`. By default it talks to
   the board at `192.168.2.49:5002` and reads events from
   `../run/serial.log`.

Default addresses (placeholders in `core/config.h`):

| Link | Board | Peer |
|---|---|---|
| Frontend and flashing (the USB Ethernet adapter on the CM5, **not** the IO board's RJ45) | `192.168.2.49` (U-Boot `.48`) | Mac `192.168.2.44`, UDP 5002; TFTP while flashing |
| External encoder (`eth0`) | `192.168.3.49` | ZeroMQ PUB `tcp://192.168.3.10:5556` |

## The tolerance key

Requests that change the tolerance are signed with HMAC-SHA256, using the
32-byte key in `secrets/tol_key.bin`:
- the firmware build embeds the key;
- the Mac tools read it from the same file.

**Never commit the key.** Both `secrets/` and the generated
`firmware/tol_key.inc` are git-ignored. The key is also inside `k.img` and
the board's `safety-encoder.img`, so treat `tftpboot/`, release folders and
the board's eMMC as sensitive.

If you replace the key (`scripts/gen_tol_key.sh --force`), rebuild and
flash, or the board ignores the tools' requests.

The network can only tighten the tolerance while the system is running.
Loosening it needs a trip **and** someone typing `ack` at the serial
console.
