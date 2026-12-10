# L7: The safety device

[← L6](L6-make-it-permanent.md) · **L7** · [Overview](index.html) (open locally)

## Goal

Read the safety monitor's start-up on the serial console, and explain every
line from what L1–L6 taught: why it starts tripped, why `ack` is refused,
and what makes the relay drop.

## You need

- L1–L6. The firmware on the eMMC (L6).
- For the full system, the encoder and relay wiring in
  [wiring.html](../wiring.html) and [bringup.md §1](../bringup.md#1-wiring).
  You can read this lesson's log without them: the board then reports the
  missing parts, which is the point.

## Concept

The monitor is one Circle program (L3) that uses both CPU cores, the UART
(L4), both network stacks (L5), and four GPIO pins:

| GPIO | Header pin | Role |
|---|---|---|
| GPIO11 | 23 | SSI clock out, through the RS-422 board to the encoder |
| GPIO9 | 21 | SSI data in, from the encoder |
| GPIO17 | 11 | relay command: **high = energised = the axis may run** |
| (ACT LED) | – | – (only L3's sample uses it) |

### Two cores, two jobs

Core 1 runs alone, and repeats the same seven steps every 1 ms:

| Step | Core 1 |
|---|---|
| 1 | wait for the 1 ms tick |
| 2 | read one SSI frame from the encoder |
| 3 | take the latest external sample, `ack` requests and core 0's heartbeat |
| 4 | **decide**: `Monitor::Step()` (`core/monitor.cpp`) |
| 5 | drive GPIO17, read it back |
| 6 | publish status and events to core 0 |
| 7 | kick the 1 s watchdog, only if healthy |

Core 0 does everything else, whenever there is work:

| Core 0 job | Lesson |
|---|---|
| UART: log lines out, `ack` in | L4 |
| net device 0: the external encoder (ZeroMQ) | |
| net device 1: status on UDP 5002 | L5 |
| print core 1's events, and a STATUS line every second | |

The decision (step 4) is a **pure function** in `core/`, with no hardware
in it. That's why `make -C tests` can test all of it on the Mac, cycle by
cycle. `firmware/` holds only the thin layer that touches the hardware.

### The safe state, and the rules that protect it

- **De-energise to trip.** The safe state is the relay **off** (GPIO17 low),
  so a cut wire, lost power or a crash all fail towards safe. A 10 kΩ
  pull-down keeps it off while the CM5 boots.
- **Power-up starts tripped** (`TRIP power-up`). Nothing runs until a person
  acknowledges.
- **Trips latch.** The first reason is kept until an accepted `ack`, and later
  ones are only logged (`also ...`).
- **`ack` is accepted only if everything is fine *right now*:**
  - the position is trusted and inside the window;
  - the external encoder is valid;
  - the two encoders agree within the tolerance;
  - there is no supervision fault.

  It comes only from the serial console (L4).
- **Watchdog.** If core 1 stops kicking it for 1 s (a hang, an overrun), the
  board resets, and it comes back tripped. A panic drives GPIO17 low first.

Trip reasons: `power-up`, `under-limit`, `over-limit`, `encoder-fault`,
`ext-fault`, `discrepancy`, `overrun`, `output-mismatch`, `net-stale`
([bringup.md §5](../bringup.md#5-operation)).

## Do it

1. Start `serialmon.py`, power-cycle, and let the board boot (L6: from the
   eMMC).
2. Find these lines in `../run/serial.log` and match each one to the
   diagram above:

   ```sh
   grep -a -E "safety-encoder|net device|core1 alive|TRIP|also |STATUS" ../run/serial.log | tail -20
   ```

3. Acknowledge: `echo 'ack' > ../run/serial.in` (L4). Read the reason it gives.
4. Walk the code in this order, about 15 minutes:
   - `firmware/kernel.cpp`, `CKernel::Initialize()`: what L4 and L5 showed,
     in the order it happens.
   - `firmware/safety_core.cpp`, `SafetyCore::Run()`: steps 1–7 above.
   - `core/monitor.cpp`, `Monitor::Step()`: the decision.
   - `core/limit_monitor.cpp`: the latch and the `ack` rules.
   - `core/config.h`: every limit, pin, address and time, fixed at build time.
   - `tests/test_monitor.cpp`: the same rules as runnable examples.

## You should see

Recorded on 2026-12-07 (build `SE-0.1.0, built Dec  7 2026 15:49:36`),
encoder connected, no external encoder:

```
00:00:00.13 kernel: safety-encoder SE-0.1.0, built Dec  7 2026 15:49:36
00:00:00.13 kernel: window [10000, 200000] counts, cross tolerance 100000 urad (runtime bounds [10000, 500000]), single NIC: no
...
00:00:01.11 kernel: 2 net device(s) registered
00:00:01.11 kernel:   net device 0: MAC 2C:CF:67:DF:7F:72
00:00:01.11 kernel:   net device 1: MAC 00:E0:4C:68:02:95
00:00:01.11 kernel: encoder network: 192.168.3.49 on net device 0
00:00:01.11 kernel: boot id 5E941466 (4 hardware random words, 9 samples)
00:00:01.11 kernel: frontend network: 192.168.2.49 on net device 1
00:00:01.13 mcore: CPU core 1 started
...
00:00:01.14 kernel: core1 alive: safety cycle running, watchdog 1s
00:00:01.14 safety: [    0.000000] TRIP power-up pos=untrusted
00:00:01.14 safety: [    0.000000] external channel invalid: ext-disconnected
00:00:01.14 safety: [    0.000000] also encoder-fault (latched reason unchanged) pos=untrusted
00:00:01.14 safety: [    0.000000] also ext-fault (latched reason unchanged) (ext-disconnected) pos=untrusted
00:00:01.14 status: status interface on UDP port 5002 (XREQ v1/v2, XSET)
00:00:01.14 safety: [    0.001000] also over-limit (latched reason unchanged) pos=16302060
00:00:02.14 safety: [    1.000000] STATUS tripped: power-up pos=16302060 ext=ext-disconnected ssi_bad=0 ext_rej=0 cyc_max=163us gap_max=1000us tol=0.100000
```

How to read it:
- **Cycle 0** (`[0.000000]`): no frame has been read yet, so the position is
  `untrusted` (`also encoder-fault`). No external encoder answers
  (`also ext-fault`).
- **Cycle 1** (`[0.001000]`): the encoder is trusted, but its position,
  16302060, is outside the window `[10000, 200000]` (`also over-limit`).
  The latched reason stays `power-up` throughout.
- **The `STATUS` line**, once a second:
  - `ssi_bad=0`: every SSI frame was valid;
  - `ext=ext-disconnected`: no external encoder;
  - `cyc_max=163us`: the longest 1 ms cycle so far was 163 µs of work.
  - only in a `make ZONE=1` build (two encoders and the zone inhibit;
    [zones.md](../zones.md)), the line ends with zone fields, for example
    `az=+12.5 el=+40.0 cell=282,40 inhibit=1 cause=zone map=799f9bdd394345e5`:
    the angles in degrees (`untrusted` when not known), the map cell (`none`
    outside the map), the inhibit output (`1` = inhibiting, pin low), why,
    and the start of the built-in map's hash. A normal build never prints them.

And an `ack` with no encoder connected (recorded 2026-11-25):

```
00:12:45.38 kernel: console: ack requested
00:12:45.38 safety: [  764.240000] ack rejected: encoder-fault (idle-low) pos=untrusted
```

The board names the **first** thing blocking the acknowledgement. Fix that
one, `ack` again, and it names the next. It runs (`ACK accepted: running`)
only when nothing is left.

## If not

- **No `core1 alive`; `CPU core 1 did not start`** -> the known BCM2712
  cache bug ([bringup.md](../bringup.md), "Known Circle issue") ->
  power-cycle; report it if it repeats.
- **The board restarts every few seconds** -> the watchdog fires: core 1 is
  not healthy -> read the last lines before each restart. A panic message
  names the cause.
- **`ssi_bad` climbs by 1000 per second** -> every SSI frame fails (encoder
  unplugged or miswired, or the RS-422 board unpowered) -> check
  [wiring.html](../wiring.html).

## Safety note

Each lesson added one piece, and here they meet:
- **L1, L4:** the console is the board's voice and the only way to acknowledge.
- **L2:** the boot settings are recorded configuration.
- **L3:** bare metal means predictable timing, and you own every fault.
- **L5:** the encoder data has its own network, with fixed addresses.
- **L6:** the board only boots a checked image.

The monitor adds the rules above: a de-energised safe state, a tripped
start, latching, a strict `ack`, a watchdog. Remember **L0**: this is an
educational demonstrator. Use it to learn the practices, not to protect
people or machines.

## Check yourself

1. The Mac's frontend network goes down while the system is running. Does
   the relay drop?
2. Why does the board start tripped even when every input is healthy?

<details><summary>Answers</summary>

1. No. The frontend network only carries status out, so losing it is not
   a trip condition. Losing the **encoder** network makes the external channel
   invalid (`ext-fault`), and that does trip.
2. A restart (a power cut, a watchdog reset) must never put the machine
   back in motion by itself. A person checks and types `ack`.

</details>
