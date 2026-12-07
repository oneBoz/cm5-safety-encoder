# L4: Talk over the UART, both ways

[← L3](L3-first-circle-app.md) · **L4** · [L5 →](L5-ethernet.md)

## Goal

Read the safety monitor's log on the Mac, and send it a command that it
answers: `ack`, the one command it accepts.

## You need

- L1's serial monitor (`serialmon.py`).
- The board running its normal program: just power-cycle and don't stop the
  countdown.

## Concept

In L1 U-Boot owned the UART. Once a Circle program starts, **it** owns the
UART, and a Circle program has to set the UART up itself. This is the
project's `firmware/kernel.cpp`, reduced to the lines that matter:

```cpp
CKernel::CKernel()
  : m_Serial(&m_Interrupt, FALSE, 10),   // device 10 = the Pi 5 debug UART
    ...
bool CKernel::Initialize() {
    m_Interrupt.Initialize();
    m_Serial.Initialize(115200);          // the same 115200 8N1 as U-Boot
    m_Logger.Initialize(&m_Serial);       // every log line goes out here
    ...
}
```

- **Out (board to Mac):** `m_Logger.Write("safety", LogNotice, "...")` prints
  one line. The logger adds the time since boot and the source name
  (`00:01:44.57 safety: ...`). Circle's *samples* usually log to the HDMI
  screen instead (L5 shows the fix).
- **In (Mac to board):** core 0's loop calls `PollConsole()`, which reads the
  characters waiting on the UART. When a line ends with Enter, it compares
  the line with `"ack"`. Anything else is answered with
  `console: unknown command`.

On the Mac, exactly one program may hold the port. `serialmon.py` is that
program, and it shares the port in both directions:

```
                 +-------------------- serialmon.py ---------------------+
  CM5 UART <---> | Debug Probe  --->  ../run/serial.log  (every line,     |
                 |                     appended; tail -f, scripts, the    |
                 |                     operator console read this)        |
                 |              <---  your typing in its window           |
                 |              <---  ../run/serial.in  (a named pipe:    |
                 |                     echo 'ack' > ../run/serial.in)     |
                 +--------------------------------------------------------+
```

## Do it

1. Start `serialmon.py` if it isn't running, and power-cycle the board. Let
   it boot: don't press a key.
2. Watch the log:

   ```sh
   tail -f ../run/serial.log
   ```

   Find the Circle start-up lines, then one `STATUS` line per second.
3. Send a command from a second terminal, the way a script would:

   ```sh
   echo 'ack' > ../run/serial.in
   ```

4. Send one it doesn't know:

   ```sh
   echo 'hello' > ../run/serial.in
   ```

## You should see

Start-up, recorded on 2026-12-07 (build `SE-0.1.0, built Dec  7 2026 15:49:36`):

```
Starting Circle at 0x80000 (DTB 0x2efec100)
...
logger: Circle 51 started on Compute Module 5 4GB (AArch64)
logger: Revision code is c04180, compiler has been GCC 15.2.1
00:00:00.13 timer: SpeedFactor is 7.69
00:00:00.13 kernel: safety-encoder SE-0.1.0, built Dec  7 2026 15:49:36
...
00:00:00.99 safety: [    0.000000] TRIP power-up pos=untrusted
...
00:00:15.99 safety: [   15.001000] STATUS tripped: power-up pos=16294103 ext=ext-disconnected ssi_bad=0 ...
```

Your `ack` and `hello` (recorded 2026-12-07, encoder connected, shaft at
position 16302060):

```
00:38:34.90 kernel: console: ack requested
00:38:34.91 safety: [ 2313.915000] ack rejected: over-limit pos=16302060
00:38:36.45 kernel: console: unknown command "hello" (only "ack")
```

`ack rejected` is the right answer here: the board refuses to run while
anything is wrong. L7 explains each reason. The reason depends on your
setup. With no encoder connected it reads
`ack rejected: encoder-fault (idle-low) pos=untrusted`.

You'll also see lines like
`icmp: Destination host unreachable: 192.168.3.10`: the firmware keeps
trying to reach the external encoder, which isn't there. That's harmless here.

## If not

- **`echo` hangs** -> nothing is reading the pipe, because `serialmon.py`
  isn't running -> start it, or press Ctrl-C.
- **No `STATUS` lines, but U-Boot was there** -> the board stopped at
  `U-Boot>`. A key was pressed during the countdown, or `bootcmd` found no
  image -> type `boot`, or power-cycle without touching the keyboard.
- **`CPU core 1 did not start`** -> a known Circle cache bug on the BCM2712,
  already worked around in this firmware
  ([bringup.md](../bringup.md), "Known Circle issue") -> power-cycle and report
  it if it repeats.

## Safety note

**The serial console is the only way to acknowledge a trip.** The firmware
reads `ack` only from this wire, typed by someone at the station. No network
message can clear a trip, by design. A cable or a remote program must never
be able to restart a machine on its own.

## Check yourself

1. Why can't `screen` and `serialmon.py` both be open on the probe?
2. Where do lines written with `m_Logger.Write` end up on the Mac?

<details><summary>Answers</summary>

1. A serial port has one owner. Two readers would each get some of the
   characters, so both would see broken lines.
2. On the UART, then through the Debug Probe into `serialmon.py`, and from
   there appended to `../run/serial.log`.

</details>
